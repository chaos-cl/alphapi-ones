/* 天气图标：太阳 / 云 / 雨 / 雪 / 雷，全部按尺寸程序化绘制 */
#ifndef WX_ICONS_H
#define WX_ICONS_H

#include "lm_gfx.h"

/* kind 取 weather.h 的 wx_kind_t；s 为整体宽度基准；phase 为秒（驱动动画） */
void wx_icon(lm_gfx_t *g, int kind, float cx, float cy, float s, float phase);

#endif
