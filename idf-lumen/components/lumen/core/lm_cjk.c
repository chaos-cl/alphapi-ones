#include "lm_cjk.h"

#include <string.h>

/* EMBED_FILES 生成的符号（见 CMakeLists.txt）。
 * 主机预览器（sim/）在运行时从文件加载字库，符号改由它提供。
 *
 * 两套字库：
 *   cjk16.bin  HZK16 16x16  (GB2312 全字集，默认)
 *   cjk12.bin  HZK12 12x12  (紧凑模式，一屏多显示 ~60% 行数)
 */
#if defined(LUMEN_HOST_SIM)
extern const uint8_t *cjk16_start;
extern const uint8_t *cjk16_end;
extern const uint8_t *cjk12_start;
extern const uint8_t *cjk12_end;
#else
extern const uint8_t cjk16_start[] asm("_binary_cjk16_bin_start");
extern const uint8_t cjk16_end[]   asm("_binary_cjk16_bin_end");
extern const uint8_t cjk12_start[] asm("_binary_cjk12_bin_start");
extern const uint8_t cjk12_end[]   asm("_binary_cjk12_bin_end");
#endif

#define HDR_SIZE 12

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

typedef struct {
    const uint8_t *bin;
    uint16_t count;
    uint8_t  w, h;
    uint8_t  nbytes;      /* 每行字节数 */
    uint16_t stride;      /* 每字形字节数 (= nbytes * h) */
} font_t;

static font_t s_f16, s_f12;
static font_t *s_active;
static bool    s_probed;

static void load(font_t *f, const uint8_t *start, const uint8_t *end)
{
    memset(f, 0, sizeof(*f));
    if (end - start < HDR_SIZE) return;
    if (memcmp(start, "LCJF", 4) != 0) return;
    if (rd16(start + 4) != 1) return;

    f->count  = rd16(start + 6);
    f->w      = (uint8_t)rd16(start + 8);
    f->h      = (uint8_t)rd16(start + 10);
    f->nbytes = (uint8_t)((f->w + 7) / 8);
    f->stride = (uint16_t)(f->nbytes * f->h);
    f->bin    = start + HDR_SIZE;
}

static void probe(void)
{
    if (s_probed) return;
    s_probed = true;
    load(&s_f16, cjk16_start, cjk16_end);
    load(&s_f12, cjk12_start, cjk12_end);
    s_active = s_f16.count ? &s_f16 : &s_f12;
}

/* ---- 字号选择 --------------------------------------------------------- */
void lm_cjk_set_size(int px)
{
    probe();
    if (px <= 13 && s_f12.count) s_active = &s_f12;
    else if (s_f16.count)        s_active = &s_f16;
}

int lm_cjk_w(void) { probe(); return s_active ? s_active->w : 16; }
int lm_cjk_h(void) { probe(); return s_active ? s_active->h : 16; }

bool lm_cjk_available(int px)
{
    probe();
    return (px <= 13 ? s_f12.count : s_f16.count) != 0;
}

int lm_cjk_glyph_count(void) { probe(); return s_active ? s_active->count : 0; }

/* ---- 查表 ------------------------------------------------------------- */
static const uint8_t *index_entry(int i)
{
    return s_active->bin + (size_t)i * 4;
}

static int find(uint32_t cp)
{
    if (!s_active || cp > 0xFFFF) return -1;
    int lo = 0, hi = (int)s_active->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint16_t v = rd16(index_entry(mid));
        if (v == cp) return (int)rd16(index_entry(mid) + 2);
        if (v < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

bool lm_cjk_has(uint32_t cp)
{
    probe();
    return find(cp) >= 0;
}

bool lm_cjk_draw(lm_gfx_t *g, float x, float y, uint32_t cp)
{
    probe();
    if (!s_active || s_active->count == 0) return false;
    int gi = find(cp);
    if (gi < 0) return false;

    const font_t *f = s_active;
    const uint8_t *bm = f->bin + (size_t)f->count * 4 + (size_t)gi * f->stride;

    for (int row = 0; row < f->h; row++) {
        /* 每行 MSB 在左；把连续点合成一段，减少 span 调用 */
        uint32_t bits = 0;
        for (int b = 0; b < f->nbytes; b++) {
            bits = (bits << 8) | bm[(size_t)row * f->nbytes + b];
        }
        bits >>= (f->nbytes * 8 - f->w);
        bits &= (1u << f->w) - 1u;

        int col = 0;
        while (col < f->w) {
            if (!(bits & (1u << (f->w - 1 - col)))) { col++; continue; }
            int start = col;
            while (col < f->w && (bits & (1u << (f->w - 1 - col)))) col++;
            lm_hline(g, x + (float)start, y + (float)row, (float)(col - start));
        }
    }
    return true;
}

/* --------------------------------------------------------------- UTF-8 */
int lm_utf8_decode(const char *s, uint32_t *cp)
{
    const uint8_t *p = (const uint8_t *)s;
    uint8_t c = p[0];

    if (c < 0x80) { *cp = c; return 1; }
    if ((c & 0xE0) == 0xC0) {
        if ((p[1] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        *cp = ((uint32_t)(c & 0x1F) << 6) | (p[1] & 0x3F);
        return 2;
    }
    if ((c & 0xF0) == 0xE0) {
        if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        *cp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        return 3;
    }
    if ((c & 0xF8) == 0xF0) {
        if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80) {
            *cp = 0xFFFD; return 1;
        }
        *cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) |
              ((uint32_t)(p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        return 4;
    }
    *cp = 0xFFFD;
    return 1;
}

bool lm_utf8_has_cjk(const char *s)
{
    while (*s) {
        uint32_t cp;
        int n = lm_utf8_decode(s, &cp);
        if (cp >= 0x2E80 && lm_cjk_has(cp)) return true;
        s += n;
    }
    return false;
}
