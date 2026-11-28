/*
 * weather —— 天气数据服务（Open-Meteo + IP 定位）
 *
 *   - 后台任务：等网络就绪 -> IP 定位（ip-api，失败退 ipwho.is，再失败用北京）
 *     -> 拉 Open-Meteo（当前 / 24 小时 / 7 天）-> 解析 -> 更新快照
 *   - 十分钟自动刷新；weather_refresh() 可随时打断等待立即拉取
 *   - 快照加锁拷贝，UI 线程随取随用，绝不阻塞
 *   - 本模块依赖 netmgr 判断在线状态，不直接管 WiFi
 */
#ifndef WEATHER_H
#define WEATHER_H

#include <stdbool.h>
#include <stdint.h>

/* 图标种类：把 WMO 天气码归成 9 类，UI 只需画这 9 个 */
typedef enum {
    WX_SUN = 0,     /* 晴            */
    WX_PARTLY,      /* 晴间多云      */
    WX_CLOUD,       /* 阴            */
    WX_FOG,         /* 雾            */
    WX_DRIZZLE,     /* 毛毛雨        */
    WX_RAIN,        /* 雨            */
    WX_SNOW,        /* 雪            */
    WX_SHOWER,      /* 阵雨          */
    WX_THUNDER,     /* 雷阵雨        */
    WX_KIND_N
} wx_kind_t;

#define WX_HOURS 24
#define WX_DAYS  7

typedef struct {
    bool valid;
    int  code;          /* WMO 天气码                       */
    int  temp;          /* 当前温度 °C                      */
    int  feels;         /* 体感 °C                          */
    int  humidity;      /* 相对湿度 %                       */
    int  wind;          /* 风速 km/h                        */
    int  pressure;      /* 海平面气压 hPa                   */
    char city[20];      /* 定位城市（UTF-8）                */

    int  hour0;         /* 逐时数组第 0 项对应的整点        */
    int  h_temp[WX_HOURS];
    int  h_code[WX_HOURS];
    int  h_pop[WX_HOURS];   /* 降水概率 %                   */

    int  d_code[WX_DAYS];
    int  d_max[WX_DAYS];
    int  d_min[WX_DAYS];

    int  updated;       /* 拉取时刻（系统运行秒数） */
} weather_t;

void weather_init(void);

/* 请求立即刷新（异步，重复调用无副作用） */
void weather_refresh(void);

bool weather_busy(void);             /* 正在定位/拉取            */
int  weather_age(void);              /* 数据年龄（秒），无数据 -1 */
const char *weather_status(void);    /* 中文状态，可直接上屏      */
bool weather_snapshot(weather_t *out);   /* 有数据则拷贝并返回 true */

wx_kind_t   weather_kind(int code);
const char *weather_text(int code);  /* "多云" 这类短文本         */

#endif
