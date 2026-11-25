/*
 * LifeS2 —— AlphaPi One S (ESP32-S2) 上的 Conway 生命游戏
 *
 * 网格: 80x40 细胞 (2x2 像素/细胞), 环形边界, B3/S23
 * 视觉: 年龄着色 (新生绿 → 青 → 蓝紫), 全屏 SPI 轮询刷新 (DMA 关闭)
 *
 * 按键: A=暂停/继续  B=单步  C=清空+随机  D=速度循环 (30/15/5/1 fps)
 * A 键按住开机 = 强制 ROM 下载模式 (重烧通道)
 *
 * 显示驱动与 GotchiS2 同源 (DMA 关闭 + 全帧轮询, GDMA 路径在本板硬错误已弃用)
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_random.h"
#include "soc/rtc_cntl_reg.h"

#include "font8x16.h"

/* ---- 引脚 ---- */
#define PIN_SCK   37
#define PIN_MOSI  38
#define PIN_CS    34
#define PIN_DC    36
#define PIN_RST   35
#define PIN_BLK   33
#define KEY_GPIOS { 13, 12, 11, 10 }   /* A B C D, 按下=1 */

#define LCD_W 160
#define LCD_H 128

/* ---- 网格 ---- */
#define GW 80
#define GH 40
#define CELL 2
#define GOFF_X 0
#define GOFF_Y 48               /* 顶栏 48px, 网格 80px, 底栏 0 (网格贴底) */

#define TS_FREQ 1000000
typedef unsigned int timestamp_t;

/* ---- 颜色 ---- */
#define COLOR_BG       0x0021
#define COLOR_HEADER   0x10A2
#define COLOR_TXT      0xFFFE
#define COLOR_GRAY     0x528A
#define COLOR_ACCENT   0x04FF
#define COLOR_DEAD     0x0021

/* 年龄着色: 新生 → 老 */
static const uint16_t AGE_COLORS[] = {
    0x07E0,   /* 亮绿  新生 */
    0x07FF,   /* 青 */
    0x44FC,   /* 淡蓝 */
    0x6B4D,   /* 蓝紫  老 (>=3 代) */
};

/* ---- 帧缓冲 (大端 RGB565 = 面板线序) ---- */
static uint8_t fb[LCD_W * LCD_H * 2];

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
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            fb_px(x + i, y + j, c);
}

/* ---- ASCII 8x16 文本 ---- */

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

/* ---- ST7789 驱动 (SPI DMA 关闭 + 轮询; 已验证管线) ---- */

static spi_device_handle_t spi;
static bool lcd_ready = false;

static void spi_send(const uint8_t *d, int len)
{
    static spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = d;
    ESP_ERROR_CHECK(spi_device_polling_transmit(spi, &t));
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

static void lcd_init(void)
{
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));  /* SWRESET */
    lcd_cmd(0x11); vTaskDelay(pdMS_TO_TICKS(120));  /* SLPOUT */
    lcd_cmd(0x3A); { uint8_t v = 0x55; lcd_data(&v, 1); }
    lcd_cmd(0x36); { uint8_t v = 0x60; lcd_data(&v, 1); }
    lcd_cmd(0x20);
    lcd_cmd(0x13); vTaskDelay(pdMS_TO_TICKS(10));
    lcd_cmd(0x29); vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_BLK, 1);
}

static void lcd_flush(void)
{
    lcd_window(0, 0, LCD_W - 1, LCD_H - 1);
    for (int off = 0; off < LCD_W * LCD_H * 2; off += 64)
        spi_send(fb + off, 64);     /* 非DMA轮询上限 64B (SPI FIFO 容量) */
}

/* ---- 诊断显示 (错误码上屏) ---- */

static void diag_show(const char *msg, int err)
{
    fb_rect(0, 0, LCD_W, LCD_H, COLOR_BG);
    fb_text(0, 0, msg, 0xFFFE);
    if (err) {
        char b[24];
        snprintf(b, sizeof b, "err=0x%x", err);
        fb_text(0, 24, b, 0xFFFE);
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

/* ---- 生命游戏引擎 ---- */

static uint8_t grid[GW * GH];      /* 0=死 1..255=存活(值=年龄+1) */
static uint8_t next_g[GW * GH];
static uint32_t generation = 0;

static inline uint8_t cell_at(int x, int y)
{
    return grid[(y + GH) % GH * GW + (x + GW) % GW];
}

static int neighbors(int x, int y)
{
    int n = 0;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            if (!dx && !dy) continue;
            if (cell_at(x + dx, y + dy)) n++;
        }
    return n;
}

static void life_step(void)
{
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++) {
            uint8_t self = grid[y * GW + x];
            int n = neighbors(x, y);
            uint8_t out = 0;
            if (self) {
                out = (n == 2 || n == 3) ? (self < 250 ? self + 1 : self) : 0;
            } else if (n == 3) {
                out = 1;
            }
            next_g[y * GW + x] = out;
        }
    memcpy(grid, next_g, sizeof(grid));
    generation++;
}

static void life_random(void)
{
    for (int i = 0; i < GW * GH; i++)
        grid[i] = (esp_random() & 0xFF) < 70 ? 1 + (esp_random() % 3) : 0;
    generation = 0;
}

static void life_clear(void)
{
    memset(grid, 0, sizeof(grid));
    generation = 0;
}

/* 预置图案: Gosper 滑翔机枪 (经典 36x9) */
static void seed_gosper_gun(void)
{
    static const uint8_t gun[][2] = {
        {24,0},{22,1},{24,1},{12,2},{13,2},{20,2},{21,2},{34,2},{35,2},
        {11,3},{15,3},{20,3},{21,3},{34,3},{35,3},
        {0,4},{1,4},{10,4},{16,4},{20,4},{21,4},
        {0,5},{1,5},{10,5},{14,5},{16,5},{17,5},{22,5},{24,5},
        {10,6},{16,6},{24,6},{11,7},{15,7},{12,8},{13,8},
    };
    life_clear();
    for (size_t i = 0; i < sizeof(gun)/sizeof(gun[0]); i++) {
        int x = gun[i][0] + 2, y = gun[i][1] + 2;
        if (x < GW && y < GH) grid[y * GW + x] = 1;
    }
}

/* R-pentomino (小而长寿的混沌种子) */
static void seed_rpentomino(void)
{
    life_clear();
    int cx = GW / 2, cy = GH / 2;
    grid[(cy - 1) * GW + cx] = 1;
    grid[cy * GW + cx - 1] = 1;
    grid[cy * GW + cx] = 1;
    grid[(cy + 1) * GW + cx - 1] = 1;
    grid[(cy + 1) * GW + cx + 1] = 1;
}

/* ---------------- 渲染 ---------------- */

static void render(void)
{
    /* 顶栏 */
    fb_rect(0, 0, LCD_W, 46, COLOR_HEADER);
    fb_text(4, 2, "LIFE", COLOR_TXT);
    char gen[16];
    snprintf(gen, sizeof gen, "G:%06lu", (unsigned long)(generation & 0xFFFFFF));
    fb_text_right(108, 2, gen, COLOR_GRAY);
    /* 分隔线 */
    fb_rect(0, 46, LCD_W, 1, COLOR_GRAY);

    /* 网格 (2x2/细胞) */
    for (int y = 0; y < GH; y++)
        for (int x = 0; x < GW; x++) {
            uint8_t c = grid[y * GW + x];
            uint16_t col = COLOR_DEAD;
            if (c) {
                uint8_t age = c - 1;
                col = AGE_COLORS[age > 2 ? 3 : age];
            }
            int px = GOFF_X + x * CELL;
            int py = GOFF_Y + y * CELL;
            for (int j = 0; j < CELL; j++)
                for (int i = 0; i < CELL; i++)
                    fb_px(px + i, py + j, col);
        }

    /* 底栏提示 */
    fb_rect(0, LCD_H - 14, LCD_W, 14, COLOR_BG);
    fb_text(4, LCD_H - 16, "A=run/pause B=step", COLOR_GRAY);
    fb_text(4 + 0, LCD_H - 16 + 0, "", 0);
    fb_text_right(LCD_W - 4, LCD_H - 16, "C=new D=spd", COLOR_GRAY);
}

static void render_full(void)
{
    render();
    lcd_flush();
}

/* ---- 按键 ---- */

static const int KEY_PINS[4] = KEY_GPIOS;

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

/* 按下沿检测 (带消抖) */
static bool key_pressed_edge(int i)
{
    static bool prev[4] = { false, false, false, false };
    static timestamp_t last_ts[4] = { 0, 0, 0, 0 };
    bool cur = gpio_get_level(KEY_PINS[i]) == 1;
    bool edge = false;
    if (cur != prev[i]) {
        timestamp_t now = (timestamp_t)esp_timer_get_time();
        if (now - last_ts[i] > 50000) {   /* 50ms 消抖 */
            edge = cur;                    /* 只在按下沿触发 */
            last_ts[i] = now;
        }
        prev[i] = cur;
    }
    return edge;
}

/* ---- 主程序 ---- */

void app_main(void)
{
    /* K1 (A键) 按住开机 → 强制下载模式 (重烧通道) */
    keys_init();
    if (gpio_get_level(KEY_PINS[0]) == 1) {
        printf("[boot] key held -> download mode\n");
        REG_WRITE(RTC_CNTL_OPTION1_REG, 1);
        esp_rom_software_reset_system();
    }

    /* SPI 总线 (DMA 关闭) */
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

    printf("\n=== LifeS2 (Conway on ESP32-S2) ===\n");
    lcd_init();

    life_random();
    render_full();

    bool running = true;
    int speed_idx = 0;
    static const int SPEEDS[] = { 33, 66, 200, 1000 };  /* 每代 ms */

    timestamp_t last_gen = 0;
    while (1) {
        /* 按键 */
        if (key_pressed_edge(0)) {          /* A = 暂停/继续 */
            running = !running;
        }
        if (key_pressed_edge(1)) {          /* B = 单步 */
            life_step();
            render_full();
        }
        if (key_pressed_edge(2)) {          /* C = 清空+随机 */
            life_random();
            render_full();
        }
        if (key_pressed_edge(3)) {          /* D = 速度循环 */
            speed_idx = (speed_idx + 1) % 4;
        }

        timestamp_t now = (timestamp_t)esp_timer_get_time();
        if (running && now - last_gen >= (timestamp_t)SPEEDS[speed_idx] * 1000) {
            last_gen = now;
            life_step();
            render_full();
        }
        vTaskDelay(1);
    }
}
