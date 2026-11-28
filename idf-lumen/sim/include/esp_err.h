/* 主机预览器用的最小 esp_err.h 桩：只覆盖 sim 目录需要的部分。 */
#ifndef SIM_ESP_ERR_H
#define SIM_ESP_ERR_H

typedef int esp_err_t;

#define ESP_OK          0
#define ESP_FAIL        -1
#define ESP_ERR_NO_MEM  0x101
#define ESP_ERR_INVALID_STATE 0x103

#endif
