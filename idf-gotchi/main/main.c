/*
 * GotchiS2 —— AlphaPi One S (ESP32-S2) 上的 Tamagotchi P1 模拟器
 * 核心 TamaLib (jcrona, GPL2+) + 本机 HAL/渲染移植
 *
 * 硬件 (逆向实测): ST7789 160x128 SPI2(SCK37/MOSI38/CS34/DC36/RST35/BL33),
 * 面板线序 = 大端 RGB565 (tomato.bmp 逐像素标定);
 * 按键 A/B/C/D = GPIO13/12/11/10 高电平有效;
 * A 键开机按住 = 强制 ROM 下载模式 (重烧通道)。
 *
 * 按键映射: A=BTN_LEFT(选择) B=BTN_MIDDLE(确认) C=BTN_RIGHT(取消) D=暂停
 *
 * 显示驱动: SPI_DMA_DISABLED + <=64 字节分块轮询
 * (S2R2 上 SPI_DMA_CH_AUTO/GDMA 路径硬错误重启循环, 实测),
 * 诊断: ST0-ST4 阶段标记 bit-bang 上屏 (驱动无关, 崩溃点可见)。
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "soc/rtc_cntl_reg.h"

#include "tamalib.h"
#include "rom_12bit.h"
#include "font8x16.h"
#include "bitmaps.h"

/* ---- 引脚 (hal.gpio_map 实测) ---- */
#define PIN_SCK   37
#define PIN_MOSI  38
#define PIN_CS    34
#define PIN_DC    36
#define PIN_RST   35
#define PIN_BLK   33
#define PIN_BUZZ  21
#define KEY_GPIOS { 13, 12, 11, 10 }   /* A B C D, 按下=1 */

#define LCD_W 160
#define LCD_H 128

#define TS_FREQ 1000000
#define FRAMERATE 20

/* ---- 颜色 (RGB565) ---- */
#define COLOR_BG       0x0021
#define COLOR_PANEL    0x9EE6
#define COLOR_PIXEL    0x0000
#define COLOR_TXT      0xFFFE
#define COLOR_ACCENT   0x04FF
#define COLOR_ICON_ON  0xFD20
#define COLOR_ICON_OFF 0x2965  /* 图标槽底色 (中蓝灰) */
#define COLOR_FOOT     0x8C71  /* 底部提示 (亮蓝灰) */

/* ---- 帧缓冲 (大端 RGB565 = 面板线序) ---- */
static uint8_t fb[LCD_W * LCD_H * 2];
static uint8_t band_dirty[LCD_H / 16];   /* 16px 行带脏标记 */

static inline void fb_px(int x, int y, uint16_t c)
{
    int o = (y * LCD_W + x) * 2;
    fb[o] = (c >> 8) & 0xFF;
    fb[o + 1] = c & 0xFF;
}

static void fb_rect(int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;
    for (int b = y / 16; b <= (y + h - 1) / 16 && b < LCD_H / 16; b++)
        band_dirty[b] = 1;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            fb_px(x + i, y + j, c);
}

/* ---- ASCII 8x16 文本 (板上冻结模块 dump 字模) ---- */

static void fb_text(int x, int y, const char *s, uint16_t c)
{
    int cx = x;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch < FONT_ASCII_FIRST || ch > FONT_ASCII_FIRST + 94) {
            cx += 8;
            continue;
        }
        const uint8_t *g = font_ascii8x16 + (ch - FONT_ASCII_FIRST) * 16;
        for (int ry = 0; ry < 16; ry++)
            for (int rx = 0; rx < 8; rx++)
                if (g[ry] & (0x80 >> rx))
                    fb_rect(cx + rx, y + ry, 1, 1, c);
        cx += 8;
    }
}

static void fb_text_right(int xr, int y, const char *s, uint16_t c)
{
    fb_text(xr - strlen(s) * 8, y, s, c);
}

/* ---- 显示通道: 纯 bit-bang (SPI+DMA 路径在本板硬错误, 已弃用) ---- */

static bool bb_ready = false;
static spi_device_handle_t spi;
static bool lcd_ready = false;   /* true = esp_lcd 快速路径 */

static void bb_byte(uint8_t b)
{
    for (int i = 7; i >= 0; i--) {
        gpio_set_level(PIN_MOSI, (b >> i) & 1);
        gpio_set_level(PIN_SCK, 1);
        gpio_set_level(PIN_SCK, 0);
    }
}

static void bb_data(const uint8_t *d, int len)
{
    for (int i = 0; i < len; i++)
        bb_byte(d[i]);
}

static void bb_cmd(uint8_t c)
{
    gpio_set_level(PIN_DC, 0);
    bb_byte(c);
    gpio_set_level(PIN_DC, 1);
}

static void bb_init_panel(void)
{
    gpio_reset_pin(PIN_RST);
    gpio_set_direction(PIN_RST, GPIO_MODE_OUTPUT);
    gpio_reset_pin(PIN_BLK);
    gpio_set_direction(PIN_BLK, GPIO_MODE_OUTPUT);
    gpio_reset_pin(PIN_DC);
    gpio_set_direction(PIN_DC, GPIO_MODE_OUTPUT);
    gpio_reset_pin(PIN_MOSI);
    gpio_set_direction(PIN_MOSI, GPIO_MODE_OUTPUT);
    gpio_reset_pin(PIN_SCK);
    gpio_set_direction(PIN_SCK, GPIO_MODE_OUTPUT);
    gpio_reset_pin(PIN_CS);
    gpio_set_direction(PIN_CS, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_CS, 1);
    gpio_set_level(PIN_SCK, 0);
    gpio_set_level(PIN_DC, 1);
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
    gpio_set_level(PIN_CS, 0);
    bb_cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));
    bb_cmd(0x11); vTaskDelay(pdMS_TO_TICKS(120));
    bb_cmd(0x3A); bb_data((const uint8_t[]){0x55}, 1);
    bb_cmd(0x36); bb_data((const uint8_t[]){0x60}, 1);
    bb_cmd(0x20);
    bb_cmd(0x13); vTaskDelay(pdMS_TO_TICKS(10));
    bb_cmd(0x29); vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_BLK, 1);
    bb_ready = true;
}

static void spi_send(const uint8_t *d, int len)
{
    static spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = d;
    ESP_ERROR_CHECK(spi_device_polling_transmit(spi, &t));
}

static void spi_cmd(uint8_t c)
{
    gpio_set_level(PIN_DC, 0);
    spi_send(&c, 1);
    gpio_set_level(PIN_DC, 1);
}

static void spi_data(const uint8_t *d, int len)
{
    spi_send(d, len);
}

static void bb_window(int x0, int y0, int x1, int y1)
{
    uint8_t p[4];
    bb_cmd(0x2A);
    p[0] = x0 >> 8; p[1] = x0; p[2] = x1 >> 8; p[3] = x1;
    bb_data(p, 4);
    bb_cmd(0x2B);
    p[0] = y0 >> 8; p[1] = y0; p[2] = y1 >> 8; p[3] = y1;
    bb_data(p, 4);
    bb_cmd(0x2C);
}

static void lcd_cmd(uint8_t cmd)
{
    gpio_set_level(PIN_DC, 0);
    spi_send(&cmd, 1);
    gpio_set_level(PIN_DC, 1);
}

static void lcd_data(const uint8_t *d, int len)
{
    spi_send(d, len);
}

static void lcd_window(int x0, int y0, int x1, int y1)
{
    uint8_t p[4];
    lcd_cmd(0x2A);
    p[0] = x0 >> 8; p[1] = x0; p[2] = x1 >> 8; p[3] = x1;
    lcd_data(p, 4);
    lcd_cmd(0x2B);
    p[0] = y0 >> 8; p[1] = y0; p[2] = y1 >> 8; p[3] = y1;
    lcd_data(p, 4);
    lcd_cmd(0x2C);
}

static void lcd_flush(void)
{
    lcd_window(0, 0, LCD_W - 1, LCD_H - 1);
    for (int off = 0; off < LCD_W * LCD_H * 2; off += 64)
        spi_send(fb + off, 64);     /* 非DMA轮询上限 64B (SPI FIFO 容量) */
}

static void diag_show(const char *msg, int err)
{
    fb_rect(0, 0, LCD_W, LCD_H, COLOR_BG);
    fb_text(0, 0, msg, COLOR_TXT);
    if (err) {
        char b[24];
        snprintf(b, sizeof b, "err=0x%x", err);
        fb_text(0, 24, b, COLOR_TXT);
    }
    lcd_flush();
}

#define CHECK(x) do { \
    esp_err_t _e = (x); \
    if (_e != ESP_OK) { \
        char _b[32]; \
        snprintf(_b, sizeof _b, "ERR 0x%x @%d", _e, __LINE__); \
        diag_show(_b, 0); \
        for (;;) vTaskDelay(pdMS_TO_TICKS(1000)); \
    } \
} while (0)

#define STAGE(msg) do { \
    diag_show(msg, 0); \
} while (0)

/* ---- TamaLib HAL ---- */

static bool_t matrix[16][32];
static bool_t icons[ICON_NUM];
static bool_t last_matrix[16][32];
static bool_t last_icons[ICON_NUM];
static u32_t beep_freq = 0;

/* LCD 面板几何: 32x16 宠物屏, 放大 4 倍 = 128x64, 居中 */
#define MAT_SCALE 4
#define MAT_X ((LCD_W - 32 * MAT_SCALE) / 2)   /* 16 */
#define MAT_Y 44
/* 图标栏: 8 个, 每槽 19px */
#define ICON_Y 22

static void render_frame(void)
{
    fb_rect(0, 0, LCD_W, LCD_H, COLOR_BG);
    fb_text(4, 2, "GotchiS2", COLOR_TXT);
    fb_text_right(LCD_W - 4, 2, "P1", COLOR_ICON_OFF);

    for (int i = 0; i < ICON_NUM; i++) {
        int x = 4 + i * 19;
        fb_rect(x, ICON_Y + 2, 16, 11, COLOR_BG);
        uint16_t c = icons[i] ? COLOR_ICON_ON : 0x52AA;
        for (int r = 0; r < 9; r++) {
            uint16_t bits = (bitmaps[i * 18 + r * 2] << 8) | bitmaps[i * 18 + r * 2 + 1];
            for (int b = 0; b < 16; b++)
                if (bits & (0x8000 >> b))
                    fb_rect(x + b, ICON_Y + 3 + r, 1, 1, c);
        }
        if (icons[i]) {
            fb_rect(x, ICON_Y + 2, 16, 1, COLOR_ICON_ON);
            fb_rect(x, ICON_Y + 12, 16, 1, COLOR_ICON_ON);
        }
    }
    fb_rect(0, ICON_Y + 17, LCD_W, 1, COLOR_ICON_OFF);

    fb_rect(MAT_X - 4, MAT_Y - 4, 32 * MAT_SCALE + 8, 16 * MAT_SCALE + 8, COLOR_PANEL);
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 32; x++)
            if (matrix[y][x])
                fb_rect(MAT_X + x * MAT_SCALE, MAT_Y + y * MAT_SCALE,
                        MAT_SCALE, MAT_SCALE, COLOR_PIXEL);

    fb_text(4, LCD_H - 12, "A=sel B=ok C=x D=pa", COLOR_FOOT);
}

static void hal_matrix(u8_t x, u8_t y, bool_t val)
{
    matrix[y][x] = val;
}

static void hal_icon(u8_t icon, bool_t val)
{
    icons[icon] = val;
}

static void hal_update_screen(void)
{
    if (memcmp(matrix, last_matrix, sizeof(matrix)) == 0 &&
        memcmp(icons, last_icons, sizeof(icons)) == 0)
        return;                      /* 无变化不重绘 */
    memcpy(last_matrix, matrix, sizeof(matrix));
    memcpy(last_icons, icons, sizeof(icons));
    render_frame();
    lcd_flush();
}

static void hal_set_frequency(u32_t freq)
{
    beep_freq = freq;
}

static void hal_play_frequency(bool_t en)
{
    /* GPIO21 (hal.gpio_map['buzzer']): v1.7 无贴装蜂鸣器, LEDC 保留兼容 */
    if (en && beep_freq)
        ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, beep_freq * 100);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, en ? 512 : 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void *hal_malloc(u32_t size)
{
    return malloc(size);
}

static void hal_free(void *p)
{
    free(p);
}

static void hal_halt(void)
{
    fb_rect(0, 0, LCD_W, LCD_H, COLOR_BG);
    fb_text(40, 56, "HALTED", COLOR_TXT);
    lcd_flush();
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}

static bool_t hal_is_log_enabled(log_level_t level)
{
    return level == LOG_ERROR;
}

static void hal_log(log_level_t level, char *buff, ...)
{
    va_list args;
    va_start(args, buff);
    printf("LOG%d: ", level);
    vprintf(buff, args);
    printf("\n");
    va_end(args);
}

static void hal_sleep_until(timestamp_t ts)
{
    int64_t now = esp_timer_get_time();
    int64_t delta = (int64_t)ts - now;
    if (delta <= 0)
        return;
    if (delta > 3000) {
        vTaskDelay(pdMS_TO_TICKS((delta - 2000) / 1000));
        now = esp_timer_get_time();
        delta = (int64_t)ts - now;
    }
    while ((int64_t)esp_timer_get_time() < (int64_t)ts)
        ; /* 微秒级自旋补齐 */
}

static timestamp_t hal_get_timestamp(void)
{
    return (timestamp_t)esp_timer_get_time();
}

static int hal_handler(void)
{
    return 0;
}

static hal_t hal = {
    .malloc = hal_malloc,
    .free = hal_free,
    .halt = hal_halt,
    .is_log_enabled = hal_is_log_enabled,
    .log = hal_log,
    .sleep_until = hal_sleep_until,
    .get_timestamp = hal_get_timestamp,
    .update_screen = hal_update_screen,
    .set_lcd_matrix = hal_matrix,
    .set_lcd_icon = hal_icon,
    .set_frequency = hal_set_frequency,
    .play_frequency = hal_play_frequency,
    .handler = hal_handler,
};

/* ---- 按键 ---- */

static const int KEY_PINS[4] = KEY_GPIOS;
static const button_t KEY_BTN[4] = { BTN_LEFT, BTN_MIDDLE, BTN_RIGHT, BTN_TAP };

static void keys_init(void)
{
    for (int i = 0; i < 4; i++) {
        gpio_config_t io = {
            .pin_bit_mask = 1ULL << KEY_PINS[i],
            .mode = GPIO_MODE_INPUT,
            .pull_down_en = GPIO_PULLDOWN_ENABLE,
        };
        gpio_config(&io);
    }
}

/* 边沿检测: 按下瞬间发 PRESSED, 松开发 RELEASED */
static void keys_poll(void)
{
    static bool prev[4] = { false, false, false, false };
    for (int i = 0; i < 4; i++) {
        bool cur = gpio_get_level(KEY_PINS[i]) == 1;
        if (cur != prev[i]) {
            hw_set_button(KEY_BTN[i], cur ? BTN_STATE_PRESSED : BTN_STATE_RELEASED);
            prev[i] = cur;
        }
    }
}

/* A 键按住开机 → 强制下载模式 (重烧通道) */
static void force_download_if_key(void)
{
    if (gpio_get_level(KEY_PINS[0]) == 1) {
        printf("[boot] key held -> download mode\n");
        REG_WRITE(RTC_CNTL_OPTION1_REG, 1);
        esp_rom_software_reset_system();
    }
}

/* ---- 主程序 ---- */

void app_main(void)
{
    /* SPI 总线最先初始化 (所有显示都走这条路) */
    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .sclk_io_num = PIN_SCK,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
    };
    CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_DISABLED));
    spi_device_interface_config_t dev = {
        .clock_speed_hz = 31 * 1000 * 1000,
        .mode = 0,
        .spics_io_num = -1,
        .queue_size = 4,
    };
    CHECK(spi_bus_add_device(SPI2_HOST, &dev, &spi));


    int outs[] = { PIN_CS, PIN_DC, PIN_RST, PIN_BLK };
    for (int i = 0; i < 4; i++) {
        gpio_reset_pin(outs[i]);
        gpio_set_direction(outs[i], GPIO_MODE_OUTPUT);
    }
    gpio_set_level(PIN_BLK, 1);
    /* 面板初始化 (init_ones.py 同款序列) —— 必须在首次 flush 之前 */
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));  /* SWRESET */
    lcd_cmd(0x11); vTaskDelay(pdMS_TO_TICKS(120));  /* SLPOUT */
    lcd_cmd(0x3A); { uint8_t v = 0x55; lcd_data(&v, 1); }  /* COLMOD 16bit */
    lcd_cmd(0x36); { uint8_t v = 0x60; lcd_data(&v, 1); }  /* MADCTL rotation=1 */
    lcd_cmd(0x20);                                   /* INVOFF */
    lcd_cmd(0x13); vTaskDelay(pdMS_TO_TICKS(10));   /* NORON */
    lcd_cmd(0x29); vTaskDelay(pdMS_TO_TICKS(10));   /* DISPON */
    STAGE("ST0 boot");
    keys_init();
    force_download_if_key();

    printf("\n=== GotchiS2 (Tamagotchi P1 on ESP32-S2) ===\n");
    STAGE("ST1 spi+keys ok");

    STAGE("ST2 lcd ok");


    /* ROM 解包: 3 字节 → 2 个 12bit 指令 */
    static u12_t rom_data[6144];
    for (int i = 0; i < 3072; i++) {
        uint8_t b0 = g_program_b12[i * 3];
        uint8_t b1 = g_program_b12[i * 3 + 1];
        uint8_t b2 = g_program_b12[i * 3 + 2];
        rom_data[i * 2]     = ((u12_t)b0 << 4) | (b1 >> 4);
        rom_data[i * 2 + 1] = ((u12_t)(b1 & 0x0F) << 8) | b2;
    }
    printf("[tama] ROM unpacked: 6144 instructions\n");
    STAGE("ST3 tama init");

    /* 拆解 tamalib_init 以便定位崩溃 (cpu_init/hw_init 均为公开 API) */
    tamalib_register_hal(&hal);          /* 必须先注册 HAL: cpu_init 内部会调用 */
    CHECK(cpu_init(rom_data, NULL, TS_FREQ));
    STAGE("ST3a cpu_init");
    CHECK(hw_init());
    STAGE("ST3b hw_init");
    STAGE("ST3c done");
    tamalib_set_framerate(FRAMERATE);
    tamalib_register_hal(&hal);
    tamalib_set_exec_mode(EXEC_MODE_RUN);

    STAGE("ST4 run");

    timestamp_t screen_ts = 0;
    hal_update_screen();     /* 首帧 */

    while (1) {
        keys_poll();
        tamalib_step();     /* 内部 sleep_until 自带 32768Hz 实时配速, 勿加延时 */
        timestamp_t ts = hal_get_timestamp();
        if (ts - screen_ts >= (timestamp_t)(TS_FREQ / 5)) {
            screen_ts = ts;
            hal_update_screen();
        }
    }
}
