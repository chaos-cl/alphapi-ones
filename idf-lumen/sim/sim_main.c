/*
 * LUMEN 主机预览器
 *
 * 把真实的 LUMEN core/widget/apps 编译到 PC 上，用内存屏幕跑一遍，
 * 按时间点把 160x128 的 1bpp 帧缓冲 dump 成 PGM。
 * 输出与板子上的像素完全一致（同一套绘图代码、同一份字库）。
 *
 * 用法：
 *   sim_main <page> <outdir> [--tt seconds]
 *     page = boot | home | clock | music | monitor | sensor | settings | about
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apps.h"
#include "host_port.h"
#include "lm_cjk.h"
#include "lm_config.h"
#include "lm_ui.h"

/* 由 lm_cjk.c 引用；ESP 上来自 EMBED_FILES，这里运行时从文件加载 */
extern const uint8_t *cjk16_start;
extern const uint8_t *cjk16_end;
extern const uint8_t *cjk12_start;
extern const uint8_t *cjk12_end;

static uint8_t *s_font16;
static uint8_t *s_font12;

static void die(const char *msg)
{
    fprintf(stderr, "%s\n", msg);
    exit(2);
}

static uint8_t *load_blob(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = (uint8_t *)malloc((size_t)n);
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) { fclose(f); return NULL; }
    fclose(f);
    *len = (size_t)n;
    return p;
}

static void load_fonts(const char *dir)
{
    char path[512];
    size_t n16 = 0, n12 = 0;
    snprintf(path, sizeof(path), "%s/cjk16.bin", dir);
    s_font16 = load_blob(path, &n16);
    snprintf(path, sizeof(path), "%s/cjk12.bin", dir);
    s_font12 = load_blob(path, &n12);
    if (!s_font16) die("cjk16.bin 缺失");
    cjk16_start = s_font16;
    cjk16_end = s_font16 + n16;
    cjk12_start = s_font12;
    cjk12_end = s_font12 ? s_font12 + n12 : s_font12;
}

/* 1bpp page 格式 -> 8 位灰度 PGM（1:1，不带任何缩放） */
static void dump_pgm(const char *path)
{
    const uint8_t *fb = host_port_fb();
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "无法写入 %s\n", path);
        return;
    }
    fprintf(f, "P5\n%d %d\n255\n", LM_W, LM_H);
    for (int y = 0; y < LM_H; y++) {
        const uint8_t *row = fb + (size_t)(y >> 3) * LM_W;
        uint8_t bit = (uint8_t)(1u << (y & 7));
        for (int x = 0; x < LM_W; x++) {
            fputc((row[x] & bit) ? 255 : 0, f);
        }
    }
    fclose(f);
}

typedef struct {
    const char *name;
    float at;
} shot_t;

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "用法: sim_main <page> <outdir> [--font path]\n");
        return 2;
    }
    const char *page = argv[1];
    const char *outdir = argv[2];
    const char *fontdir = "components/lumen/fonts";
    int cjk = 16;
    for (int i = 3; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "--fontdir")) fontdir = argv[++i];
        else if (!strcmp(argv[i], "--cjk")) cjk = atoi(argv[++i]);
    }
    load_fonts(fontdir);
    lm_cjk_set_size(cjk);

    lm_page_t *root = NULL;
    bool portal = false;
    shot_t shots[6];
    int nshot = 0;

#define SHOT(t) do { shots[nshot].name = #t; shots[nshot].at = (t); nshot++; } while (0)

    if (!strcmp(page, "boot")) {
        root = app_boot();
        shots[nshot++] = (shot_t){ "035", 0.35f };
        shots[nshot++] = (shot_t){ "095", 0.95f };
        shots[nshot++] = (shot_t){ "175", 1.75f };
        shots[nshot++] = (shot_t){ "270", 2.70f };
    } else if (!strcmp(page, "home")) {
        root = app_home(true);
        shots[nshot++] = (shot_t){ "150", 1.50f };
    } else if (!strcmp(page, "clock")) {
        root = app_clock();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else if (!strcmp(page, "music")) {
        root = app_music();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else if (!strcmp(page, "monitor")) {
        root = app_monitor();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else if (!strcmp(page, "sensor")) {
        root = app_sensor();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else if (!strcmp(page, "weather")) {
        app_weather_set_view(0);
        root = app_weather();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else if (!strcmp(page, "weather_hour")) {
        app_weather_set_view(1);
        root = app_weather();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else if (!strcmp(page, "weather_day")) {
        app_weather_set_view(2);
        root = app_weather();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else if (!strcmp(page, "portal")) {
        app_weather_set_view(0);
        root = app_weather();
        portal = true;
        shots[nshot++] = (shot_t){ "090", 0.90f };
        shots[nshot++] = (shot_t){ "160", 1.60f };
    } else if (!strcmp(page, "settings")) {
        root = app_settings();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else if (!strcmp(page, "about")) {
        root = app_about();
        shots[nshot++] = (shot_t){ "140", 1.40f };
    } else {
        fprintf(stderr, "未知页面: %s\n", page);
        return 2;
    }

    host_port_reset();

    static lm_ui_t ui;
    lm_ui_init(&ui, host_port(), app_defaults, S_COUNT);
    lm_ui_start(&ui, root);
    if (portal) app_net_portal(&ui);

    const float dt = 1.0f / 60.0f;
    float t = 0.0f;
    int next = 0;
    char path[512];

    while (next < nshot) {
        lm_ui_step(&ui, dt);
        t += dt;
        host_port_advance(16);
        if (t >= shots[next].at) {
            snprintf(path, sizeof(path), "%s/cjk%d_%s_%s.pgm", outdir, cjk, page, shots[next].name);
            dump_pgm(path);
            printf("%s  t=%.2fs\n", path, t);
            next++;
        }
    }
    return 0;
}
