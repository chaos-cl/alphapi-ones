/*
 * 传感器页：SC7A20 三轴加速度计的三种视图
 *   1) 水平仪  —— 气泡随重力矢量移动 + 倾角读数
 *   2) 读数    —— X/Y/Z 的 mg 数值与双向条
 *   3) 姿态    —— 横滚/俯仰角 + 倾斜示意球
 *
 * 按键：K1/K2 切换视图，K3 水平校准（把当前姿态当零点），K4 返回。
 * 采样 25Hz，一阶低通滤波；传感器不在线时给出明确提示而不是空白页。
 */
#include <math.h>
#include <stdio.h>

#include "apps.h"
#include "lm_cjk.h"
#include "lm_fonts.h"
#include "lm_math.h"
#include "lm_overlay.h"
#include "sc7a20.h"

#define NMODE      3
#define SAMPLE_S   0.04f
#define SMOOTH     0.28f

static const char *MODES[NMODE] = { "水平仪", "三轴读数", "姿态角" };

typedef struct {
    lm_page_t base;
    int   mode;
    bool  ok;                 /* 传感器在线 */
    float x, y, z;            /* 平滑后的 mg */
    float t, acc;
    float shake;              /* 0..1，摇晃强度 */
    bool  tared;
} sensor_t;

static sensor_t s_sensor;

/* ------------------------------------------------------------ 采样 */
static void sample(sensor_t *s, float dt)
{
    s->t += dt;
    s->acc += dt;
    if (s->acc < SAMPLE_S) {
        s->shake = lm_maxf(0.f, s->shake - dt * 1.6f);
        return;
    }
    s->acc = 0;

    int16_t rx, ry, rz;
    if (sc7a20_read_mg(&rx, &ry, &rz) != ESP_OK) {
        s->ok = false;
        return;
    }
    s->ok = true;
    s->x += ((float)rx - s->x) * SMOOTH;
    s->y += ((float)ry - s->y) * SMOOTH;
    s->z += ((float)rz - s->z) * SMOOTH;

    /* 合加速度偏离 1g 越多，说明板子在动 */
    float mag = sqrtf(s->x * s->x + s->y * s->y + s->z * s->z) / 1000.f;
    float dev = lm_absf(mag - 1.f);
    if (dev > 0.30f) s->shake = lm_minf(1.f, s->shake + dt * 6.f);
    else s->shake = lm_maxf(0.f, s->shake - dt * 1.6f);
}

static float tilt_deg(const sensor_t *s)
{
    float h = sqrtf(s->x * s->x + s->y * s->y);
    return atan2f(h, lm_absf(s->z) + 1.f) * 57.29578f;
}

/* ------------------------------------------------------------ 视图 1 */
static void render_level(sensor_t *s, lm_gfx_t *g)
{
    const float cx = LM_W / 2.f, cy = 66, r = 36;
    lm_ring(g, cx, cy, r, 1.5f);
    lm_ring(g, cx, cy, r * 0.5f, 1);
    lm_dotted_hline(g, cx - r + 5, cy, 2 * (r - 5), 4);
    lm_dotted_vline(g, cx, cy - r + 5, 2 * (r - 5), 4);

    /* 气泡：重力矢量在屏面上的投影，水平时落在圆心 */
    float gx = lm_clampf(s->x / 600.f, -1.f, 1.f);
    float gy = lm_clampf(s->y / 600.f, -1.f, 1.f);
    float d = sqrtf(gx * gx + gy * gy);
    if (d > 1.f) { gx /= d; gy /= d; }
    float bx = cx + gx * (r - 9);
    float by = cy + gy * (r - 9);
    lm_disc(g, bx, by, 6);
    lm_gfx_mode(g, LM_CLEAR);
    lm_disc(g, bx, by, 3);
    lm_gfx_mode(g, LM_SET);

    float ang = tilt_deg(s);
    char b[32];
    if (ang < 3.f) snprintf(b, sizeof(b), "已水平  %d°", (int)ang);
    else           snprintf(b, sizeof(b), "倾角  %d°", (int)ang);
    lm_font(g, LM_FONT_UI);
    lm_text_center(g, LM_W / 2.f, 106, b);
}

/* 双向条：以中心为零点，满量程 ±1000mg */
static void draw_bar(lm_gfx_t *g, float x, float y, float w, float mg)
{
    const float cx = x + w / 2.f;
    lm_frame(g, x, y, w, 7);
    lm_vline(g, cx, y - 1, 9);
    float k = lm_clampf(mg / 1000.f, -1.f, 1.f) * (w / 2.f - 2);
    if (k > 0.5f) lm_box(g, cx + 1, y + 1, k, 5);
    else if (k < -0.5f) lm_box(g, cx + k, y + 1, -k, 5);
}

/* ------------------------------------------------------------ 视图 2 */
static void render_values(sensor_t *s, lm_gfx_t *g)
{
    const float rows[3] = { 28, 56, 84 };
    const float vals[3] = { s->x, s->y, s->z };
    static const char *names[3] = { "X", "Y", "Z" };
    char b[40];

    for (int i = 0; i < 3; i++) {
        float y = rows[i];
        lm_font(g, LM_FONT_MID);
        lm_text(g, 8, y, names[i]);
        snprintf(b, sizeof(b), "%+5d", (int)vals[i]);
        lm_text_right(g, LM_W - 8, y, b);
        draw_bar(g, 26, y + 17, LM_W - 26 - 58, vals[i]);
    }

    float mag = sqrtf(s->x * s->x + s->y * s->y + s->z * s->z) / 1000.f;
    snprintf(b, sizeof(b), "合加速度 %.2fg", (double)mag);
    lm_font(g, LM_FONT_UI);
    lm_text(g, 8, 108, b);
}

/* ------------------------------------------------------------ 视图 3 */
static void render_attitude(sensor_t *s, lm_gfx_t *g)
{
    float roll  = atan2f(s->y, s->z) * 57.29578f;
    float pitch = atan2f(-s->x, sqrtf(s->y * s->y + s->z * s->z) + 1.f) * 57.29578f;

    /* 左：倾斜示意球 */
    const float cx = 48, cy = 74, r = 30;
    lm_ring(g, cx, cy, r, 1.2f);
    lm_hline(g, cx - r + 3, cy, 2 * (r - 3));
    lm_vline(g, cx, cy - r + 3, 2 * (r - 3));
    float rr = roll / 90.f, pp = pitch / 90.f;
    lm_line(g, cx - r + 4, cy + rr * (r - 6), cx + r - 4, cy + rr * (r - 6));
    lm_line(g, cx - pp * (r - 6), cy - r + 4, cx - pp * (r - 6), cy + r - 4);
    lm_disc(g, cx - pp * (r - 8), cy + rr * (r - 8), 4);

    /* 右：两个角度读数 */
    char b[16];
    lm_font(g, LM_FONT_UI);
    lm_text(g, 88, 32, "横滚");
    lm_font(g, LM_FONT_LOGO);
    snprintf(b, sizeof(b), "%+.0f", roll);
    lm_text(g, 92, 50, b);
    lm_font(g, LM_FONT_UI);
    lm_text(g, 88, 80, "俯仰");
    lm_font(g, LM_FONT_LOGO);
    snprintf(b, sizeof(b), "%+.0f", pitch);
    lm_text(g, 92, 98, b);
}

/* ------------------------------------------------------------ 页面 */
static void enter(lm_page_t *p)
{
    sensor_t *s = (sensor_t *)p;
    s->mode = 0;
    s->ok = sc7a20_present();
    s->shake = 0;
}

static bool key(lm_page_t *p, lm_event_t e)
{
    sensor_t *s = (sensor_t *)p;

    if ((e.key == LM_KEY_PREV || e.key == LM_KEY_NEXT) && lm_ev_step(e)) {
        int d = e.key == LM_KEY_PREV ? -1 : 1;
        s->mode = (s->mode + d + NMODE) % NMODE;
        lm_haptic(p->ui);
        return true;
    }
    if (e.key == LM_KEY_OK && e.kind == LM_PRESS) {
        if (sc7a20_tare() == ESP_OK) {
            s->tared = true;
            lm_toast(p->ui, "已校准为水平", LM_ICON_CHECK);
        } else {
            lm_toast(p->ui, "传感器未连接", LM_ICON_INFO);
        }
        return true;
    }
    return false;
}

static void update(lm_page_t *p, float dt)
{
    sample((sensor_t *)p, dt);
}

static void render(lm_page_t *p, lm_gfx_t *g)
{
    sensor_t *s = (sensor_t *)p;

    /* 标题栏与菜单一致：标题 + 视图名 + 分隔线 */
    lm_font(g, LM_FONT_UI);
    lm_text(g, 8, 3, "传感器");
    if (s->shake > 0.3f) {
        lm_font(g, LM_FONT_UI);
        lm_text_right(g, LM_W - 6, 3, "摇晃");
    } else {
        lm_font(g, LM_FONT_TINY);
        lm_text_right(g, LM_W - 6, 7, MODES[s->mode]);
    }
    lm_dotted_hline(g, 0, 22, LM_W, 2);

    if (!s->ok) {
        lm_font(g, LM_FONT_UI);
        lm_text_center(g, LM_W / 2.f, 54, "未检测到 SC7A20");
        lm_font(g, LM_FONT_TINY);
        lm_text_center(g, LM_W / 2.f, 78, "I2C 0x18  SDA=39  SCL=40");
        return;
    }

    switch (s->mode) {
    case 0: render_level(s, g); break;
    case 1: render_values(s, g); break;
    default: render_attitude(s, g); break;
    }
}

static const lm_page_ops_t OPS = { enter, 0, 0, key, update, render, 0, 0 };

lm_page_t *app_sensor(void)
{
    s_sensor.base.ops = &OPS;
    s_sensor.base.title = "Sensor";
    return &s_sensor.base;
}
