/*
 * 中文点阵字库（GB2312 16x16 1bpp）。
 *
 * 字库存放在 fonts/cjk16.bin，由 tools/gen_cjk_font.py 从系统宋体渲染生成，
 * 通过 EMBED_FILES 直接链进固件，不占文件系统。格式见生成脚本头部注释。
 *
 * 这里只做两件事：UTF-8 解码 + 逐字查表绘制。绘制走 lm_hline，因此自动
 * 继承裁剪、偏移、XOR/覆盖模式和抖动 alpha，与拉丁文字共用同一条渲染路径。
 */
#ifndef LM_CJK_H_
#define LM_CJK_H_

#include <stdbool.h>
#include <stdint.h>

#include "lm_gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 当前字库的字符格尺寸（16 或 12）和设备模式相关，运行期可切 */
int  lm_cjk_w(void);
int  lm_cjk_h(void);

/* 切换字号：px <= 13 用 cjk12，否则用 cjk16。
 * 切换只影响后续绘制，调用方需要自行重排/重绘。 */
void lm_cjk_set_size(int px);
/* 该字号是否有对应字库 */
bool lm_cjk_available(int px);

#define LM_CJK_W lm_cjk_w()
#define LM_CJK_H lm_cjk_h()

/* 解码一个 UTF-8 字符，返回消耗字节数；非法首字节返回 1 并给出 U+FFFD */
int  lm_utf8_decode(const char *s, uint32_t *cp);
/* 字符串里是否有字库能画的中文（用于决定拉丁字母的垂直居中偏移） */
bool lm_utf8_has_cjk(const char *s);
/* 字库体积信息，调试用 */
int  lm_cjk_glyph_count(void);

/* 是否收录该码点 */
bool lm_cjk_has(uint32_t cp);
/* 在局部坐标 (x, y) 左上角绘制 16x16 字形；y 为字符格顶边 */
bool lm_cjk_draw(lm_gfx_t *g, float x, float y, uint32_t cp);

#ifdef __cplusplus
}
#endif

#endif /* LM_CJK_H_ */
