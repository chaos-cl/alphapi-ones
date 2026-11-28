/*
 * 天气图标（1bpp 矢量）
 *
 * 构图统一：云在上半部，降水/雾/闪电在下半部；太阳类整体居中。
 * 小尺寸（逐日列表里 12~16px）自动退化成块状剪影，避免细节糊成一团。
 */
#include "wx_icons.h"

#include "lm_math.h"
#include "weather.h"

static void cloud_solid(lm_gfx_t *g, float cx, float cy, float w, float h)
{
    float x = cx - w / 2, y = cy - h / 2;
    lm_disc(g, x + w * 0.30f, y + h * 0.46f, h * 0.34f);
    lm_disc(g, x + w * 0.50f, y + h * 0.30f, h * 0.46f);
    lm_disc(g, x + w * 0.71f, y + h * 0.47f, h * 0.32f);
    lm_rbox(g, x + w * 0.10f, y + h * 0.50f, w * 0.80f, h * 0.46f, h * 0.22f);
}

/* 云做成一圈白边 + 中空：1bpp 上比实心块更容易看清形状 */
static void cloud_at(lm_gfx_t *g, float cx, float cy, float w, float h)
{
    if (w < 22.f) {                                  /* 小图标：剪影版 */
        lm_rbox(g, cx - w * 0.42f, cy - h * 0.26f, w * 0.84f, h * 0.62f, h * 0.30f);
        lm_disc(g, cx + w * 0.06f, cy - h * 0.18f, h * 0.34f);
        return;
    }
    float t = lm_maxf(1.6f, w * 0.048f);
    cloud_solid(g, cx, cy, w, h);

    lm_mode_t m = g->mode;
    lm_gfx_mode(g, LM_CLEAR);
    cloud_solid(g, cx, cy + t * 0.55f, w - 2 * t, h - 2 * t);
    lm_gfx_mode(g, m);
}

static void sun_at(lm_gfx_t *g, float cx, float cy, float r, float ph, bool rays)
{
    lm_disc(g, cx, cy, r * 0.55f);
    if (!rays) return;
    float th = lm_maxf(1.f, r * 0.13f);
    for (int i = 0; i < 8; i++) {
        float a = ph * 0.45f + (float)i * LM_TAU / 8.f;
        float c = lm_cosf(a), s = lm_sinf(a);
        lm_capsule(g, cx + c * r * 0.74f, cy + s * r * 0.74f,
                   cx + c * r * 0.99f, cy + s * r * 0.99f, th);
    }
}

static void rain_at(lm_gfx_t *g, float cx, float y0, float w, float ph,
                    int n, float len, float skew)
{
    float th = lm_maxf(1.f, w * 0.05f);
    float gap = w / (float)lm_maxi(n, 2);
    float span = lm_maxf(7.f, w * 0.85f);           /* 循环区间跟着图标尺寸走 */
    for (int i = 0; i < n; i++) {
        float x = cx + ((float)i - (float)(n - 1) * 0.5f) * gap;
        float v = ph * span * 1.7f + (float)i * (span / 3.f);
        v -= (float)(int)(v / span) * span;
        float y = y0 + v;
        lm_capsule(g, x, y, x + skew, y + len, th);
    }
}

static void snow_at(lm_gfx_t *g, float cx, float y0, float w, float ph, int n, float s)
{
    float gap = w / (float)lm_maxi(n, 2);
    float span = lm_maxf(7.f, w * 0.85f);
    for (int i = 0; i < n; i++) {
        float x = cx + ((float)i - (float)(n - 1) * 0.5f) * gap;
        float v = ph * span * 0.55f + (float)i * (span / 3.f);
        v -= (float)(int)(v / span) * span;
        float y = y0 + v;
        if (s < 26.f) {
            lm_disc(g, x, y, lm_maxf(1.f, s * 0.035f));
        } else {
            float r = s * 0.055f;
            lm_capsule(g, x - r, y, x + r, y, 1.1f);
            lm_capsule(g, x, y - r, x, y + r, 1.1f);
            lm_capsule(g, x - r * 0.7f, y - r * 0.7f, x + r * 0.7f, y + r * 0.7f, 1.f);
        }
    }
}

static void fog_at(lm_gfx_t *g, float cx, float y0, float w, float ph)
{
    for (int i = 0; i < 3; i++) {
        float lw = w * (0.92f - 0.14f * (float)i);
        float dx = lm_sinf(ph * 1.1f + (float)i * 1.7f) * w * 0.07f;
        lm_capsule(g, cx - lw / 2 + dx, y0 + (float)i * 5.5f,
                   cx + lw / 2 + dx, y0 + (float)i * 5.5f, 1.5f);
    }
}

static void bolt_at(lm_gfx_t *g, float cx, float y0, float s)
{
    static const float P[] = {
        0.06f, 0.00f, -0.20f, 0.52f, -0.03f, 0.49f,
        -0.24f, 1.02f, 0.26f, 0.33f, 0.05f, 0.35f, 0.32f, 0.00f
    };
    float pts[14];
    for (int i = 0; i < 7; i++) {
        pts[2 * i]     = cx + P[2 * i] * s;
        pts[2 * i + 1] = y0 + P[2 * i + 1] * s;
    }
    lm_poly(g, pts, 7);
}

void wx_icon(lm_gfx_t *g, int kind, float cx, float cy, float s, float ph)
{
    const float w = s * 0.94f;
    const float h = s * 0.52f;
    const float cyc = cy - s * 0.14f;          /* 云心略偏上，给降水留位置 */

    switch (kind) {
    case WX_SUN:
        sun_at(g, cx, cy, s * 0.33f, ph, true);
        break;

    case WX_PARTLY:
        sun_at(g, cx - s * 0.20f, cy - s * 0.20f, s * 0.21f, ph, true);
        cloud_at(g, cx + s * 0.07f, cy + s * 0.12f, w * 0.88f, h);
        break;

    case WX_CLOUD:
        cloud_at(g, cx - s * 0.10f, cyc - s * 0.10f, w * 0.70f, h * 0.70f);
        cloud_at(g, cx + s * 0.05f, cyc + s * 0.10f, w, h);
        break;

    case WX_FOG:
        cloud_at(g, cx, cyc, w * 0.92f, h * 0.86f);
        fog_at(g, cx, cy + s * 0.14f, w * 0.86f, ph);
        break;

    case WX_DRIZZLE:
        cloud_at(g, cx, cyc, w * 0.94f, h * 0.88f);
        for (int i = 0; i < 3; i++) {
            float v = ph * 9.f + (float)i * 4.f;
            v -= (float)(int)(v / 12.f) * 12.f;
            lm_disc(g, cx + ((float)i - 1.f) * w * 0.22f, cy + s * 0.18f + v,
                    lm_maxf(1.f, s * 0.032f));
        }
        break;

    case WX_RAIN:
        cloud_at(g, cx, cyc, w, h * 0.92f);
        rain_at(g, cx, cy + s * 0.12f, w * 0.62f, ph, 3, s * 0.20f, -s * 0.05f);
        break;

    case WX_SHOWER:
        sun_at(g, cx + s * 0.26f, cyc - s * 0.16f, s * 0.15f, ph, true);
        cloud_at(g, cx - s * 0.04f, cyc, w * 0.88f, h * 0.84f);
        rain_at(g, cx - s * 0.04f, cy + s * 0.10f, w * 0.55f, ph, 2, s * 0.18f, -s * 0.05f);
        break;

    case WX_SNOW:
        cloud_at(g, cx, cyc, w * 0.94f, h * 0.88f);
        snow_at(g, cx, cy + s * 0.14f, w * 0.66f, ph, 3, s);
        break;

    case WX_THUNDER:
        cloud_at(g, cx, cyc, w, h * 0.9f);
        bolt_at(g, cx + s * 0.02f, cy + s * 0.08f, s * 0.34f);
        break;

    default:
        cloud_at(g, cx, cyc, w, h);
        break;
    }
}
