#include "st7789.h"

#include <string.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "st7789";

/* ---- 引脚（AlphaPi One S 实测值） ---- */
#define PIN_SCK  37
#define PIN_MOSI 38
#define PIN_CS   34
#define PIN_DC   36
#define PIN_RST  35
#define PIN_BLK  33

#define LCD_HOST    SPI2_HOST
#define LCD_CLK_HZ  (31 * 1000 * 1000)
#define LCD_CHUNK   32          /* 每次 DMA 传输的行数 */

/* 背光 PWM */
#define BLK_LEDC_TIMER    LEDC_TIMER_0
#define BLK_LEDC_CHANNEL  LEDC_CHANNEL_0
#define BLK_LEDC_MODE     LEDC_LOW_SPEED_MODE
#define BLK_LEDC_RES      LEDC_TIMER_10_BIT
#define BLK_LEDC_FULL     1023

static spi_device_handle_t s_spi;
static bool s_inited;

static void lcd_cmd(uint8_t cmd);
static void lcd_data(const uint8_t *d, size_t len);

/* ST7789 的 16 位色要求「高字节先到」，而 uint16_t 数组在小端 CPU 的内存里
 * 是低字节在前，直接 (uint8_t*) 发出去会把每个像素的高低字节对调。
 * 黑白(0x0000/0xFFFF)对调后是自身，所以单色主题看不出问题；一旦换成
 * 任意彩色就会整体错色（蒂凡尼蓝 #0ABAB5 会变成土黄 + 暗绿）。
 * 所有出屏的像素都必须过一遍这个翻转。 */
static inline uint16_t be16(uint16_t c)
{
    return (uint16_t)((c << 8) | (c >> 8));
}

static void spi_send(const uint8_t *data, size_t len)
{
    static spi_transaction_t t;          /* 单线程调用，静态复用即可 */
    memset(&t, 0, sizeof(t));
    t.length = len * 8;
    t.tx_buffer = data;
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
}

static void lcd_cmd(uint8_t cmd)
{
    gpio_set_level(PIN_DC, 0);
    spi_send(&cmd, 1);
    gpio_set_level(PIN_DC, 1);
}

static void lcd_data(const uint8_t *d, size_t len)
{
    spi_send(d, len);
}

static void lcd_window(int x0, int y0, int x1, int y1)
{
    uint8_t p[4];

    lcd_cmd(0x2A);                       /* CASET */
    p[0] = (uint8_t)(x0 >> 8); p[1] = (uint8_t)x0;
    p[2] = (uint8_t)(x1 >> 8); p[3] = (uint8_t)x1;
    lcd_data(p, 4);

    lcd_cmd(0x2B);                       /* RASET */
    p[0] = (uint8_t)(y0 >> 8); p[1] = (uint8_t)y0;
    p[2] = (uint8_t)(y1 >> 8); p[3] = (uint8_t)y1;
    lcd_data(p, 4);

    lcd_cmd(0x2C);                       /* RAMWR */
}

static void backlight_pwm_init(void)
{
    ledc_timer_config_t tcfg = {
        .speed_mode = BLK_LEDC_MODE,
        .duty_resolution = BLK_LEDC_RES,
        .timer_num = BLK_LEDC_TIMER,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&tcfg));

    ledc_channel_config_t ccfg = {
        .gpio_num = PIN_BLK,
        .speed_mode = BLK_LEDC_MODE,
        .channel = BLK_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = BLK_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ccfg));
}

void st7789_init(void)
{
    if (s_inited) {
        return;
    }

    /* ---- SPI 总线 ---- */
    spi_bus_config_t bus = {
        .mosi_io_num = PIN_MOSI,
        .sclk_io_num = PIN_SCK,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = ST7789_W * LCD_CHUNK * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &bus, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t dev = {
        .clock_speed_hz = LCD_CLK_HZ,
        .mode = 0,
        .spics_io_num = -1,               /* CS 由 GPIO 手动拉低后常开 */
        .queue_size = 4,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(LCD_HOST, &dev, &s_spi));

    /* ---- 控制脚 ---- */
    const int outs[] = { PIN_CS, PIN_DC, PIN_RST };
    for (size_t i = 0; i < sizeof(outs) / sizeof(outs[0]); i++) {
        gpio_reset_pin(outs[i]);
        gpio_set_direction(outs[i], GPIO_MODE_OUTPUT);
    }
    gpio_set_level(PIN_CS, 0);            /* CS 常低 */

    backlight_pwm_init();

    /* ---- 面板复位与初始化（沿用 init_ones.py 的时序） ---- */
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(150));

    lcd_cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));      /* SWRESET */
    lcd_cmd(0x11); vTaskDelay(pdMS_TO_TICKS(120));      /* SLPOUT  */
    lcd_cmd(0x3A); { uint8_t v = 0x55; lcd_data(&v, 1); }  /* COLMOD 16bit */
    lcd_cmd(0x36); { uint8_t v = 0x60; lcd_data(&v, 1); }  /* MADCTL rotation=1 */
    lcd_cmd(0x20);                                      /* INVOFF  */
    lcd_cmd(0x13); vTaskDelay(pdMS_TO_TICKS(10));       /* NORON   */
    lcd_cmd(0x29); vTaskDelay(pdMS_TO_TICKS(10));       /* DISPON  */

    s_inited = true;
    st7789_backlight(100);
    st7789_fill(ST7789_BLACK);
    ESP_LOGI(TAG, "ST7789 %dx%d ready (SPI2 @ %d MHz)", ST7789_W, ST7789_H, LCD_CLK_HZ / 1000000);
}

void st7789_fill(uint16_t color)
{
    st7789_fill_rect(0, 0, ST7789_W, ST7789_H, color);
}

void st7789_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    static uint16_t line[ST7789_W];
    int x0 = x, y0 = y, x1 = x + w - 1, y1 = y + h - 1;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= ST7789_W) x1 = ST7789_W - 1;
    if (y1 >= ST7789_H) y1 = ST7789_H - 1;
    if (x0 > x1 || y0 > y1) {
        return;
    }

    int n = x1 - x0 + 1;
    uint16_t be = be16(color);
    for (int i = 0; i < n; i++) {
        line[i] = be;
    }

    lcd_window(x0, y0, x1, y1);
    for (int row = y0; row <= y1; row++) {
        lcd_data((const uint8_t *)line, (size_t)n * 2);
    }
}

void st7789_blit(int x, int y, int w, int h, const uint16_t *pix)
{
    int x0 = x, y0 = y, x1 = x + w - 1, y1 = y + h - 1;
    int skip_x = 0, skip_y = 0;

    if (x0 < 0) { skip_x = -x0; x0 = 0; }
    if (y0 < 0) { skip_y = -y0; y0 = 0; }
    if (x1 >= ST7789_W) x1 = ST7789_W - 1;
    if (y1 >= ST7789_H) y1 = ST7789_H - 1;
    if (x0 > x1 || y0 > y1) {
        return;
    }

    lcd_window(x0, y0, x1, y1);

    const uint16_t *src = pix + (size_t)skip_y * w + skip_x;
    int dw = x1 - x0 + 1;
    int rows = y1 - y0 + 1;

    static uint16_t row_buf[ST7789_W];
    for (int row = 0; row < rows; row++) {
        const uint16_t *s = src + (size_t)row * w;
        for (int i = 0; i < dw; i++) {
            row_buf[i] = be16(s[i]);
        }
        lcd_data((const uint8_t *)row_buf, (size_t)dw * 2);
    }
}

void st7789_backlight(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    uint32_t duty = (uint32_t)BLK_LEDC_FULL * percent / 100;
    ledc_set_duty(BLK_LEDC_MODE, BLK_LEDC_CHANNEL, duty);
    ledc_update_duty(BLK_LEDC_MODE, BLK_LEDC_CHANNEL);
}
