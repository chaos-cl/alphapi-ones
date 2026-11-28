/* Settings tree: two declarative menus + the reset dialog and brightness sheet. */
#include <stdio.h>

#include "apps.h"
#include "lm_menu.h"
#include "lm_overlay.h"

/* ---- brightness sheet ------------------------------------------------ */
static void on_brightness(lm_ui_t *ui, int32_t v, void *ctx) { (void)ctx; lm_setting_set(ui, LM_S_BRIGHTNESS, v); }

static void open_brightness(lm_menu_t *m, int i)
{
    (void)i;
    lm_sheet_desc_t d = { "亮度", lm_setting(m->base.ui, LM_S_BRIGHTNESS), 10, 100, 10, on_brightness, 0 };
    lm_sheet(m->base.ui, &d);
}

static void fmt_brightness(lm_ui_t *ui, char *out, int n)
{
    snprintf(out, (size_t)n, "%d%%", (int)lm_setting(ui, LM_S_BRIGHTNESS));
}

/* ---- reset dialog ------------------------------------------------------ */
static void reset_done(lm_ui_t *ui, int choice, void *ctx)
{
    (void)ctx;
    if (choice != 1) return;
    for (int k = 0; k < S_COUNT; k++) lm_setting_set(ui, k, app_defaults[k]);   /* observers animate */
    lm_toast(ui, "设置已复位", LM_ICON_CHECK);
}

static void open_reset(lm_menu_t *m, int i)
{
    (void)i;
    float r[4];
    lm_menu_focus(m, r);
    lm_dialog_desc_t d = { "复位设置", "恢复出厂默认值？", { "取消", "复位" }, 0, 1, 1.1f,
                           "正在复位", r[0] + r[2] / 2, r[1] + r[3] / 2, reset_done, 0 };
    lm_dialog(m->base.ui, &d);
}

/* 无线网络：直接开配网热点（手机网页填 SSID/密码） */
static void open_net(lm_menu_t *m, int i)
{
    (void)i;
    app_net_portal(m->base.ui);
}

/* ---- tables (const: live in flash) ---------------------------------- */
static const lm_option_t SLEEP_OPTS[] = { {15, "15秒"}, {30, "30秒"}, {60, "60秒"}, {0, "永不"} };
static const lm_option_t MOTION_OPTS[] = { {100, "正常"}, {50, "柔和"}, {150, "迅捷"} };

static const lm_option_t CJK_OPTS[] = { {16, "清晰"}, {12, "紧凑"} };

static const lm_menu_item_t DISPLAY_ITEMS[] = {
    LM_ITEM_OPTION("界面字号", S_CJK, CJK_OPTS),
    LM_ITEM_TOGGLE("反色显示", LM_S_INVERT),
    LM_ITEM_OPTION("自动休眠", LM_S_AUTOSLEEP, SLEEP_OPTS),
    LM_ITEM_OPTION("动画速度", LM_S_MOTION, MOTION_OPTS),
};
static LM_MENU_DEFINE(s_display, "显示", DISPLAY_ITEMS);

static const lm_menu_item_t SETTINGS_ITEMS[] = {
    LM_ITEM_SHEET("屏幕亮度", open_brightness, fmt_brightness),
    LM_ITEM_TOGGLE("提示音", S_SOUND),
    LM_ITEM_TOGGLE("振动反馈", LM_S_VIBRATE),
    LM_ITEM_ACTION("无线网络", open_net),
    LM_ITEM_SUBMENU("显示设置", &s_display.base),
    LM_ITEM_ACTION("恢复默认", open_reset),
};
static LM_MENU_DEFINE(s_settings, "设置", SETTINGS_ITEMS);

lm_page_t *app_settings(void) { return &s_settings.base; }
