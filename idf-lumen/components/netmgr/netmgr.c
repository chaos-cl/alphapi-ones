/*
 * netmgr 实现：STA 自动连接 + SoftAP 配网
 *
 * 线程模型
 *   - WiFi/IP 事件在系统事件任务里只改标志
 *   - 配网流程在独立任务里跑（扫描要阻塞 1~3 秒，不能卡 UI）
 *   - 状态机由 netmgr_poll() 在 UI 帧循环里推进
 *   - 只有配网任务与 UI 任务会碰 httpd，事件任务不碰
 */
#include "netmgr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "portal_html.h"

static const char *TAG = "netmgr";

#define NVS_NS       "netmgr"
#define SCAN_MAX     20
#define RETRY_MAX    4
#define TRY_TIMEOUT  15000   /* ms: 单次连接等 IP 的上限 */
#define RETRY_GAP     4000   /* ms: 失败后重连间隔       */
#define PORTAL_LINGER 4000   /* ms: 连上后让手机多看一眼再关热点 */

typedef struct {
    char ssid[33];
    int  rssi;
    bool enc;
    uint8_t chan;
} ap_item_t;

static struct {
    bool inited, have_cred, online;
    net_state_t st;
    char ssid[33], pass[65], ip[16];

    int      retry;
    uint32_t t_state;       /* 进入当前状态 / 上次失败的时刻 */
    uint32_t t_portal_stop; /* 非 0：到点关闭配网 */

    /* 诊断：密码错/找不到 AP/握手超时 各自表现不同，必须区分开 */
    int      last_reason;   /* 最近一次 STA_DISCONNECTED 的 reason */
    bool     auth_fail;     /* 凭据类错误，重试无意义 */
    int      connect_err;   /* 最近一次 esp_wifi_connect() 的返回码 */
    uint8_t  ap_chan;       /* 目标 AP 的信道，0=未知 */
    int      apply_stage;   /* 1 = 等 STA 断开后写入新配置 */
    int      apply_try;

    bool     portal_active, portal_ready;
    char     portal_ssid[33];
    httpd_handle_t httpd;
    esp_netif_t *ap_netif;

    volatile int scan_state; /* 0 idle / 1 busy / 2 done */
    int      nap;
    ap_item_t ap[SCAN_MAX];
} s;

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

/* 有界字符串拷贝，保证 NUL 结尾（避免 strncpy 截断告警） */
static void copy_str(char *dst, size_t cap, const char *src)
{
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

/* 手机上手动输入最容易带出首尾空格（输入法/复制粘贴），直接裁掉 */
static void trim_inplace(char *s);

/* ------------------------------------------------------------------ NVS */
static bool cred_load(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return false;

    size_t n = sizeof(s.ssid);
    esp_err_t e = nvs_get_str(h, "ssid", s.ssid, &n);
    n = sizeof(s.pass);
    if (e == ESP_OK) e = nvs_get_str(h, "pass", s.pass, &n);
    nvs_close(h);

    if (e != ESP_OK || !s.ssid[0]) {
        s.ssid[0] = s.pass[0] = 0;
        return false;
    }

    /* 旧版 url_decode 会把字段分隔符后面的内容一起吞进 SSID，存成
     * "MyHome-2.4G&pass=12345678" 这种，连接时必然 NO_AP_FOUND。
     * 这类脏数据直接作废，让用户重新配一次网 */
    if (strstr(s.ssid, "&pass=") || strstr(s.ssid, "&ssid=")) {
        ESP_LOGW(TAG, "NVS 里的 SSID 含表单分隔符，是旧解析 bug 写坏的，已作废：%s", s.ssid);
        s.ssid[0] = s.pass[0] = 0;
        return false;
    }

    /* 旧固件存进去的凭据可能带首尾空格，读出来顺手清一次 */
    trim_inplace(s.ssid);
    trim_inplace(s.pass);
    return true;
}

static void cred_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "ssid", s.ssid);
    nvs_set_str(h, "pass", s.pass);
    nvs_commit(h);
    nvs_close(h);
}

static void cred_erase(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_erase_key(h, "ssid");
    nvs_erase_key(h, "pass");
    nvs_commit(h);
    nvs_close(h);
}

/* -------------------------------------------------------------- 事件回调 */
static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_START) {
            if (s.have_cred) s.connect_err = esp_wifi_connect();
        } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            const wifi_event_sta_disconnected_t *e =
                (const wifi_event_sta_disconnected_t *)data;
            int reason = e ? (int)e->reason : -1;
            bool was_online = s.online;

            s.last_reason = reason;
            s.online = false;
            s.ip[0] = 0;

            /* 主动 disconnect() 会回一个 ASSOC_LEAVE，这不是故障，
             * 换凭据时必然出现一次，绝不能因此把状态打成失败 */
            if (reason == WIFI_REASON_ASSOC_LEAVE) {
                ESP_LOGI(TAG, "主动断开 reason=%d", reason);
                return;
            }

            if (s.st == NET_ONLINE || s.st == NET_TRYING) {
                s.st = NET_FAILED;
                s.t_state = now_ms();
                if (!was_online) s.retry++;
            }

            /* 密码错 / 找不到 AP / 握手超时：重试多少次都一样，标记出来
             * 让 poll 别再空转，也让网页能告诉用户到底卡在哪一步 */
            if (reason == WIFI_REASON_AUTH_FAIL ||
                reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                reason == WIFI_REASON_HANDSHAKE_TIMEOUT ||
                reason == WIFI_REASON_NO_AP_FOUND ||
                reason == WIFI_REASON_AUTH_EXPIRE) {
                s.auth_fail = true;
            }
            ESP_LOGW(TAG, "STA 断开 reason=%d%s", reason, s.auth_fail ? "（凭据类错误）" : "");
        }
        return;
    }

    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = (const ip_event_got_ip_t *)data;
        snprintf(s.ip, sizeof(s.ip), IPSTR, IP2STR(&e->ip_info.ip));
        s.online = true;
        s.st = NET_ONLINE;
        s.retry = 0;
        s.auth_fail = false;
        s.last_reason = 0;
        if (s.portal_active) s.t_portal_stop = now_ms() + PORTAL_LINGER;
        ESP_LOGI(TAG, "获得 IP %s", s.ip);
    }
}

/* ------------------------------------------------------------ 初始化 */
static esp_err_t ensure_wifi(void)
{
    if (s.inited) return ESP_OK;

    esp_err_t e = esp_netif_init();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return e;
    e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) return e;

    if (!esp_netif_create_default_wifi_sta()) return ESP_FAIL;

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    /* 默认国家码是 "01"(WORLD)，只认 1~11 信道。国内路由器自动选到
     * 12/13 信道时，S2 会扫不到或连不上，表现为"密码正确却连不上"。
     * 必须显式按 CN 放开到 13 信道 */
    wifi_country_t cc = {
        .cc           = "CN",
        .schan        = 1,
        .nchan        = 13,
        .max_tx_power = 20,
        .policy       = WIFI_COUNTRY_POLICY_MANUAL,
    };
    if (esp_wifi_set_country(&cc) != ESP_OK) {
        ESP_LOGW(TAG, "设置国家码失败，12/13 信道可能不可用");
    }

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    s.have_cred = cred_load();

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());

    s.inited = true;
    ESP_LOGI(TAG, "wifi 就绪，凭据=%s", s.have_cred ? s.ssid : "无");
    return ESP_OK;
}

static esp_err_t apply_sta_config(void)
{
    wifi_config_t wc = { 0 };
    size_t n = strlen(s.ssid);
    if (n > sizeof(wc.sta.ssid)) n = sizeof(wc.sta.ssid);
    memcpy(wc.sta.ssid, s.ssid, n);
    n = strlen(s.pass);
    if (n > sizeof(wc.sta.password)) n = sizeof(wc.sta.password);
    memcpy(wc.sta.password, s.pass, n);

    wc.sta.threshold.authmode = WIFI_AUTH_OPEN;      /* 扫描阶段不过滤加密方式 */
    wc.sta.scan_method        = WIFI_ALL_CHANNEL_SCAN; /* 默认 FAST_SCAN 会漏掉弱信道 */
    wc.sta.sort_method        = WIFI_CONNECT_AP_BY_SIGNAL;
    wc.sta.failure_retry_cnt  = 8;                   /* 弱信号下多给几次机会 */
    wc.sta.pmf_cfg.capable    = true;                /* 兼容 WPA3 过渡模式 */
    wc.sta.pmf_cfg.required   = false;

    esp_err_t e = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "set_config 失败：%s（ssid=%s len=%d）",
                 esp_err_to_name(e), s.ssid, (int)strlen(s.pass));
    }
    return e;
}

/* ------------------------------------------------------------- 对外状态 */
net_state_t netmgr_state(void) { return s.inited ? s.st : NET_OFF; }
bool netmgr_online(void) { return s.online; }
bool netmgr_has_cred(void) { return s.have_cred; }
const char *netmgr_ip(void) { return s.ip; }
const char *netmgr_ssid(void) { return s.ssid; }

const char *netmgr_status_text(void)
{
    switch (s.st) {
    case NET_ONLINE: return "已连接";
    case NET_TRYING: return "连接中";
    case NET_FAILED: return "连接失败";
    case NET_IDLE:   return s.have_cred ? "未连接" : "未设置网络";
    default:         return "网络关闭";
    }
}

esp_err_t netmgr_init(void)
{
    if (ensure_wifi() != ESP_OK) return ESP_FAIL;
    if (s.have_cred) {
        apply_sta_config();
        s.st = NET_TRYING;
        s.t_state = now_ms();
        s.connect_err = esp_wifi_connect();
        ESP_LOGI(TAG, "开机自动连接 %s -> %s", s.ssid, esp_err_to_name(s.connect_err));
    } else {
        s.st = NET_IDLE;
    }
    return ESP_OK;
}

esp_err_t netmgr_connect(void)
{
    if (ensure_wifi() != ESP_OK) return ESP_FAIL;
    if (!s.have_cred) return ESP_ERR_INVALID_STATE;
    if (s.st == NET_ONLINE) return ESP_OK;

    s.retry      = 0;
    s.auth_fail  = false;
    s.last_reason = 0;
    s.st = NET_TRYING;
    s.t_state = now_ms();

    esp_wifi_disconnect();          /* 清掉可能卡住的旧尝试 */
    apply_sta_config();
    s.connect_err = esp_wifi_connect();
    return s.connect_err;
}

void netmgr_forget(void)
{
    cred_erase();
    s.have_cred = false;
    s.ssid[0] = s.pass[0] = 0;
    s.online = false;
    s.ip[0] = 0;
    s.st = NET_IDLE;
    s.apply_stage = 0;
    if (s.inited) esp_wifi_disconnect();
}

void netmgr_poll(void)
{
    if (!s.inited) return;
    uint32_t t = now_ms();

    if (s.t_portal_stop && (int32_t)(t - s.t_portal_stop) >= 0) {
        s.t_portal_stop = 0;
        netmgr_portal_close();
        return;
    }

    /* 新凭据落地：esp_wifi_disconnect() 是异步的，必须等它真正断开再
     * set_config，否则驱动直接返回 ESP_ERR_WIFI_STATE，新密码白填 */
    if (s.apply_stage == 1) {
        if (apply_sta_config() == ESP_OK) {
            s.apply_stage = 0;
            s.st = NET_TRYING;
            s.t_state = t;
            s.connect_err = esp_wifi_connect();
            ESP_LOGI(TAG, "新凭据已生效 %s connect=%s",
                     s.ssid, esp_err_to_name(s.connect_err));
        } else if (++s.apply_try > 60) {
            s.apply_stage = 0;
            s.st = NET_FAILED;
            ESP_LOGE(TAG, "配置写入失败，放弃本次连接");
        }
    }

    if (s.st == NET_TRYING && (uint32_t)(t - s.t_state) > TRY_TIMEOUT) {
        s.st = NET_FAILED;
        s.t_state = t;
        ESP_LOGW(TAG, "连接超时：%d ms 内没拿到 IP（可能 DHCP 慢或信道不匹配）", TRY_TIMEOUT);
    }

    /* 凭据类错误（密码错/找不到 AP）重试没有意义，只会让用户多等一分多钟 */
    if (s.st == NET_FAILED && s.have_cred && !s.auth_fail &&
        s.retry < RETRY_MAX && (uint32_t)(t - s.t_state) > RETRY_GAP) {
        s.retry++;
        s.st = NET_TRYING;
        s.t_state = t;
        apply_sta_config();
        s.connect_err = esp_wifi_connect();
        ESP_LOGI(TAG, "重连 %d/%d -> %s", s.retry, RETRY_MAX, esp_err_to_name(s.connect_err));
    }
}

/* --------------------------------------------------------------- 扫描 */
static void scan_sort(void)
{
    for (int i = 1; i < s.nap; i++) {
        ap_item_t v = s.ap[i];
        int j = i - 1;
        while (j >= 0 && s.ap[j].rssi < v.rssi) {
            s.ap[j + 1] = s.ap[j];
            j--;
        }
        s.ap[j + 1] = v;
    }
}

static void scan_run(void)
{
    static wifi_ap_record_t recs[SCAN_MAX];

    s.scan_state = 1;
    s.nap = 0;

    wifi_scan_config_t cfg = { 0 };
    cfg.show_hidden = false;
    cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    cfg.scan_time.active.min = 60;
    cfg.scan_time.active.max = 150;

    if (esp_wifi_scan_start(&cfg, true) == ESP_OK) {
        uint16_t n = SCAN_MAX;
        if (esp_wifi_scan_get_ap_records(&n, recs) == ESP_OK) {
            for (int i = 0; i < n && s.nap < SCAN_MAX; i++) {
                const char *ssid = (const char *)recs[i].ssid;
                if (!ssid[0]) continue;                       /* 隐藏网络跳过 */
                bool dup = false;
                for (int k = 0; k < s.nap; k++) {
                    if (!strcmp(s.ap[k].ssid, ssid)) { dup = true; break; }
                }
                if (dup) continue;
                copy_str(s.ap[s.nap].ssid, sizeof(s.ap[0].ssid), ssid);
                s.ap[s.nap].rssi = recs[i].rssi;
                s.ap[s.nap].enc  = recs[i].authmode != WIFI_AUTH_OPEN;
                s.ap[s.nap].chan = recs[i].primary;
                s.nap++;
            }
            scan_sort();
        }
    } else {
        ESP_LOGW(TAG, "扫描失败");
    }
    s.scan_state = 2;
}

/* --------------------------------------------------------- HTTP 处理 */
static int read_body(httpd_req_t *r, char *buf, int cap)
{
    int total = 0;
    while (total < cap - 1) {
        int n = httpd_req_recv(r, buf + total, (size_t)(cap - 1 - total));
        if (n <= 0) {
            if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
            break;
        }
        total += n;
    }
    buf[total] = 0;
    return total;
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* 解码单个表单字段。注意必须停在 '&'：body 形如
 *   ssid=MyHome-2.4G&pass=12345678
 * 若不在 '&' 处截断，ssid 会变成 "MyHome-2.4G&pass=12345678"，
 * 板子就去找一个根本不存在的网络（reason 201 / NO_AP_FOUND）。
 * 值里真正的 '&' 浏览器会编码成 %26，走下面的 '%' 分支，不受影响。 */
static void url_decode(const char *src, char *dst, int cap)
{
    int o = 0;
    for (int i = 0; src[i] && src[i] != '&' && o < cap - 1; i++) {
        if (src[i] == '+') {
            dst[o++] = ' ';
        } else if (src[i] == '%' && src[i + 1] && src[i + 2]) {
            int hi = hexval(src[i + 1]), lo = hexval(src[i + 2]);
            if (hi < 0 || lo < 0) break;
            dst[o++] = (char)((hi << 4) | lo);
            i += 2;
        } else {
            dst[o++] = src[i];
        }
    }
    dst[o] = 0;
}

static bool form_get(const char *body, const char *key, char *out, int cap)
{
    char pat[24];
    snprintf(pat, sizeof(pat), "%s=", key);
    size_t kl = strlen(pat);
    for (const char *p = body; (p = strstr(p, pat)) != NULL; p += kl) {
        if (p == body || p[-1] == '&') {
            url_decode(p + kl, out, cap);
            return true;
        }
    }
    out[0] = 0;
    return false;
}

static void json_escape(const char *s, char *o, int cap)
{
    int n = 0;
    for (; *s && n < cap - 2; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { o[n++] = '\\'; o[n++] = (char)c; }
        else if (c < 0x20) { o[n++] = ' '; }
        else o[n++] = (char)c;
    }
    o[n] = 0;
}

static esp_err_t h_root(httpd_req_t *r)
{
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, PORTAL_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_scan(httpd_req_t *r)
{
    static char buf[1600];
    int n = 0;
    n += snprintf(buf + n, sizeof(buf) - (size_t)n,
                  "{\"scanning\":%s,\"aps\":[", s.scan_state == 1 ? "true" : "false");
    for (int i = 0; i < s.nap && n < (int)sizeof(buf) - 120; i++) {
        char esc[80];
        json_escape(s.ap[i].ssid, esc, sizeof(esc));
        n += snprintf(buf + n, sizeof(buf) - (size_t)n,
                      "%s{\"s\":\"%s\",\"r\":%d,\"e\":%d}",
                      i ? "," : "", esc, s.ap[i].rssi, s.ap[i].enc ? 1 : 0);
    }
    n += snprintf(buf + n, sizeof(buf) - (size_t)n, "]}");

    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, buf, n);
}

static esp_err_t h_status(httpd_req_t *r)
{
    char buf[200];
    int n = snprintf(buf, sizeof(buf),
                     "{\"st\":%d,\"ip\":\"%s\",\"ssid\":\"%s\",\"portal\":%s,"
                     "\"r\":%d,\"ch\":%d,\"ce\":%d}",
                     (int)s.st, s.ip, s.ssid, s.portal_ready ? "true" : "false",
                     s.last_reason, (int)s.ap_chan, s.connect_err);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, buf, n);
}

/* 手机上手动输入最容易带出首尾空格（输入法/复制粘贴），直接裁掉 */
static void trim_inplace(char *s)
{
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);

    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                 s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = 0;
    }
}

static esp_err_t h_save(httpd_req_t *r)
{
    char body[512], ssid[64] = { 0 }, pass[96] = { 0 };
    read_body(r, body, sizeof(body));
    form_get(body, "ssid", ssid, sizeof(ssid));
    form_get(body, "pass", pass, sizeof(pass));
    trim_inplace(ssid);
    trim_inplace(pass);

    if (!ssid[0]) {
        httpd_resp_set_status(r, "400 Bad Request");
        return httpd_resp_sendstr(r, "SSID 不能为空");
    }

    copy_str(s.ssid, sizeof(s.ssid), ssid);
    copy_str(s.pass, sizeof(s.pass), pass);
    cred_save();
    s.have_cred = true;
    s.retry      = 0;
    s.auth_fail  = false;
    s.last_reason = 0;

    /* 记下目标 AP 的信道：12/13 信道在没设国家码时连不上 */
    s.ap_chan = 0;
    for (int i = 0; i < s.nap; i++) {
        if (!strcmp(s.ap[i].ssid, s.ssid)) { s.ap_chan = s.ap[i].chan; break; }
    }

    s.st = NET_TRYING;
    s.t_state = now_ms();

    /* 顺序很重要：先断开正在进行的尝试，再写新配置，最后重连。
     * 若 STA 仍处于 connecting，直接 set_config/connect 会被驱动以
     * ESP_ERR_WIFI_STATE 拒掉，新密码等于没生效 —— 这正是"密码对却
     * 一直提示连接失败"的根因。
     * esp_wifi_disconnect() 是异步的，所以真正的 set_config 放到
     * netmgr_poll 里等断开落地后再做 */
    esp_wifi_disconnect();
    s.apply_stage = 1;
    s.apply_try   = 0;

    ESP_LOGI(TAG, "收到凭据：%s（密码 %d 位，信道 %d）",
             s.ssid, (int)strlen(s.pass), s.ap_chan);

    /* 让手机先看到结果页，再回到主页看连接进度 */
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_status(r, "303 See Other");
    httpd_resp_set_hdr(r, "Location", "/?saved=1");
    return httpd_resp_send(r, SAVED_HTML, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_forget(httpd_req_t *r)
{
    netmgr_forget();
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, "{\"ok\":true}");
}

static esp_err_t start_httpd(void)
{
    httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
    hc.max_uri_handlers = 8;
    hc.stack_size = 6144;
    hc.lru_purge_enable = true;
    hc.uri_match_fn = httpd_uri_match_wildcard;

    if (httpd_start(&s.httpd, &hc) != ESP_OK) {
        ESP_LOGE(TAG, "httpd 启动失败");
        s.httpd = NULL;
        return ESP_FAIL;
    }

    static const httpd_uri_t uris[] = {
        { .uri = "/",       .method = HTTP_GET,  .handler = h_root },
        { .uri = "/scan",   .method = HTTP_GET,  .handler = h_scan },
        { .uri = "/status", .method = HTTP_GET,  .handler = h_status },
        { .uri = "/save",   .method = HTTP_POST, .handler = h_save },
        { .uri = "/forget", .method = HTTP_POST, .handler = h_forget },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(s.httpd, &uris[i]);
    }
    return ESP_OK;
}

/* ------------------------------------------------------------- 配网流程 */
static void make_portal_ssid(void)
{
    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(s.portal_ssid, sizeof(s.portal_ssid), "LUMEN-%02X%02X", mac[4], mac[5]);
}

static void portal_task(void *arg)
{
    (void)arg;

    if (ensure_wifi() != ESP_OK) {
        ESP_LOGE(TAG, "wifi 初始化失败，配网不可用");
        s.portal_active = false;
        vTaskDelete(NULL);
        return;
    }

    scan_run();                         /* 先扫描，页面一打开就有列表 */

    if (!s.ap_netif) {
        s.ap_netif = esp_netif_create_default_wifi_ap();
        if (!s.ap_netif) {
            ESP_LOGE(TAG, "AP netif 创建失败");
            s.portal_active = false;
            vTaskDelete(NULL);
            return;
        }
    }

    /* AP 与 STA 同信道才不会互相抢射频（不同信道要靠 home-channel 轮转，
     * DHCP 应答很容易丢，表现为"连上又掉、一直拿不到 IP"） */
    uint8_t chan = 1;
    if (s.have_cred) {
        for (int i = 0; i < s.nap; i++) {
            if (!strcmp(s.ap[i].ssid, s.ssid)) {
                if (s.ap[i].chan) chan = s.ap[i].chan;
                break;
            }
        }
    }

    wifi_config_t apc = { 0 };
    size_t l = strlen(s.portal_ssid);
    memcpy(apc.ap.ssid, s.portal_ssid, l);
    apc.ap.ssid_len = (uint8_t)l;
    apc.ap.channel = chan;
    apc.ap.max_connection = 4;
    apc.ap.authmode = WIFI_AUTH_OPEN;

    /* APSTA：配网时保持 STA（若已有凭据），连上后无需切模式 */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &apc));
    ESP_LOGI(TAG, "配网热点开在信道 %d", chan);

    if (s.have_cred) {
        s.st = NET_TRYING;
        s.t_state = now_ms();
        esp_wifi_disconnect();
        apply_sta_config();
        s.connect_err = esp_wifi_connect();
    }

    if (start_httpd() == ESP_OK) {
        s.portal_ready = true;
        ESP_LOGI(TAG, "配网热点 %s 已开启，http://192.168.4.1", s.portal_ssid);
    } else {
        s.portal_active = false;
    }
    vTaskDelete(NULL);
}

esp_err_t netmgr_portal_open(void)
{
    if (ensure_wifi() != ESP_OK) return ESP_FAIL;
    if (s.portal_active) return ESP_OK;

    if (!s.portal_ssid[0]) make_portal_ssid();
    s.portal_active = true;
    s.portal_ready = false;
    s.scan_state = 0;
    s.nap = 0;
    s.t_portal_stop = 0;

    if (xTaskCreate(portal_task, "net_portal", 6144, NULL, 4, NULL) != pdPASS) {
        s.portal_active = false;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void netmgr_portal_close(void)
{
    if (!s.portal_active) return;

    if (s.httpd) {
        httpd_stop(s.httpd);
        s.httpd = NULL;
    }
    s.portal_active = false;
    s.portal_ready = false;
    s.t_portal_stop = 0;

    /* 已经连上就别再重启 wifi（会白白断一次）；否则回到纯 STA 省电 */
    if (!s.online) {
        esp_wifi_set_mode(WIFI_MODE_STA);
        if (s.have_cred) {
            s.st = NET_TRYING;
            s.t_state = now_ms();
            esp_wifi_connect();
        }
    }
    ESP_LOGI(TAG, "配网已关闭");
}

bool netmgr_portal_active(void) { return s.portal_active; }
bool netmgr_portal_ready(void) { return s.portal_ready; }
const char *netmgr_portal_ssid(void) { return s.portal_ssid; }
const char *netmgr_portal_url(void) { return "192.168.4.1"; }
