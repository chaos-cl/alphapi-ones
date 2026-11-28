/*
 * weather 实现
 *
 * 网络请求用 esp_http_client；JSON 用 cJSON（IDF 自带）。
 * 所有大缓冲都放静态区：TLS 握手本身就要吃几 KB 栈，别再给任务栈加负担。
 */
#include "weather.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "netmgr.h"

static const char *TAG = "weather";

#define HTTP_BUF     8192
#define REFRESH_S     600     /* 自动刷新间隔 */
#define RETRY_GAP_S    20     /* 失败后重试间隔 */

/* 定位失败时的兜底城市（北京） */
#define FALLBACK_CITY "北京"
#define FALLBACK_LAT  39.9042
#define FALLBACK_LON  116.4074

static weather_t s_wx;
static SemaphoreHandle_t s_lock;
static char s_buf[HTTP_BUF];          /* HTTP 响应（BSS，避开任务栈） */

static const char *s_status = "等待网络";
static volatile bool s_busy;
static volatile bool s_want;
static int  s_last_try = -1000;

static double s_lat = FALLBACK_LAT, s_lon = FALLBACK_LON;
static char s_city[20] = FALLBACK_CITY;

static int now_s(void) { return (int)(xTaskGetTickCount() * portTICK_PERIOD_MS / 1000); }

/* ------------------------------------------------------------------ HTTP */
static bool http_get(const char *url, char *buf, int cap, int *out_len)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 12000,
        .buffer_size = 2048,
        .buffer_size_tx = 512,
        .crt_bundle_attach = esp_crt_bundle_attach,
    };

    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return false;
    esp_http_client_set_header(c, "User-Agent", "lumen-weather/1.0");

    bool ok = false;
    int total = 0;

    if (esp_http_client_open(c, 0) != ESP_OK) {
        ESP_LOGW(TAG, "连接失败: %.60s", url);
        goto out;
    }
    esp_http_client_fetch_headers(c);

    while (total < cap - 1) {
        int r = esp_http_client_read(c, buf + total, cap - 1 - total);
        if (r <= 0) break;
        total += r;
    }
    buf[total] = 0;

    int code = esp_http_client_get_status_code(c);
    if (code == 200 && total > 0) {
        ok = true;
    } else {
        ESP_LOGW(TAG, "HTTP %d, %d 字节", code, total);
    }

out:
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (ok && out_len) *out_len = total;
    return ok;
}

/* --------------------------------------------------------------- 定位 */
static double jnum(cJSON *o, const char *k)
{
    cJSON *i = cJSON_GetObjectItem(o, k);
    return cJSON_IsNumber(i) ? i->valuedouble : 0.0;
}

static const char *jstr(cJSON *o, const char *k)
{
    cJSON *i = cJSON_GetObjectItem(o, k);
    return cJSON_IsString(i) ? i->valuestring : NULL;
}

static bool locate_ipapi(void)
{
    if (!http_get("http://ip-api.com/json/?lang=zh-CN"
                  "&fields=status,city,lat,lon", s_buf, sizeof(s_buf), NULL)) {
        return false;
    }
    cJSON *r = cJSON_Parse(s_buf);
    if (!r) return false;

    bool ok = false;
    const char *st = jstr(r, "status");
    const char *city = jstr(r, "city");
    double lat = jnum(r, "lat"), lon = jnum(r, "lon");
    if (st && !strcmp(st, "success") && city && lat != 0 && lon != 0) {
        snprintf(s_city, sizeof(s_city), "%s", city);
        s_lat = lat;
        s_lon = lon;
        ok = true;
    }
    cJSON_Delete(r);
    return ok;
}

static bool locate_ipwho(void)
{
    if (!http_get("http://ipwho.is/", s_buf, sizeof(s_buf), NULL)) return false;
    cJSON *r = cJSON_Parse(s_buf);
    if (!r) return false;

    bool ok = false;
    cJSON *succ = cJSON_GetObjectItem(r, "success");
    const char *city = jstr(r, "city");
    double lat = jnum(r, "latitude"), lon = jnum(r, "longitude");
    if (cJSON_IsTrue(succ) && city && lat != 0 && lon != 0) {
        snprintf(s_city, sizeof(s_city), "%s", city);
        s_lat = lat;
        s_lon = lon;
        ok = true;
    }
    cJSON_Delete(r);
    return ok;
}

static bool locate(void)
{
    if (locate_ipapi()) return true;
    ESP_LOGW(TAG, "ip-api 失败，换 ipwho.is");
    if (locate_ipwho()) return true;
    ESP_LOGW(TAG, "定位失败，使用默认城市 %s", FALLBACK_CITY);
    snprintf(s_city, sizeof(s_city), "%s", FALLBACK_CITY);
    s_lat = FALLBACK_LAT;
    s_lon = FALLBACK_LON;
    return false;
}

/* --------------------------------------------------------------- 天气 */
static int arr_num(cJSON *arr, int i, int fallback)
{
    cJSON *it = cJSON_GetArrayItem(arr, i);
    if (!cJSON_IsNumber(it)) return fallback;
    return (int)lround(it->valuedouble);
}

static bool fetch_weather(void)
{
    char url[420];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,relative_humidity_2m,apparent_temperature,"
             "weather_code,wind_speed_10m,pressure_msl"
             "&hourly=temperature_2m,weather_code,precipitation_probability"
             "&daily=weather_code,temperature_2m_max,temperature_2m_min"
             "&timezone=auto&forecast_days=%d&forecast_hours=%d",
             s_lat, s_lon, WX_DAYS, WX_HOURS);

    if (!http_get(url, s_buf, sizeof(s_buf), NULL)) return false;

    cJSON *root = cJSON_Parse(s_buf);
    if (!root) {
        ESP_LOGE(TAG, "JSON 解析失败");
        return false;
    }

    cJSON *cur = cJSON_GetObjectItem(root, "current");
    cJSON *temp = cur ? cJSON_GetObjectItem(cur, "temperature_2m") : NULL;
    if (!cJSON_IsNumber(temp)) {
        cJSON_Delete(root);
        ESP_LOGE(TAG, "没有 current.temperature_2m");
        return false;
    }

    weather_t w = { 0 };
    w.valid    = true;
    w.temp     = (int)lround(temp->valuedouble);
    w.feels    = (int)lround(jnum(cur, "apparent_temperature"));
    w.humidity = (int)lround(jnum(cur, "relative_humidity_2m"));
    w.code     = (int)lround(jnum(cur, "weather_code"));
    w.wind     = (int)lround(jnum(cur, "wind_speed_10m"));
    w.pressure = (int)lround(jnum(cur, "pressure_msl"));
    snprintf(w.city, sizeof(w.city), "%s", s_city);

    const char *t = jstr(cur, "time");                    /* "2026-11-26T21:15" */
    w.hour0 = (t && strlen(t) >= 13) ? atoi(t + 11) : 0;

    cJSON *hourly = cJSON_GetObjectItem(root, "hourly");
    if (hourly) {
        cJSON *ht = cJSON_GetObjectItem(hourly, "temperature_2m");
        cJSON *hc = cJSON_GetObjectItem(hourly, "weather_code");
        cJSON *hp = cJSON_GetObjectItem(hourly, "precipitation_probability");
        int n = ht ? cJSON_GetArraySize(ht) : 0;
        for (int i = 0; i < WX_HOURS; i++) {
            if (i < n) {
                w.h_temp[i] = arr_num(ht, i, w.temp);
                w.h_code[i] = arr_num(hc, i, w.code);
                w.h_pop[i]  = arr_num(hp, i, 0);
            } else {
                w.h_temp[i] = w.temp;
                w.h_code[i] = w.code;
                w.h_pop[i]  = 0;
            }
        }
    }

    cJSON *daily = cJSON_GetObjectItem(root, "daily");
    if (daily) {
        cJSON *dc = cJSON_GetObjectItem(daily, "weather_code");
        cJSON *dmax = cJSON_GetObjectItem(daily, "temperature_2m_max");
        cJSON *dmin = cJSON_GetObjectItem(daily, "temperature_2m_min");
        int n = dc ? cJSON_GetArraySize(dc) : 0;
        for (int i = 0; i < WX_DAYS; i++) {
            if (i < n) {
                w.d_code[i] = arr_num(dc, i, 0);
                w.d_max[i]  = arr_num(dmax, i, w.temp);
                w.d_min[i]  = arr_num(dmin, i, w.temp);
            } else {
                w.d_code[i] = w.code;
                w.d_max[i] = w.d_min[i] = w.temp;
            }
        }
    }

    cJSON_Delete(root);

    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(200)) == pdTRUE) {
        s_wx = w;
        s_wx.updated = (int)now_s();
        xSemaphoreGive(s_lock);
    }
    ESP_LOGI(TAG, "%s %.1f,%.1f  %d°C %s", w.city, s_lat, s_lon, w.temp, weather_text(w.code));
    return true;
}

/* ---------------------------------------------------------------- 任务 */
static void weather_task(void *arg)
{
    (void)arg;
    bool located = false;

    for (;;) {
        if (!netmgr_online()) {
            s_status = "等待网络";
            s_busy = false;
            vTaskDelay(pdMS_TO_TICKS(800));
            continue;
        }

        int t = now_s();
        bool stale = !s_wx.valid || (t - s_wx.updated) > REFRESH_S;
        bool may_retry = (t - s_last_try) > RETRY_GAP_S;

        if ((s_want || stale) && may_retry) {
            s_want = false;
            s_last_try = t;
            s_busy = true;

            if (!located) {
                s_status = "定位中";
                located = true;          /* 失败也只试一次，避免反复卡住 */
                locate();
            }
            s_status = "获取中";
            s_status = fetch_weather() ? "已更新" : "获取失败";
            s_busy = false;
        }

        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

/* ---------------------------------------------------------------- 接口 */
void weather_init(void)
{
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    s_wx.valid = false;
    s_wx.updated = 0;
    xTaskCreate(weather_task, "weather", 10240, NULL, 3, NULL);
}

void weather_refresh(void) { s_want = true; }
bool weather_busy(void) { return s_busy; }

int weather_age(void)
{
    if (!s_wx.valid) return -1;
    return now_s() - s_wx.updated;
}

const char *weather_status(void) { return s_status; }

bool weather_snapshot(weather_t *out)
{
    if (!s_lock) return false;
    bool ok = false;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (s_wx.valid) {
            *out = s_wx;
            ok = true;
        }
        xSemaphoreGive(s_lock);
    }
    return ok;
}
