/*
 * WiFiMeter S2 —— AlphaPi One S (ESP32-S2) WiFi 信号强度计
 *
 * 三页面: P1 AP列表(按信号排序)  P2 实时RSSI曲线  P3 信道占用图
 * 零配置: 只扫描不连接, 开机即用。
 *
 * 按键: A=重新扫描  B=选择下一个AP  C=切换页面  D=排序切换(信号/信道)
 * A 键按住开机 = 强制 ROM 下载模式 (重烧通道)
 *
 * 显示驱动与 LifeS2/GotchiS2 同源 (DMA 关闭 + 64B 分块轮询)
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
#include "esp_system.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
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

#define MAX_AP 20
typedef unsigned int timestamp_t;
#define HIST_LEN 120                     /* 曲线历史点数 (1s/点 = 2分钟) */

/* ---- 颜色 ---- */
#define COLOR_BG      0x0021
#define COLOR_HEADER  0x10A2
#define COLOR_TXT     0xFFFE
#define COLOR_GRAY    0x528A
#define COLOR_ACCENT  0x04FF
#define COLOR_GREEN   0x07E0
#define COLOR_YELLOW  0xFFE0
#define COLOR_RED     0xF800
#define COLOR_ROW     0x10A2
#define COLOR_BAR     0x07E0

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

/* ---- ASCII 8x16 文本 (板上冻结模块 dump 字模) ---- */

static void fb_text(int x, int y, const char *s, uint16_t c)
{
    int cx = x;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch < FONT_ASCII_FIRST || ch > FONT_ASCII_FIRST + 94) {
            fb_rect(cx, y, 8, 16, COLOR_BG);   /* 非 ASCII: 显示空白块 */
            fb_rect(cx + 2, y + 4, 4, 8, c);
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

/* ---- ST7789 驱动 (SPI DMA 关闭 + 64B 分块轮询, 已验证管线) ---- */

static spi_device_handle_t spi;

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
    lcd_cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(0x11); vTaskDelay(pdMS_TO_TICKS(120));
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
        spi_send(fb + off, 64);
}

/* ---- 诊断 ---- */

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

static void keys_init(void);

/* ---- WiFi 扫描 ---- */

static wifi_ap_record_t ap_records[MAX_AP];
static uint16_t ap_count = 0;
static int sort_mode = 0;                /* 0=按信号 1=按信道 */

static int cmp_rssi(const void *a, const void *b)
{
    return ((const wifi_ap_record_t *)b)->rssi - ((const wifi_ap_record_t *)a)->rssi;
}

static int cmp_channel(const void *a, const void *b)
{
    return ((const wifi_ap_record_t *)a)->primary - ((const wifi_ap_record_t *)b)->primary;
}

static void wifi_scan_sort(void)
{
    qsort(ap_records, ap_count, sizeof(ap_records[0]),
          sort_mode ? cmp_channel : cmp_rssi);
}

static esp_err_t wifi_scan(void)
{
    esp_wifi_scan_start(NULL, true);     /* 阻塞式全信道扫描 (~2s) */
    uint16_t n = MAX_AP;
    esp_err_t err = esp_wifi_scan_get_ap_records(&n, ap_records);
    if (err == ESP_OK)
        ap_count = n;
    wifi_scan_sort();
    return err;
}

/* ---- UI 工具 ---- */

static void draw_bars(int x, int y, int rssi)
{
    /* 5 格信号条: >-50=5, >-60=4, >-67=3, >-75=2, 其余 1 */
    int bars = 1;
    uint16_t color = COLOR_RED;
    if (rssi > -50)      { bars = 5; color = COLOR_GREEN; }
    else if (rssi > -60) { bars = 4; color = COLOR_GREEN; }
    else if (rssi > -67) { bars = 3; color = COLOR_BAR; }
    else if (rssi > -75) { bars = 2; color = COLOR_YELLOW; }
    for (int i = 0; i < 5; i++) {
        int h = 4 + i * 2;
        uint16_t c = (i < bars) ? color : 0x1082;
        fb_rect(x + i * 3, y + 12 - h, 2, h, c);
    }
}

/* SSID 转 ASCII 可显示 (非 ASCII 字符 → '*') */
static void ssid_ascii(const char *ssid, char *out, int maxlen)
{
    int j = 0;
    for (int i = 0; i < 32 && ssid[i] && j < maxlen - 1; i++) {
        unsigned char c = (unsigned char)ssid[i];
        out[j++] = (c >= 32 && c < 127) ? c : '*';
    }
    out[j] = 0;
}

/* ---- 页面渲染 ---- */

static int page = 0;                     /* 0=列表 1=曲线 2=信道 */
static int sel = 0;                      /* 选中的 AP 索引 */
static int16_t hist[HIST_LEN];
static int hist_n = 0;

static void render_header(const char *title, int extra)
{
    fb_rect(0, 0, LCD_W, 18, COLOR_HEADER);
    fb_text(4, 1, title, COLOR_TXT);
    char b[12];
    snprintf(b, sizeof b, "%d", extra);
    fb_text_right(LCD_W - 4, 1, b, COLOR_GRAY);
}

static void render_list(void)
{
    render_header("WIFI AP", ap_count);
    int rows = 6;
    int start = sel - 2;
    if (start > ap_count - rows) start = ap_count - rows;
    if (start < 0) start = 0;
    for (int r = 0; r < rows; r++) {
        int i = start + r;
        int y = 22 + r * 17;
        if (i >= ap_count) break;
        if (i == sel)
            fb_rect(0, y - 1, LCD_W, 16, COLOR_ROW);
        char ssid[15];
        ssid_ascii((const char *)ap_records[i].ssid, ssid, sizeof ssid);
        fb_text(22, y, ssid, i == sel ? COLOR_TXT : COLOR_GRAY);
        fb_text_right(LCD_W - 26, y, "", COLOR_GRAY);
        char b[12];
        snprintf(b, sizeof b, "ch%d", ap_records[i].primary);
        fb_text(112, y, b, COLOR_GRAY);
        snprintf(b, sizeof b, "%d", ap_records[i].rssi);
        fb_text_right(LCD_W - 4, y, b, COLOR_ACCENT);
        draw_bars(4, y, ap_records[i].rssi);
    }
    if (ap_count == 0)
        fb_text(30, 60, "NO AP FOUND", COLOR_GRAY);
}

static void render_graph(void)
{
    if (ap_count == 0) {
        fb_text(30, 60, "NO AP", COLOR_GRAY);
        return;
    }
    if (sel >= ap_count) sel = ap_count - 1;
    char ssid[15];
    ssid_ascii((const char *)ap_records[sel].ssid, ssid, sizeof ssid);
    render_header(ssid, ap_records[sel].primary);

    /* 图表区: y 24..104 (80px = -30..-90 dBm) */
    int gx = 4, gy = 24, gw = 152, gh = 80;
    fb_rect(gx, gy, gw, gh, COLOR_BG);
    /* 参考线: -50/-60/-70/-80 */
    for (int dbm = -50; dbm >= -80; dbm -= 10) {
        int yy = gy + (dbm + 90) * gh / 60;
        for (int x = gx; x < gx + gw; x += 3)
            fb_px(x, yy, 0x1082);
    }
    /* 曲线 */
    for (int i = 0; i < hist_n; i++) {
        int v = hist[i];
        if (v > -30) v = -30;
        if (v < -90) v = -90;
        int xx = gx + gw - 1 - (hist_n - 1 - i) * gw / HIST_LEN;
        if (xx < gx) xx = gx;
        int yy = gy + (v + 90) * gh / 60;
        fb_rect(xx, yy - 1, 2, 3, COLOR_BAR);
    }
    /* 当前值大字 */
    char b[12];
    snprintf(b, sizeof b, "%d", hist_n ? hist[hist_n - 1] : 0);
    fb_text(60, 2, b, COLOR_ACCENT);
    fb_text(100, 2, "dBm", COLOR_GRAY);
    /* 质量评级 */
    int rssi = hist_n ? hist[hist_n - 1] : -100;
    const char *q = rssi > -55 ? "EXCELLENT" : rssi > -65 ? "GOOD" :
                    rssi > -75 ? "FAIR" : "WEAK";
    fb_text_right(LCD_W - 4, LCD_H - 16, q, COLOR_ACCENT);
    draw_bars(LCD_W - 30, LCD_H - 18, rssi);
}

static void render_channels(void)
{
    render_header("CHANNELS", ap_count);
    /* 信道 1-13 占用: 每信道计数 */
    int count[14] = { 0 };
    int best_rssi[14] = { 0 };
    for (int i = 0; i < ap_count; i++) {
        int ch = ap_records[i].primary;
        if (ch >= 1 && ch <= 13) {
            count[ch]++;
            if (ap_records[i].rssi > best_rssi[ch])
                best_rssi[ch] = ap_records[i].rssi;
        }
    }
    int maxc = 1;
    for (int ch = 1; ch <= 13; ch++)
        if (count[ch] > maxc) maxc = count[ch];
    int bw = 10, gap = 2;
    for (int ch = 1; ch <= 13; ch++) {
        int x = 2 + (ch - 1) * (bw + gap);
        int h = count[ch] * 60 / maxc;
        uint16_t col = (count[ch] >= 4) ? COLOR_RED :
                       (count[ch] >= 2) ? COLOR_YELLOW : COLOR_BAR;
        if (h) fb_rect(x, 96 - h, bw, h, col);
        fb_text(x, 100, (char[]){ '0' + ch / 10, 0 }, COLOR_GRAY);
        fb_text(x, 100, (char[]){ (char)('0' + ch % 10), 0 }, COLOR_GRAY);
        char b[4];
        snprintf(b, sizeof b, "%d", count[ch]);
        fb_text(x + 1, 80 - h, b, COLOR_GRAY);
    }
    fb_text(4, 112, "pick clean channel", COLOR_GRAY);
}

static void render(void)
{
    if (page == 0) render_list();
    else if (page == 1) render_graph();
    else render_channels();
    lcd_flush();
}

/* ---- 按键 ---- */

static const int KEY_PINS[4] = KEY_GPIOS;

static void keys_init_early(void)
{
    keys_init();
}

static bool key_a(void) { return gpio_get_level(KEY_PINS[0]) == 1; }
static bool key_b(void) { return gpio_get_level(KEY_PINS[1]) == 1; }
static bool key_c(void) { return gpio_get_level(KEY_PINS[2]) == 1; }
static bool key_d(void) { return gpio_get_level(KEY_PINS[3]) == 1; }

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

/* ---- 主程序 ---- */

void app_main(void)
{
    /* A 键按住开机 → 强制下载模式 (重烧通道) */
    keys_init_early();
    if (gpio_get_level(KEY_PINS[0]) == 1) {
        printf("[boot] key held -> download mode\n");
        REG_WRITE(RTC_CNTL_OPTION1_REG, 1);
        esp_rom_software_reset_system();
    }

    /* 显示 */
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
    lcd_init();

    /* WiFi */
    printf("\n=== WiFiMeter S2 ===\n");
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        CHECK(nvs_flash_erase());
        CHECK(nvs_flash_init());
    }
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    CHECK(esp_wifi_init(&cfg));
    CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    CHECK(esp_wifi_start());

    /* 首次扫描 */
    diag_show("SCANNING...", 0);
    wifi_scan();
    if (hist_n < HIST_LEN && ap_count > 0) {
        hist[hist_n++] = ap_records[0].rssi;
    }
    render();

    timestamp_t last_scan = (timestamp_t)esp_timer_get_time();
    while (1) {
        /* 按键 */
        if (key_a()) {                       /* A = 重新扫描 */
            diag_show("SCANNING...", 0);
            wifi_scan();
            if (hist_n < HIST_LEN && ap_count > 0)
                hist[hist_n++] = ap_records[0].rssi;
            if (sel >= ap_count) sel = ap_count - 1;
            render();
        }
        if (key_b()) {                       /* B = 下一个 AP */
            sel = ap_count ? (sel + 1) % ap_count : 0;
            render();
        }
        if (key_c()) {                       /* C = 切换页面 */
            page = (page + 1) % 3;
            render();
        }
        if (key_d()) {                       /* D = 排序切换 */
            sort_mode ^= 1;
            wifi_scan_sort();
            render();
        }

        /* 图表页: 每秒自动扫描采样 */
        timestamp_t now = (timestamp_t)esp_timer_get_time();
        if (page == 1 && now - last_scan >= 2000000) {
            last_scan = now;
            wifi_scan();
            if (ap_count > 0) {
                if (hist_n < HIST_LEN)
                    hist[hist_n++] = ap_records[sel < ap_count ? sel : 0].rssi;
                else {
                    memmove(hist, hist + 1, sizeof(int16_t) * (HIST_LEN - 1));
                    hist[HIST_LEN - 1] = ap_records[sel < ap_count ? sel : 0].rssi;
                }
            }
            render();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
