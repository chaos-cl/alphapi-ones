/*
 * LUMEN 移植层：把 AlphaPi One S 的 ST7789 屏、4 个按键、背光、NVS 设置
 * 接到框架的 lm_port_t 上。
 *
 * 屏幕用法：板载屏 160x128，LUMEN 画布也开到 160x128，逐页 1:1 刷写，
 * 不再做居中缩放，界面按整屏排版。中文由 GB2312 16x16 点阵字库补足。
 */
#ifndef PORT_LUMEN_H
#define PORT_LUMEN_H

#include "lm_ui.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 初始化按键、背光、屏幕边框（需在 st7789_init() 之后调用） */
void port_init(void);

/* 取得移植接口 */
const lm_port_t *port_get(void);

#ifdef __cplusplus
}
#endif

#endif /* PORT_LUMEN_H */
