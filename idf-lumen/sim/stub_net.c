/*
 * 主机预览器用的网络 / 天气桩
 *
 * 板子上这两个模块要连 WiFi、跑 TLS；PC 上没必要，直接给一份
 * 固定的北京秋末数据，让 UI 在真实像素下跑起来。
 * 想调试别的天气状态，改下面的表即可。
 */
#include <string.h>

#include "netmgr.h"
#include "weather.h"

/* ------------------------------------------------------------------ netmgr */
static int s_state = NET_ONLINE;

esp_err_t netmgr_init(void) { return ESP_OK; }
void netmgr_poll(void) {}
net_state_t netmgr_state(void) { return (net_state_t)s_state; }
bool netmgr_online(void) { return s_state == NET_ONLINE; }
bool netmgr_has_cred(void) { return true; }
const char *netmgr_ip(void) { return "192.168.1.42"; }
const char *netmgr_ssid(void) { return "HomeWiFi"; }
const char *netmgr_status_text(void) { return s_state == NET_ONLINE ? "已连接" : "未连接"; }
esp_err_t netmgr_connect(void) { return ESP_OK; }
void netmgr_forget(void) { s_state = NET_IDLE; }

esp_err_t netmgr_portal_open(void) { return ESP_OK; }
void netmgr_portal_close(void) {}
bool netmgr_portal_active(void) { return true; }
bool netmgr_portal_ready(void) { return true; }
const char *netmgr_portal_ssid(void) { return "LUMEN-A1B2"; }
const char *netmgr_portal_url(void) { return "192.168.4.1"; }

/* ------------------------------------------------------------------ weather */
static const weather_t MOCK = {
    .valid = true,
    .code = 2,
    .temp = 14,
    .feels = 12,
    .humidity = 46,
    .wind = 13,
    .pressure = 1016,
    .city = "北京",
    .hour0 = 20,
    .h_temp = { 14, 13, 12, 11, 10, 10, 9, 9, 8, 8, 9, 11,
                13, 15, 17, 18, 19, 20, 20, 19, 18, 16, 15, 14 },
    .h_code = { 2, 2, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0,
                0, 0, 1, 1, 2, 2, 2, 2, 2, 3, 3, 2 },
    .h_pop  = { 10, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                0, 0, 0, 5, 10, 15, 20, 25, 30, 35, 25, 15 },
    .d_code = { 2, 0, 3, 61, 80, 1, 0 },
    .d_max  = { 20, 21, 19, 15, 17, 20, 21 },
    .d_min  = { 9, 10, 8, 6, 7, 9, 10 },
    .updated = 0,
};

void weather_init(void) {}
void weather_refresh(void) {}
bool weather_busy(void) { return false; }
int weather_age(void) { return 84; }
const char *weather_status(void) { return "已更新"; }

bool weather_snapshot(weather_t *out)
{
    *out = MOCK;
    return true;
}
