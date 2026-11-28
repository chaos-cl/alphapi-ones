/*
 * ST7789 160x128 SPI 驱动 —— AlphaPi One S（核桃编程 ESP32-S2 板）
 *
 * 引脚与初始化时序沿用已在该板实测通过的 idf-mario demo：
 *   SCK=37  MOSI=38  CS=34  DC=36  RST=35  BLK=33
 *   SPI2 @ 31.25MHz, mode0, MADCTL=0x60 (rotation=1), 无反色
 *
 * 与 LUMEN 的配合：LUMEN 渲染 128x64 单色帧缓冲，本驱动提供
 * st7789_blit() 把 RGB565 位图贴到任意窗口，由移植层负责 1bpp -> RGB565。
 */
#ifndef ST7789_H_
#define ST7789_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ST7789_W 160
#define ST7789_H 128

/* 颜色宏：RGB565 */
#define ST7789_RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

#define ST7789_BLACK 0x0000
#define ST7789_WHITE 0xFFFF

/* 初始化 SPI 总线、面板、背光 PWM（初始化后背光为最亮） */
void st7789_init(void);

/* 整屏填充 */
void st7789_fill(uint16_t color);

/* 填充矩形区域（自动裁掉越界部分） */
void st7789_fill_rect(int x, int y, int w, int h, uint16_t color);

/* 贴一张 RGB565 位图到 (x, y)，自动裁剪越界区域 */
void st7789_blit(int x, int y, int w, int h, const uint16_t *pix);

/* 背光亮度 0..100（%） */
void st7789_backlight(uint8_t percent);

#ifdef __cplusplus
}
#endif

#endif /* ST7789_H_ */
