/*
 * 主机预览器的 port 实现：把 LUMEN 的输出接到一块内存屏幕。
 *
 * 和真实 port 的差别只有三处：
 *   - millis 由 sim 手动推进（确定性，便于截某一帧）
 *   - read_keys 恒为 0，按键通过 lm_ui_post() 注入
 *   - flush 只把变化的页拷进 shadow，供 dump 成 PGM
 */
#ifndef HOST_PORT_H
#define HOST_PORT_H

#include <stdint.h>

#include "lm_ui.h"

void host_port_reset(void);
const lm_port_t *host_port(void);

/* 推进模拟时钟（只影响 millis，动画由 lm_ui_step 的 dt 驱动） */
void host_port_advance(uint32_t ms);

/* 当前完整帧缓冲（LM_PAGES * LM_W，page 格式） */
const uint8_t *host_port_fb(void);

#endif
