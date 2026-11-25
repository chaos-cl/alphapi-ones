/*
 * AlphaPi One S (核桃编程, ESP32-S2) —— ESP-IDF 跳动马里奥 demo
 *
 * 硬件参数逆向自板载出厂固件 init_ones.py / hal 模块 (实测验证):
 *   ST7789 160x128 屏: SPI2 @31.25MHz, mode0
 *     SCK=37 MOSI=38 CS=34 DC=36 RST=35 BLK=33, rotation=1 (MADCTL 0x60), 无反色
 *   按键 K1-K4: GPIO 10/11/12/13, 高电平有效 (松开=0, 按下=1)
 *
 * 按 K1 复位可强制进入 ROM 下载模式 (RTC_CNTL_OPTION1 = 0x506FA131),
 * 这样刷了本 demo 之后依然可以随时用 esptool 重刷/恢复出厂固件。
 */
#include <stdio.h>
#include <stdbool.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_idf_version.h"
#include "soc/rtc_cntl_reg.h"
#include "soc/spi_reg.h"

#include "mario_assets.h"

/* ---- 引脚 (源自 hal.gpio_map 实测) ---- */
#define PIN_SCK   37
#define PIN_MOSI  38
#define PIN_CS    34
#define PIN_DC    36
#define PIN_RST   35
#define PIN_BLK   33
#define KEY_GPIOs { 10, 11, 12, 13 }   /* K1..K4, 高电平按下 */

#define LCD_W    160
#define LCD_H    128
#define GROUND_Y 96                      /* 地面顶部 (马里奥脚底) */
#define MARIO_W  MARIO_STAND_W           /* 16 */
#define MARIO_H  MARIO_STAND_H           /* 32 */

#define COLOR(r, g, b) (((r) & 0xF8) << 8 | ((g) & 0xFC) << 3 | ((b) >> 3))
#define SKY    COLOR(92, 148, 252)       /* 经典 SMB 天空蓝 */

static spi_device_handle_t spi;
static uint16_t fb[LCD_W * LCD_H] __attribute__((aligned(4)));

/* ---------------- 日志: 双 UART 输出 ----------------
 * 板载 USB 口是协处理器的 USB-UART 桥。桥到底接在 ESP32 的哪组引脚上
 * 未最终确认 (候选: UART0 43/44 或出厂 uart_mcu 的 UART1 8/9),
 * 所以日志同时写两路, 都是 460800 (出厂 uart_mcu 波特率)。 */
static void log2both(const char *s)
{
    uart_write_bytes(UART_NUM_0, s, strlen(s));
    uart_write_bytes(UART_NUM_1, s, strlen(s));
}

#define LOGF(...) do { \
    char _buf[128]; \
    snprintf(_buf, sizeof(_buf), __VA_ARGS__); \
    log2both(_buf); \
} while (0)

static void dual_uart_init(void)
{
    uart_config_t cfg = {
        .baud_rate = 460800,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    /* UART0 = 默认控制台脚 (43/44), 已被 console 初始化, 只改波特率 */
    uart_driver_install(UART_NUM_0, 1024, 0, 0, NULL, 0);
    uart_set_baudrate(UART_NUM_0, 460800);
    /* UART1 = 出厂 uart_mcu 引脚 (TX=8, RX=9) */
    uart_param_config(UART_NUM_1, &cfg);
    uart_set_pin(UART_NUM_1, 8, 9, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_driver_install(UART_NUM_1, 1024, 0, 0, NULL, 0);
}

/* ---------------- 低层 ST7789 ---------------- */

static void lcd_cs(int level) { gpio_set_level(PIN_CS, level); }
static void lcd_dc(int level) { gpio_set_level(PIN_DC, level); }

static void spi_send(const uint8_t *data, size_t len)
{
    static spi_transaction_t t;
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = data;
    ESP_ERROR_CHECK(spi_device_polling_transmit(spi, &t));
}

static void lcd_cmd(uint8_t cmd)
{
    lcd_dc(0);
    spi_send(&cmd, 1);
    lcd_dc(1);
}

static void lcd_data(const uint8_t *d, size_t len) { spi_send(d, len); }

static void lcd_window(int x0, int y0, int x1, int y1)
{
    uint8_t p[4];
    lcd_cmd(0x2A);                       /* CASET */
    p[0] = x0 >> 8; p[1] = x0; p[2] = x1 >> 8; p[3] = x1;
    lcd_data(p, 4);
    lcd_cmd(0x2B);                       /* RASET */
    p[0] = y0 >> 8; p[1] = y0; p[2] = y1 >> 8; p[3] = y1;
    lcd_data(p, 4);
    lcd_cmd(0x2C);                       /* RAMWR */
}

static void lcd_init(void)
{
    /* 复位 */
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));

    lcd_cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));   /* SWRESET */
    lcd_cmd(0x11); vTaskDelay(pdMS_TO_TICKS(120));   /* SLPOUT  */
    lcd_cmd(0x3A); { uint8_t v = 0x55; lcd_data(&v, 1); }  /* COLMOD 16bit */
    lcd_cmd(0x36); { uint8_t v = 0x60; lcd_data(&v, 1); }  /* MADCTL rotation=1 (MX|MV) */
    lcd_cmd(0x20);                                   /* INVOFF — init_ones.py 同款 */
    lcd_cmd(0x13); vTaskDelay(pdMS_TO_TICKS(10));    /* NORON   */
    lcd_cmd(0x29); vTaskDelay(pdMS_TO_TICKS(10));    /* DISPON  */
    gpio_set_level(PIN_BLK, 1);                      /* 背光开  */
}

/* ---------------- 渲染 ---------------- */

static void fb_blit(int x, int y, const uint16_t *pix, const uint8_t *a,
                    int w, int h, bool mirror)
{
    for (int dy = 0; dy < h; dy++) {
        int sy = y + dy;
        if (sy < 0 || sy >= LCD_H) continue;
        for (int dx = 0; dx < w; dx++) {
            int sx = x + (mirror ? (w - 1 - dx) : dx);
            if (sx < 0 || sx >= LCD_W) continue;
            if (a[dy * w + dx]) fb[sy * LCD_W + sx] = pix[dy * w + dx];
        }
    }
}

static void render(int mx, int my, int cloud_x[2], bool mirror, const uint16_t *pix,
                   const uint8_t *amask)
{
    /* 天空 */
    for (int i = 0; i < LCD_W * LCD_H; i++) fb[i] = SKY;
    /* 云 (两张, 慢速漂移, 位置由动画循环给出) */
    fb_blit(cloud_x[0], 14, cloud_pix, cloud_a, CLOUD_W, CLOUD_H, false);
    fb_blit(cloud_x[1], 42, cloud_pix, cloud_a, CLOUD_W, CLOUD_H, false);
    /* 地面: 两排砖块 */
    for (int x = 0; x < LCD_W; x += GROUND_W) {
        fb_blit(x, GROUND_Y,     ground_pix, ground_a, GROUND_W, GROUND_H, false);
        fb_blit(x, GROUND_Y + 16, ground_pix, ground_a, GROUND_W, GROUND_H, false);
    }
    /* 马里奥 */
    fb_blit(mx, my, pix, amask, MARIO_W, MARIO_H, mirror);
}

static void lcd_flush(void)
{
    /* 分 4 块传输, 每块 32 行 (10KB, DMA 安全) */
    lcd_window(0, 0, LCD_W - 1, LCD_H - 1);
    for (int chunk = 0; chunk < 4; chunk++) {
        const uint16_t *src = fb + chunk * 32 * LCD_W;
        spi_send((const uint8_t *)src, 32 * LCD_W * 2);
    }
}

/* ---------------- 输入 ---------------- */

static const int KEY_PINS[4] = KEY_GPIOs;

static void keys_init(void)
{
    for (int i = 0; i < 4; i++) {
        gpio_config_t io = {
            .pin_bit_mask = 1ULL << KEY_PINS[i],
            .mode = GPIO_MODE_INPUT,
            .pull_down_en = GPIO_PULLDOWN_ENABLE,   /* 外部可能浮空, 内部下拉兜底 */
        };
        gpio_config(&io);
    }
}

static bool key_pressed(int idx) { return gpio_get_level(KEY_PINS[idx]) == 1; }

/*
 * 进 ROM 下载模式的钩子: 复位时按住 K1 (GPIO10) 即可,
 * 写入 RTC_CNTL_OPTION1 后软复位, ROM 会以 USB 下载模式枚举,
 * esptool 加 --before no_reset 即可重刷/恢复出厂固件。
 */
static void force_download_if_key1(void)
{
    dual_uart_init();
    if (key_pressed(0)) {
        log2both("[boot] K1 held -> entering ROM download mode\n");
        /* RTC_CNTL_OPTION1 bit0 (RTC_CNTL_FORCE_DOWNLOAD_BOOT):
         * ROM 复位后进入 USB 下载模式 (IDF esp_usb_console_before_restart 同款) */
        REG_WRITE(RTC_CNTL_OPTION1_REG, 1);
        esp_rom_software_reset_system();
    }
}

/* ---------------- 主循环 ---------------- */

void app_main(void)
{
    /* SPI 总线 */
    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .sclk_io_num = PIN_SCK,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 32 * LCD_W * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t dev = {
        .clock_speed_hz = 31 * 1000 * 1000,   /* 实测 init_ones.py 同款 31.25MHz */
        .mode = 0,
        .spics_io_num = -1,                    /* CS 手动控制 */
        .queue_size = 4,
        .pre_cb = NULL,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dev, &spi));

    /* 控制脚 */
    int outs[] = { PIN_CS, PIN_DC, PIN_RST, PIN_BLK };
    for (int i = 0; i < 4; i++) {
        gpio_reset_pin(outs[i]);
        gpio_set_direction(outs[i], GPIO_MODE_OUTPUT);
    }
    lcd_cs(0);                                 /* CS 常低 */
    keys_init();
    force_download_if_key1();

    LOGF("\n=== AlphaPi One S Mario demo (ESP-IDF v%s) ===\n", esp_get_idf_version());
    lcd_init();
    LOGF("[lcd] ST7789 initialized, rendering...\n");

    /* 动画状态 */
    float mx = 20, my = GROUND_Y - MARIO_H;    /* 站在地面 */
    float vy = 0;
    bool dir_right = true, on_ground = true;
    bool jumping = false;
    int frame_idx = 0, walk_tick = 0;
    int cloud_x[2] = { 18, 96 };
    int tick = 0;

    static const uint16_t *frames_pix[] = { mario_walk1_pix, mario_walk2_pix, mario_walk3_pix };
    static const uint8_t *frames_a[] = { mario_walk1_a, mario_walk2_a, mario_walk3_a };

    while (true) {
        /* 输入: 任意按键跳跃 */
        bool any_key = false;
        for (int i = 0; i < 4; i++) any_key |= key_pressed(i);
        if (any_key && on_ground) {
            vy = -4.8f;
            on_ground = false;
            jumping = true;
            LOGF("[anim] jump! (t=%ds)\n", tick / 30);
        }

        /* 物理 */
        if (!on_ground) {
            vy += 0.32f;
            my += vy;
            if (my >= GROUND_Y - MARIO_H) {
                my = GROUND_Y - MARIO_H;
                vy = 0;
                on_ground = true;
                jumping = false;
            }
        }

        /* 水平移动, 到边缘调头 */
        mx += dir_right ? 1.0f : -1.0f;
        if (mx <= 0) { mx = 0; dir_right = true; }
        if (mx >= LCD_W - MARIO_W) { mx = LCD_W - MARIO_W; dir_right = false; }

        /* 动画帧选择 */
        const uint16_t *pix = mario_stand_pix;
        const uint8_t *am = mario_stand_a;
        if (!on_ground) {
            pix = mario_jump_pix; am = mario_jump_a;
        } else {
            if (++walk_tick % 5 == 0) frame_idx = (frame_idx + 1) % 3;
            pix = frames_pix[frame_idx]; am = frames_a[frame_idx];
        }

        /* 云漂移 */
        cloud_x[0] -= 1; cloud_x[1] -= 1;
        if (cloud_x[0] < -CLOUD_W) cloud_x[0] = LCD_W;
        if (cloud_x[1] < -CLOUD_W) cloud_x[1] = LCD_W;

        render((int)mx, (int)my, cloud_x, !dir_right, pix, am);
        lcd_flush();

        vTaskDelay(pdMS_TO_TICKS(33));        /* ~30fps */
        tick++;
        if (tick % (30 * 10) == 0) LOGF("[alive] %ds, mario at (%d,%d)\n",
                                        tick / 30, (int)mx, (int)my);
    }
}
