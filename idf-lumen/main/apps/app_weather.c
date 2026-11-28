/*
 * 天气站页面
 *
 * 三个视图（K1/K2 翻页）：
 *   1) 现在   —— 大温度 + 动画天气图标 + 体感/湿度/风力
 *   2) 24 小时 —— 温度折线 + 降水概率柱 + 时间刻度
 *   3) 未来   —— 5 天：图标、温度区间条、最低/最高
 *
 * K3：刷新；长按 K3 或从设置页进入「无线网络」可开手机配网热点。
 * 没网时本页会直接显示网络状态和下一步提示，而不是空白页。
 */
#include <stdio.h>
#include <string.h>

#include "apps.h"
#include "lm_cjk.h"
#include "lm_fonts.h"
#include "lm_math.h"
#include "lm_overlay.h"
#include "lm_widgets.h"
#include "netmgr.h"
#include "weather.h"
#include "wx_icons.h"

#define NV       3
#define DOT_Y    118.f
#define DOT_GAP  8.f

static const char *WD[7] = { "周一", "周二", "周三", "周四", "周五", "周六", "周日" };

typedef struct {
    lm_page_t base;
    int view;
    bool have;
    weather_t wx;
    lm_spring_t pager, hint;
    lm_roll_t temp;
    float phase;
    float poll;
    float spin;
} wxpage_t;

static wxpage_t s_page;
static int s_boot_view;                       /* 供主机预览器直接指定视图 */

void app_weather_set_view(int v) { s_boot_view = v; }

/* ------------------------------------------------------------ 小工具 */
static int beaufort(int kmh)
{
    static const int t[] = { 1, 6, 12, 20, 29, 39, 50, 62, 75, 89, 103, 118 };
    int b = 0;
    while (b < 11 && kmh >= t[b]) b++;
    return b;
}

/* ------------------------------------------------------------ 视图 1 */
static void draw_now(wxpage_t *c, lm_gfx_t *g)
{
    const weather_t *w = &c->wx;

    if (w->city[0]) {
        lm_gfx_clip_push(g, 4, 8, 96, 18);
        lm_font(g, LM_FONT_UI);
        lm_text(g, 6, 10, w->city);
        lm_gfx_clip_pop(g);
    }

    int age = weather_age();
    if (age >= 0) {
        lm_datetime_t now;
        lm_now(c->base.ui, &now);
        int mins = now.hour * 60 + now.min - age / 60;
        while (mins < 0) mins += 1440;
        char b[8];
        snprintf(b, sizeof(b), "%02d:%02d", (mins / 60) % 24, mins % 60);
        lm_font(g, LM_FONT_TINY);
        lm_text_right(g, LM_W - 6, 13, b);
    }

    /* 大温度 + 度数 */
    lm_font(g, LM_FONT_BIG);
    float tw = (float)lm_roll_width(&c->temp, g);
    lm_roll_draw(&c->temp, g, 8, 26);
    lm_ring(g, 8 + tw + 5, 33, 3.2f, 1.2f);
    lm_font(g, LM_FONT_UI);
    lm_text(g, 8 + tw + 11, 37, "C");

    /* 图标（右侧，动画） */
    wx_icon(g, weather_kind(w->code), 116, 44, 46, c->phase);

    /* 天气描述 */
    lm_font(g, LM_FONT_UI);
    lm_text(g, 8, 58, weather_text(w->code));

    /* 分隔线 + 三列指标 */
    lm_dotted_hline(g, 8, 74, LM_W - 16, 3);
    const float cols[3] = { 32, 80, 128 };
    char b[16];

    lm_font(g, LM_FONT_MID);
    snprintf(b, sizeof(b), "%d", w->feels);
    lm_text_center(g, cols[0], 78, b);
    snprintf(b, sizeof(b), "%d%%", w->humidity);
    lm_text_center(g, cols[1], 78, b);
    snprintf(b, sizeof(b), "%d级", beaufort(w->wind));
    lm_text_center(g, cols[2], 78, b);

    lm_font(g, LM_FONT_UI);
    lm_text_center(g, cols[0], 96, "体感");
    lm_text_center(g, cols[1], 96, "湿度");
    lm_text_center(g, cols[2], 96, "风力");
}

/* ------------------------------------------------------------ 视图 2 */
static void draw_hour(wxpage_t *c, lm_gfx_t *g)
{
    const weather_t *w = &c->wx;

    lm_font(g, LM_FONT_UI);
    lm_text(g, 6, 10, "24 小时");

    int hi = w->h_temp[0], lo = w->h_temp[0];
    for (int i = 1; i < WX_HOURS; i++) {
        hi = lm_maxi(hi, w->h_temp[i]);
        lo = lm_mini(lo, w->h_temp[i]);
    }
    char b[24];
    snprintf(b, sizeof(b), "MAX %d  MIN %d", hi, lo);
    lm_font(g, LM_FONT_TINY);
    lm_text_right(g, LM_W - 6, 14, b);

    const float x0 = 13, x1 = LM_W - 13;
    const float yT = 32, yB = 74;
    float ry0 = (float)lo - 1, ry1 = (float)hi + 1;
    if (ry1 - ry0 < 4) { ry0 -= 1; ry1 += 1; }

    float px[WX_HOURS], py[WX_HOURS];
    for (int i = 0; i < WX_HOURS; i++) {
        px[i] = x0 + (x1 - x0) * (float)i / (float)(WX_HOURS - 1);
        py[i] = yB - ((float)w->h_temp[i] - ry0) / (ry1 - ry0) * (yB - yT);
    }

    lm_gfx_alpha(g, 0.22f);
    for (int k = 0; k <= 2; k++) {
        lm_hline(g, x0, yT + (yB - yT) * (float)k / 2.f, x1 - x0);
    }
    lm_gfx_alpha(g, 1);

    for (int i = 0; i < WX_HOURS - 1; i++) {
        lm_capsule(g, px[i], py[i], px[i + 1], py[i + 1], 1.7f);
    }
    for (int i = 3; i < WX_HOURS; i += 3) lm_disc(g, px[i], py[i], 1.5f);

    /* 现在：竖虚线 + 空心点 */
    for (float y = yT; y < yB; y += 4) lm_pixel(g, px[0], y);
    lm_ring(g, px[0], py[0], 3.6f, 1.4f);

    /* 降水概率 */
    for (int i = 0; i < WX_HOURS; i++) {
        int p = w->h_pop[i];
        if (p < 20) continue;
        float h = 20.f * (float)p / 100.f;
        lm_box(g, px[i] - 2, 100 - h, 4, h);
    }

    /* 时间刻度 */
    lm_font(g, LM_FONT_TINY);
    for (int k = 0; k < 4; k++) {
        int i = k * 6;
        snprintf(b, sizeof(b), "%02d", (w->hour0 + i) % 24);
        lm_text_center(g, px[i], 104, b);
    }
}

/* ------------------------------------------------------------ 视图 3 */
static void draw_daily(wxpage_t *c, lm_gfx_t *g)
{
    const weather_t *w = &c->wx;

    lm_font(g, LM_FONT_UI);
    lm_text(g, 6, 10, "未来 4 天");
    lm_font(g, LM_FONT_TINY);
    lm_text_right(g, LM_W - 6, 14, "LOW / HIGH");

    int lo = w->d_min[0], hi = w->d_max[0];
    for (int i = 1; i < 4; i++) {
        lo = lm_mini(lo, w->d_min[i]);
        hi = lm_maxi(hi, w->d_max[i]);
    }
    if (hi - lo < 4) hi = lo + 4;

    lm_datetime_t now;
    lm_now(c->base.ui, &now);

    for (int i = 0; i < 4; i++) {
        const float y = 28.f + (float)i * 21.f;

        const char *label = i == 0 ? "今天" : i == 1 ? "明天" : WD[(now.wday + i) % 7];
        lm_font(g, LM_FONT_UI);
        lm_text(g, 4, y, label);

        wx_icon(g, weather_kind(w->d_code[i]), 46, y + 7, 15, c->phase);

        const float bx0 = 60, bx1 = 100;
        float a = bx0 + (float)(w->d_min[i] - lo) / (float)(hi - lo) * (bx1 - bx0);
        float b = bx0 + (float)(w->d_max[i] - lo) / (float)(hi - lo) * (bx1 - bx0);
        if (b - a < 3) b = a + 3;
        lm_rbox(g, a, y + 6.5f, b - a, 3.4f, 1.7f);
        lm_vline(g, a, y + 5, 6);
        lm_vline(g, b, y + 5, 6);

        char t[8];
        lm_font(g, LM_FONT_MID);
        snprintf(t, sizeof(t), "%d", w->d_min[i]);
        lm_text(g, 106, y, t);
        snprintf(t, sizeof(t), "%d", w->d_max[i]);
        lm_text_right(g, 156, y, t);
    }
}

/* ------------------------------------------------------------ 等待页 */
static void draw_wait(wxpage_t *c, lm_gfx_t *g)
{
    bool cred = netmgr_has_cred();
    bool online = netmgr_online();
    bool busy = weather_busy() || (online && !c->have);

    if (busy) {
        lm_draw_spinner(g, LM_W / 2.f, 44, 13, c->spin, 2.2f);
    } else if (!online) {
        wx_icon(g, WX_CLOUD, LM_W / 2.f, 42, 50, c->phase);
    } else {
        wx_icon(g, WX_CLOUD, LM_W / 2.f, 42, 50, c->phase);
    }

    lm_font(g, LM_FONT_UI);
    if (!cred) {
        lm_text_center(g, LM_W / 2.f, 74, "还没有设置网络");
    } else if (!online) {
        lm_text_center(g, LM_W / 2.f, 74, netmgr_status_text());
    } else if (busy) {
        lm_text_center(g, LM_W / 2.f, 74, weather_status());
    } else {
        lm_text_center(g, LM_W / 2.f, 74, "暂时没有天气数据");
    }

    const char *hint;
    if (!cred || !online) hint = "确认键 配网";
    else hint = "确认键 重新获取";
    lm_text_center(g, LM_W / 2.f, 100, hint);
}

/* ------------------------------------------------------------ 框架 */
static void draw_dots(wxpage_t *c, lm_gfx_t *g)
{
    float x0 = LM_W / 2.f - (NV - 1) * DOT_GAP / 2.f;
    for (int i = 0; i < NV; i++) lm_pixel(g, x0 + (float)i * DOT_GAP, DOT_Y + 1);
    float a = c->pager.value;
    lm_rbox(g, x0 + a * DOT_GAP - 2.5f, DOT_Y - 1.5f, 5, 4, 1.5f);
}

static void enter(lm_page_t *p)
{
    wxpage_t *c = (wxpage_t *)p;

    c->view = s_boot_view;
    lm_spring_init(&c->pager, LM_MOTION_CAROUSEL, (float)c->view, (float)LM_W);
    lm_spring_init(&c->hint, LM_MOTION_BOUNCY, 0, 2);

    weather_t w;
    c->have = weather_snapshot(&w);
    if (c->have) c->wx = w;

    char b[8];
    snprintf(b, sizeof(b), "%d", c->have ? c->wx.temp : 0);
    lm_roll_init(&c->temp, LM_FONT_BIG, b, 0.45f, 0.07f);

    c->poll = 0;
    c->spin = 0;

    if (netmgr_online()) weather_refresh();
    lm_setting_set(p->ui, S_WIFI, netmgr_online() ? 1 : 0);
}

static bool key(lm_page_t *p, lm_event_t e)
{
    wxpage_t *c = (wxpage_t *)p;

    if ((e.key == LM_KEY_PREV || e.key == LM_KEY_NEXT) && lm_ev_step(e)) {
        int d = e.key == LM_KEY_PREV ? -1 : 1, n = c->view + d;
        if (n >= 0 && n < NV) {
            c->view = n;
            lm_spring_set(&c->pager, (float)n);
        } else {
            lm_spring_kick(&c->pager, (float)d * 2.4f);
            lm_haptic(p->ui);
        }
        return true;
    }

    if (e.key == LM_KEY_OK) {
        if (e.kind == LM_LONG) {                    /* 长按：配网 */
            app_net_portal(p->ui);
            return true;
        }
        if (e.kind != LM_PRESS) return true;
        if (!netmgr_has_cred() || !netmgr_online()) {
            if (!netmgr_has_cred()) app_net_portal(p->ui);
            else { netmgr_connect(); weather_refresh(); }
        } else {
            weather_refresh();
        }
        lm_spring_poke(&c->hint, 1.f);
        lm_haptic(p->ui);
        return true;
    }
    return false;
}

static void update(lm_page_t *p, float dt)
{
    wxpage_t *c = (wxpage_t *)p;

    netmgr_poll();

    bool online = netmgr_online();
    if ((bool)lm_setting(p->ui, S_WIFI) != online) {
        lm_setting_set(p->ui, S_WIFI, online ? 1 : 0);
    }

    weather_t w;
    if (weather_snapshot(&w)) {
        if (!c->have || w.temp != c->wx.temp) {
            char b[8];
            snprintf(b, sizeof(b), "%d", w.temp);
            lm_roll_set(&c->temp, b, c->have ? (w.temp > c->wx.temp ? 1 : -1) : -1);
        }
        c->wx = w;
        c->have = true;
    } else {
        c->have = false;
    }

    lm_roll_update(&c->temp, dt);
    lm_spring_update(&c->pager, dt);
    lm_spring_update(&c->hint, dt);
    c->phase += dt;
    c->spin += dt * 4.f;

    /* 在线时兜底催更：任务自己会限流，这里只管喊 */
    c->poll += dt;
    if (c->poll > 3.f) {
        c->poll = 0;
        int age = weather_age();
        if (online && !weather_busy() && (age < 0 || age > 590)) weather_refresh();
    }
}

static void render(lm_page_t *p, lm_gfx_t *g)
{
    wxpage_t *c = (wxpage_t *)p;

    app_status_bar(p->ui, g, 0);

    if (!c->have) {
        draw_wait(c, g);
        return;
    }

    float off = -c->pager.value * (float)LM_W;
    lm_gfx_off_push(g, off, 0);               draw_now(c, g);   lm_gfx_off_pop(g);
    lm_gfx_off_push(g, off + LM_W, 0);        draw_hour(c, g);  lm_gfx_off_pop(g);
    lm_gfx_off_push(g, off + 2 * (float)LM_W, 0); draw_daily(c, g); lm_gfx_off_pop(g);

    draw_dots(c, g);
}

static const lm_spring_t *probe(lm_page_t *p, const char **label)
{
    *label = "weather pager  carousel";
    return &((wxpage_t *)p)->pager;
}

static const lm_page_ops_t OPS = { enter, 0, 0, key, update, render, 0, probe };

lm_page_t *app_weather(void)
{
    s_page.base.ops = &OPS;
    s_page.base.title = "Weather";
    return &s_page.base;
}

/* ========================================================== 配网 overlay */
typedef struct {
    lm_overlay_t base;
    lm_spring_t scale;
    float phase, done;
} portal_ov_t;

static portal_ov_t s_pv;

static void pv_close(lm_overlay_t *o)
{
    portal_ov_t *pv = (portal_ov_t *)o;
    o->closing = true;
    lm_spring_set(&pv->scale, 0.f);
    netmgr_portal_close();
}

static void pv_key(lm_overlay_t *o, lm_event_t e)
{
    if (o->closing) return;
    if (e.key == LM_KEY_BACK && e.kind == LM_PRESS) pv_close(o);
}

static void pv_update(lm_overlay_t *o, float dt)
{
    portal_ov_t *pv = (portal_ov_t *)o;
    lm_spring_update(&pv->scale, dt);
    pv->phase += dt;

    if (!o->closing && netmgr_online() && netmgr_portal_ready()) {
        pv->done += dt;
        if (pv->done > 1.8f) {
            lm_toast(o->ui, "网络已连接", LM_ICON_CHECK);
            pv_close(o);
        }
    }
    if (o->closing && pv->scale.value < 0.05f) o->dead = true;
}

static void pv_render(lm_overlay_t *o, lm_gfx_t *g)
{
    portal_ov_t *pv = (portal_ov_t *)o;

    lm_gfx_mode(g, LM_CLEAR);
    lm_box(g, 0, 0, (float)LM_W, (float)LM_H);
    lm_gfx_mode(g, LM_SET);

    float k = lm_clamp01(pv->scale.value);
    if (k <= 0.02f) return;

    const float cx = LM_W / 2.f, cy = LM_H / 2.f;
    const float w = 148.f * k, h = 114.f * k;
    lm_rframe(g, cx - w / 2, cy - h / 2, w, h, 9);

    if (k < 0.9f) return;
    lm_gfx_alpha(g, 1);

    lm_font(g, LM_FONT_UI);
    lm_text_center(g, cx, 12, "配网模式");

    if (!netmgr_portal_ready()) {
        lm_draw_spinner(g, cx, 50, 12, pv->phase, 2.2f);
        lm_text_center(g, cx, 76, "正在启动热点");
        lm_font(g, LM_FONT_TINY);
        lm_text_center(g, cx, 96, "SCANNING WIFI ...");
    } else {
        lm_font(g, LM_FONT_MID);
        lm_text_center(g, cx, 32, netmgr_portal_ssid());

        lm_font(g, LM_FONT_UI);
        lm_text_center(g, cx, 52, "无密码，手机连接");

        /* 地址反色块：1bpp 上最醒目 */
        const char *url = netmgr_portal_url();
        lm_font(g, LM_FONT_MID);
        float tw = (float)lm_text_w(g, url);
        float bx = cx - tw / 2, by = 72;
        lm_box(g, bx - 6, by - 3, tw + 12, 21);
        lm_gfx_mode(g, LM_CLEAR);
        lm_text(g, bx, by, url);
        lm_gfx_mode(g, LM_SET);

        lm_font(g, LM_FONT_UI);
        if (netmgr_online()) {
            char b[40];
            snprintf(b, sizeof(b), "已连接 %s", netmgr_ip());
            lm_text_center(g, cx, 94, b);
        } else if (netmgr_state() == NET_FAILED) {
            /* 失败原因在手机页面底部（错误码 + 信道），屏幕上只提示去哪看 */
            lm_font(g, LM_FONT_TINY);
            lm_text_center(g, cx, 94, "连接失败，看手机页面的错误码");
        } else {
            lm_text_center(g, cx, 94, netmgr_status_text());
        }
    }

    lm_font(g, LM_FONT_TINY);
    lm_text_center(g, cx, 112, "K4 EXIT");
    lm_gfx_alpha(g, 1);
}

static const lm_overlay_ops_t PV_OPS = { pv_key, pv_update, pv_render, pv_close, 0 };

void app_net_portal(lm_ui_t *ui)
{
    portal_ov_t *pv = &s_pv;

    pv->base.ops = &PV_OPS;
    pv->base.modal = true;
    pv->base.ui = ui;
    pv->base.closing = pv->base.dead = false;
    pv->base.age = 0;
    lm_spring_init(&pv->scale, LM_MOTION_BOUNCY, 0.f, 100.f);
    lm_spring_set(&pv->scale, 1.f);
    pv->phase = 0;
    pv->done = 0;

    netmgr_portal_open();
    lm_show(ui, &pv->base);
}
