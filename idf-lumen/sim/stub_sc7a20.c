/*
 * 主机预览器的 SC7A20 替身：给传感器页一份有意义的假数据，
 * 这样预览图里能看到水平仪气泡、三轴条、姿态角都处于工作状态。
 *
 * 板子平放但略微倾斜：X=32mg  Y=-18mg  Z=1004mg
 */
#include <stddef.h>

#include "sc7a20.h"

esp_err_t sc7a20_init(void) { return ESP_OK; }

bool sc7a20_present(void) { return true; }

esp_err_t sc7a20_read_mg(int16_t *x, int16_t *y, int16_t *z)
{
    if (x) *x = 32;
    if (y) *y = -18;
    if (z) *z = 1004;
    return ESP_OK;
}

esp_err_t sc7a20_tare(void) { return ESP_OK; }

void sc7a20_untare(void) {}

/* 诊断页要的总线扫描：预览器里固定只有加速度计一个设备 */
int sc7a20_scan(uint8_t *found, int max)
{
    if (found && max > 0) found[0] = 0x18;
    return 1;
}
