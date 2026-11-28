#include "host_port.h"

#include <string.h>

#include "lm_config.h"

/* ESP 上由 EMBED_FILES 提供；主机侧由 sim_main 在运行时指向加载的字库 */
const uint8_t *cjk16_start;
const uint8_t *cjk16_end;
const uint8_t *cjk12_start;
const uint8_t *cjk12_end;

static uint8_t s_shadow[LM_FB_BYTES];
static uint32_t s_now_ms;

static int32_t s_settings[LM_MAX_SETTINGS];
static bool s_have_saved;          /* 首次运行没有存档，必须让 app_defaults 生效 */

static uint32_t p_millis(void *ctx)
{
    (void)ctx;
    return s_now_ms;
}

static uint8_t p_read_keys(void *ctx)
{
    (void)ctx;
    return 0;                      /* 按键一律用 lm_ui_post 注入 */
}

static bool p_rtc_get(void *ctx, lm_datetime_t *dt)
{
    (void)ctx;
    dt->year = 2026;
    dt->month = 11;
    dt->day = 26;
    dt->wday = 3;                  /* 周四，0 = 周一 */
    dt->hour = 20;
    dt->min = 48;
    dt->sec = 30;
    dt->ms = 0;
    return true;
}

static bool p_settings_load(void *ctx, int32_t *v, int n)
{
    (void)ctx;
    if (!s_have_saved) return false;      /* 保留默认值（尤其 LM_S_MOTION=100） */
    if (n > LM_MAX_SETTINGS) n = LM_MAX_SETTINGS;
    memcpy(v, s_settings, (size_t)n * sizeof(int32_t));
    return true;
}

static void p_settings_save(void *ctx, const int32_t *v, int n)
{
    (void)ctx;
    if (n > LM_MAX_SETTINGS) n = LM_MAX_SETTINGS;
    memcpy(s_settings, v, (size_t)n * sizeof(int32_t));
    s_have_saved = true;
}

static void p_flush(void *ctx, const uint8_t *fb, uint16_t pages)
{
    (void)ctx;
    for (int p = 0; p < LM_PAGES; p++) {
        if (pages & (1u << p)) {
            memcpy(s_shadow + (size_t)p * LM_W, fb + (size_t)p * LM_W, LM_W);
        }
    }
}

static void p_contrast(void *ctx, uint8_t level) { (void)ctx; (void)level; }
static void p_power(void *ctx, bool on) { (void)ctx; (void)on; }
static void p_haptic(void *ctx, uint16_t ms) { (void)ctx; (void)ms; }

static const lm_port_t s_port = {
    .ctx = NULL,
    .millis = p_millis,
    .read_keys = p_read_keys,
    .haptic = p_haptic,
    .rtc_get = p_rtc_get,
    .settings_load = p_settings_load,
    .settings_save = p_settings_save,
    .flush = p_flush,
    .set_contrast = p_contrast,
    .set_power = p_power,
    .key_layout = LM_LAYOUT_4KEY,
};

void host_port_reset(void)
{
    s_now_ms = 0;
    memset(s_shadow, 0, sizeof(s_shadow));
    memset(s_settings, 0, sizeof(s_settings));
    s_have_saved = false;
}

const lm_port_t *host_port(void) { return &s_port; }

void host_port_advance(uint32_t ms) { s_now_ms += ms; }

const uint8_t *host_port_fb(void) { return s_shadow; }
