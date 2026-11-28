/*
 * netmgr —— WiFi 连接 + 手机网页配网
 *
 * 设计要点
 *   - 凭据存 NVS（命名空间 "netmgr"），开机自动回连，不阻塞调用者
 *   - 没有凭据 / 连接失败时，UI 可以调 netmgr_portal_open() 开一个开放热点
 *     （LUMEN-XXXX）并起 httpd，手机连上后打开 192.168.4.1 选 WiFi、输密码
 *   - 状态机全部靠轮询推进（netmgr_poll，由 UI 帧循环调用），
 *     只有 WiFi/HTTP 事件回调里改标志，避免定时器与锁的复杂度
 *   - 本模块不依赖 LUMEN，任何 ESP32 工程都能直接用
 */
#ifndef NETMGR_H
#define NETMGR_H

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum {
    NET_OFF = 0,    /* 未初始化                    */
    NET_IDLE,       /* 有凭据但尚未发起连接        */
    NET_TRYING,     /* 正在连接 / 等 IP            */
    NET_ONLINE,     /* 已连接并拿到 IP             */
    NET_FAILED,     /* 连接失败（会自动重试几次）  */
} net_state_t;

/* 初始化（幂等）。若有凭据会立刻发起连接，不阻塞。 */
esp_err_t netmgr_init(void);

/* 由 UI 每帧调用：超时、重试、配网完成后的收尾都在这里推进。 */
void netmgr_poll(void);

net_state_t netmgr_state(void);
bool        netmgr_online(void);
bool        netmgr_has_cred(void);
const char *netmgr_ip(void);          /* 未连接时返回 ""        */
const char *netmgr_ssid(void);        /* 已保存的 SSID，可空    */
const char *netmgr_status_text(void); /* 中文短状态，可直接上屏 */

esp_err_t netmgr_connect(void);       /* 用已保存凭据重连 */
void      netmgr_forget(void);        /* 删除凭据并断开   */

/* ---- 配网热点 ---------------------------------------------------------- */
/* 异步：后台任务先扫描 AP 再启动热点 + 网页。portal_ready() 为 true 表示可用。 */
esp_err_t netmgr_portal_open(void);
void      netmgr_portal_close(void);
bool      netmgr_portal_active(void);  /* 热点/网页已开（含准备阶段）*/
bool      netmgr_portal_ready(void);   /* 热点已广播，网页已监听     */
const char *netmgr_portal_ssid(void);  /* "LUMEN-A1B2"               */
const char *netmgr_portal_url(void);   /* "192.168.4.1"              */

#endif
