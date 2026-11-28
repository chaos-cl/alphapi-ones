/*
 * SC7A20 三轴加速度计驱动（AlphaPi One S 板载）。
 *
 * 硬件：I2C 地址 0x18，SDA=GPIO39，SCL=GPIO40，400kHz。
 * 寄存器与 LIS2DH 系列兼容：
 *   0x0F WHO_AM_I    0x20 CTRL_REG1   0x23 CTRL_REG4   0x28.. OUT_X_L..
 * 读数要点：多字节读必须把子地址 OR 0x80（自动递增），否则三轴读到同一个值。
 */
#ifndef SC7A20_H
#define SC7A20_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SC7A20_ADDR     0x18
#define SC7A20_PIN_SDA  39
#define SC7A20_PIN_SCL  40

/* 初始化 I2C 总线 + 传感器。成功返回 ESP_OK，并把 present 置真 */
esp_err_t sc7a20_init(void);

/* 是否探测到传感器（WHO_AM_I 匹配） */
bool sc7a20_present(void);

/* 读三轴加速度，单位 mg（±2g 量程，1mg/LSB）。offset 会先被减掉 */
esp_err_t sc7a20_read_mg(int16_t *x, int16_t *y, int16_t *z);

/* 把当前读数当作零点（水平校准） */
esp_err_t sc7a20_tare(void);

/* 清掉零点校准 */
void sc7a20_untare(void);

/* 扫一遍 I2C 总线（0x08..0x77），把有应答的地址写进 found。
 * 返回找到的设备个数（可能大于 max，found 只填前 max 个）。
 * 总线尚未初始化时会顺手初始化，因此可在诊断页直接调用。 */
int sc7a20_scan(uint8_t *found, int max);

#ifdef __cplusplus
}
#endif

#endif /* SC7A20_H */
