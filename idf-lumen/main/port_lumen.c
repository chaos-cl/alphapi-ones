#include "port_lumen.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "st7789.h"

static const char *TAG = "port";

/* --------------------------------------------------------------- 配色 ----
 * LUMEN 内部只有 1bpp（亮/灭两态），但面板是 RGB565 彩色屏。在刷屏这一步
 * 把「亮」映射成主色、「灭」映射成底色，就得到一套双色主题，绘制与动画
 * 代码一行都不用动。
 *
 * 抖色（lm_gfx_alpha）产生的半亮网点会落在两色之间，视觉上等于多了
 * 一到两档中间调，所以双色并不会显得比黑白"平"。
 *
 * 换配色只改这里；想要"图标一个色、文字另一个色"需要动渲染管线（见 README）。
 */
#define THEME_MONO    0
#define THEME_TIFFANY 1

#ifndef LUMEN_THEME
#define LUMEN_THEME THEME_TIFFANY
#endif

#if LUMEN_THEME == THEME_TIFFANY
/* 蒂凡尼蓝 #0ABAB5 + 极深蓝黑底 #070B0F */
#define COL_FG ST7789_RGB(0x0A, 0xBA, 0xB5)
#define COL_BG ST7789_RGB(0x07, 0x0B, 0x0F)
#else
#define COL_FG ST7789_WHITE
#define COL_BG ST7789_BLACK
#endif

/* 开机色块自检：快速验证「屏 + SPI + 字节序」通路是否真能出彩色。
 * 亮 0.7 秒后自动消失，确认无误后可置 0 关掉。 */
#ifndef LUMEN_BOOT_COLOR_TEST
#define LUMEN_BOOT_COLOR_TEST 1
#endif

#if LUMEN_BOOT_COLOR_TEST
static void boot_color_test(void)
{
    static const uint16_t bars[5] = {
        ST7789_RGB(0xFF, 0x00, 0x00),   /* 红 */
        ST7789_RGB(0x00, 0xFF, 0x00),   /* 绿 */
        ST7789_RGB(0x00, 0x00, 0xFF),   /* 蓝 */
        ST7789_RGB(0x0A, 0xBA, 0xB5),   /* 主题色 */
        ST7789_RGB(0xFF, 0xFF, 0xFF),   /* 白 */
    };
    const int bw = ST7789_W / 5;

    for (int i = 0; i < 5; i++) {
        st7789_fill_rect(i * bw, 0, bw, ST7789_H, bars[i]);
    }
    vTaskDelay(pdMS_TO_TICKS(700));
}
#endif

/* ---- 按键：K1..K4 = GPIO10..13，高电平按下（与 idf-mario 一致） ---- */
static const int KEY_PINS[4] = { 10, 11, 12, 13 };

/* ---- UI 直接吃满整块屏：画布 160x128 与面板 1:1 对齐 ---- */
#define UI_X  0
#define UI_Y  0

#define NVS_NS   "lumen"
#define NVS_KEY  "settings"

static uint8_t s_contrast_pct = 100;     /* 0..100，由 set_contrast 更新 */

/* ---------------------------------------------------------------- 时间 */
static uint32_t port_millis(void *ctx)
{
    (void)ctx;
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* ---------------------------------------------------------------- 按键 */
static uint8_t port_read_keys(void *ctx)
{
    (void)ctx;
    uint8_t mask = 0;

    /* 4 键布局：K1=上一个  K2=下一个  K3=确认  K4=返回 */
    if (gpio_get_level(KEY_PINS[0])) mask |= LM_KEYBIT(LM_KEY_PREV);
    if (gpio_get_level(KEY_PINS[1])) mask |= LM_KEYBIT(LM_KEY_NEXT);
    if (gpio_get_level(KEY_PINS[2])) mask |= LM_KEYBIT(LM_KEY_OK);
    if (gpio_get_level(KEY_PINS[3])) mask |= LM_KEYBIT(LM_KEY_BACK);

    return mask;
}

/* ---------------------------------------------------------------- 刷屏 */
static void port_flush(void *ctx, const uint8_t *fb, uint16_t pages)
{
    (void)ctx;
    static uint16_t page_buf[ST7789_W * 8];   /* 一页 = 8 行 x 160 列 */

    for (int p = 0; p < LM_PAGES; p++) {
        if (!(pages & (1u << p))) {
            continue;
        }

        const uint8_t *src = fb + (size_t)p * LM_W;

        /* 1bpp page 格式（bit0 = 该页第一行）-> RGB565 双色 */
        for (int y = 0; y < 8; y++) {
            uint16_t *dst = page_buf + (size_t)y * LM_W;
            for (int x = 0; x < LM_W; x++) {
                dst[x] = ((src[x] >> y) & 0x01) ? COL_FG : COL_BG;
            }
        }

        st7789_blit(UI_X, UI_Y + p * 8, LM_W, 8, page_buf);
    }
}

/* ------------------------------------------------------------ 亮度/电源 */
static void port_set_contrast(void *ctx, uint8_t level)
{
    (void)ctx;
    /* LUMEN 给 0..255，背光按百分比走 */
    s_contrast_pct = (uint8_t)((uint32_t)level * 100 / 255);
    st7789_backlight(s_contrast_pct);
}

static void port_set_power(void *ctx, bool on)
{
    (void)ctx;
    st7789_backlight(on ? s_contrast_pct : 0);
}

/* ---------------------------------------------------------------- 设置 */
static bool port_settings_load(void *ctx, int32_t *v, int n)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }

    size_t sz = (size_t)n * sizeof(int32_t);
    esp_err_t err = nvs_get_blob(h, NVS_KEY, v, &sz);
    nvs_close(h);

    return err == ESP_OK && sz == (size_t)n * sizeof(int32_t);
}

static void port_settings_save(void *ctx, const int32_t *v, int n)
{
    (void)ctx;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    if (nvs_set_blob(h, NVS_KEY, v, (size_t)n * sizeof(int32_t)) == ESP_OK) {
        nvs_commit(h);
    } else {
        ESP_LOGW(TAG, "保存设置失败");
    }
    nvs_close(h);
}

/* ------------------------------------------------------------ 移植接口 */
static const lm_port_t s_port = {
    .ctx           = NULL,
    .millis        = port_millis,
    .read_keys     = port_read_keys,
    .flush         = port_flush,
    .set_contrast  = port_set_contrast,
    .set_power     = port_set_power,
    .settings_load = port_settings_load,
    .settings_save = port_settings_save,
    .key_layout    = LM_LAYOUT_4KEY,
};

void port_init(void)
{
    /* 按键输入，内部下拉兜底（按键为高电平有效） */
    for (size_t i = 0; i < sizeof(KEY_PINS) / sizeof(KEY_PINS[0]); i++) {
        gpio_config_t io = {
            .pin_bit_mask = 1ULL << KEY_PINS[i],
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_ENABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        ESP_ERROR_CHECK(gpio_config(&io));
    }

    /* 整屏铺底色，交给 LUMEN 逐页刷新 */
#if LUMEN_BOOT_COLOR_TEST
    boot_color_test();
#endif
    st7789_fill(COL_BG);
    st7789_backlight(100);

    ESP_LOGI(TAG, "port ready: canvas %dx%d full-screen", LM_W, LM_H);
}

const lm_port_t *port_get(void)
{
    return &s_port;
}
