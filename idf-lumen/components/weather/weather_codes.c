/* WMO 天气码映射：纯查表，ESP 与主机预览器共用（不含平台依赖） */
#include "weather.h"

wx_kind_t weather_kind(int code)
{
    if (code == 0) return WX_SUN;
    if (code <= 2) return WX_PARTLY;
    if (code == 3) return WX_CLOUD;
    if (code == 45 || code == 48) return WX_FOG;
    if (code >= 51 && code <= 57) return WX_DRIZZLE;
    if (code >= 61 && code <= 67) return WX_RAIN;
    if (code >= 71 && code <= 77) return WX_SNOW;
    if (code >= 80 && code <= 82) return WX_SHOWER;
    if (code == 85 || code == 86) return WX_SNOW;
    if (code >= 95) return WX_THUNDER;
    return WX_CLOUD;
}

const char *weather_text(int code)
{
    switch (code) {
    case 0:  return "晴";
    case 1:  return "少云";
    case 2:  return "多云";
    case 3:  return "阴";
    case 45: return "雾";
    case 48: return "雾凇";
    case 51: return "毛毛雨";
    case 53: return "毛毛雨";
    case 55: return "细雨";
    case 56:
    case 57: return "冻雨";
    case 61: return "小雨";
    case 63: return "中雨";
    case 65: return "大雨";
    case 66:
    case 67: return "冻雨";
    case 71: return "小雪";
    case 73: return "中雪";
    case 75: return "大雪";
    case 77: return "雪粒";
    case 80: return "阵雨";
    case 81: return "阵雨";
    case 82: return "强阵雨";
    case 85: return "阵雪";
    case 86: return "阵雪";
    case 95: return "雷阵雨";
    case 96:
    case 99: return "雷暴冰雹";
    default: return "未知";
    }
}
