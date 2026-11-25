# AlphaPi One S 独立天气站 —— 板端主程序
#
# 首次运行: 板子起热点 "AlphaPi-Setup" (无密码), 手机连接后浏览器打开
#   http://192.168.4.1  → 输入家里 WiFi 名称+密码 → 板子自动连网并存档
# 已配网: 开机直连 WiFi → IP 定位 (失败回落郑州) → 循环显示 7 天天气
# 按键: 任意键 = 立即刷新天气; K1 长按 3 秒 = 清除配网重新配
#
# 网络: 全部走 HTTP 明文 (open-meteo / ip-api 均支持, 规避 mpy1.19 TLS 内存坑)
# 字体规范: 大=48px 单字, 中=32px 一行5字, 小=16px 一行10字
import sys
import time
import os
import json
import socket
import network

import hal
import st7789
import forTeach231128 as t
import qr
import fbui

_FB = fbui.FB(t.tft, t.getGB2312, t.ASCII_TABLE, "HZK16")   # 透明文字引擎
C_WHITE = 0xFFFF
C_AMBER = fbui.rgb(255, 214, 120)
C_GRAY = fbui.rgb(170, 175, 205)

sys.stdout.write("weather station boot\n")

CFG = "wifi.json"
ZHENGZHOU = (34.7466, 113.6254, "郑州")
KEYS = list(hal.key_map.values())
KEY_VOICE = 1        # A 键 (key_map[1], GPIO13) = 语音播报; 其余键 = 翻页/刷新
VOICE_VOLUME = 255   # 音量刻度 0-255, 出厂默认 4 近乎静音


# ---------------- 基础工具 ----------------

def say(s):
    sys.stdout.write(s + "\n")


def any_key():
    return any(k.value() == 1 for k in KEYS)


def voice_key():
    """A 键 (key_map[KEY_VOICE]) 是否按下"""
    return hal.key_map[KEY_VOICE].value() == 1


def other_key():
    """除 A 外的任意键"""
    for k, v in hal.key_map.items():
        if k != KEY_VOICE and v.value() == 1:
            return True
    return False


def wait_release():
    while any_key():
        time.sleep_ms(50)


def http_get(url, timeout_s=15):
    """极简 HTTP GET (明文), 返回 body bytes"""
    proto, _, rest = url.partition("://")
    host, _, path = rest.partition("/")
    ip = socket.getaddrinfo(host, 80)[0][-1]
    s = socket.socket()
    s.settimeout(timeout_s)
    try:
        s.connect(ip)
        req = ("GET /" + path + " HTTP/1.0\r\nHost: " + host +
               "\r\nUser-Agent: AlphaPiWeather/1.0\r\nAccept: */*\r\n\r\n")
        s.send(req.encode())
        resp = b""
        while True:
            d = s.recv(2048)
            if not d:
                break
            resp += d
    finally:
        s.close()
    head, _, body = resp.partition(b"\r\n\r\n")
    # chunked 或 content-length 都不需要精细处理: HTTP/1.0 + Connection close
    return body


def parse_json(b):
    try:
        return json.loads(b)
    except Exception:
        return None


# ---------------- 配网门户 ----------------

SETUP_HTML = """<!DOCTYPE html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>AlphaPi 配网</title></head>
<body style="font-family:sans-serif;max-width:420px;margin:40px auto">
<h2>AlphaPi One S WiFi 配网</h2>
<form action=/save method=get>
<p>WiFi 名称 (SSID)<br><input name=s style="width:100%;font-size:16px" required></p>
<p>WiFi 密码<br><input name=p type=password style="width:100%;font-size:16px"></p>
<p><button style="font-size:18px;padding:10px 30px">保存并连接</button></p>
</form><p style="color:#888">连接成功后板子屏幕会显示 IP 并进入天气模式</p>
</body></html>"""

SETUP_OK = """<!DOCTYPE html><html><meta charset=utf-8><body>
<h2>已收到, 正在连接...</h2><p>请看板子屏幕确认结果</p></body></html>"""


def show_qr():
    """屏幕中央画配网二维码 (扫码自动连 AlphaPi-Setup 热点)。
    板载 TFT 封装 API: fillrect((x,y),(w,h),color565), 颜色经 tft.color(r,g,b) 转换。
    v2=25 模块, 放大 4 倍 = 100px (底部留 IP 显示行)。"""
    payload = qr.qr_wifi("AlphaPi-Setup")
    size, mod = qr.qr_encode(payload)
    scale = 4
    qr_px = size * scale                     # 100
    x0 = (160 - qr_px) // 2                  # 30
    y0 = 4
    white = t.tft.color(255, 255, 255)
    black = t.tft.color(0, 0, 0)
    t.tft.fillrect((x0 - 2, y0 - 2), (qr_px + 4, qr_px + 4), white)
    for yy in range(size):
        xx = 0
        while xx < size:
            if mod[yy][xx]:
                run = 1
                while xx + run < size and mod[yy][xx + run]:
                    run += 1
                t.tft.fillrect((x0 + xx * scale, y0 + yy * scale),
                               (run * scale, scale), black)
                xx += run
            else:
                xx += 1
    t.textzh_hard((30, 110), "192.168.4.1",
                  t.font_colors_dict["white"], t.sysfont_zh16, 1, False)


def setup_portal():
    """AP 模式 + 二维码 + 简易 web 服务器, 返回 (ssid, password) 或 None (超时)"""
    say("starting setup portal")
    ap = network.WLAN(network.AP_IF)
    ap.active(True)
    ap.config(essid="AlphaPi-Setup", authmode=0)
    say("AP up: AlphaPi-Setup")
    t.clear()
    try:
        show_qr()
    except Exception as e:
        say("qr err: %s" % e)
        t.printPos("连WiFi: AlphaPi-Setup", "上", "小", "yellow")
        t.printPos("浏览器开 192.168.4.1", "下", "小", "white")

    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("", 80))
    s.listen(3)
    s.settimeout(1)
    deadline = time.time() + 300   # 5 分钟无人配网就重启
    result = None
    while result is None:
        if any_key():
            t.printPos("(刷新等待)", "下", "小", "gray")
        try:
            conn, _ = s.accept()
        except OSError:
            if time.time() > deadline:
                break
            continue
        try:
            conn.settimeout(5)
            req = conn.recv(1024).decode("utf-8", "ignore")
            if req.startswith("GET /save"):
                qs = req.split(" ")[1][6:]
                ssid = pwd = ""
                for kv in qs.split("&"):
                    if kv.startswith("s="):
                        ssid = kv[2:].replace("%2F", "/").replace("+", " ")
                        ssid = ssid.replace("%20", " ").replace("%3A", ":")
                        ssid = ssid.replace("%23", "#").replace("%40", "@")
                        ssid = ssid.replace("%25", "%").replace("%26", "&").replace("%2B", "+")
                    elif kv.startswith("p="):
                        pwd = kv[2:].replace("+", " ")
                        for a, b in (("%2F", "/"), ("%20", " "), ("%3A", ":"), ("%23", "#"),
                                     ("%40", "@"), ("%25", "%"), ("%26", "&"), ("%2B", "+"),
                                     ("%3D", "="), ("%3F", "?")):
                            pwd = pwd.replace(a, b)
                result = (ssid, pwd)
                conn.send("HTTP/1.0 200 OK\r\n\r\n" + SETUP_OK)
            else:
                conn.send("HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n" + SETUP_HTML)
        except Exception as e:
            say("portal err: %s" % e)
        finally:
            try:
                conn.close()
            except Exception:
                pass
    try:
        s.close()
        ap.active(False)
    except Exception:
        pass
    return result


def try_connect(ssid, pwd):
    """连 STA, 最多 20 秒; 成功返回 True"""
    sta = network.WLAN(network.STA_IF)
    sta.active(True)
    if sta.isconnected():
        sta.disconnect()
        time.sleep(1)
    say("connecting %s" % ssid)
    sta.connect(ssid, pwd)
    t.clear()
    _FB.text(28, 56, "connecting WiFi...", C_WHITE)
    for _ in range(40):
        time.sleep(0.5)
        if sta.isconnected():
            return True
        if not any_key():
            t.printPos(".", "右下", "小", "white")
    return False


def ensure_wifi():
    """已配网则直连; 未配网/失败则进门户。配网结果存 wifi.json"""
    cfg = None
    if CFG in os.listdir():
        try:
            cfg = json.loads(open(CFG).read())
        except Exception:
            cfg = None
    if cfg:
        if try_connect(cfg["s"], cfg["p"]):
            return True
        say("saved wifi failed, portal")
    while True:
        r = setup_portal()
        if not r:
            machine_reset()
        ssid, pwd = r
        if try_connect(ssid, pwd):
            open(CFG, "w").write(json.dumps({"s": ssid, "p": pwd}))
            t.clear()
            ip = network.WLAN(network.STA_IF).ifconfig()[0]
            t.printPos("配网成功!", "上", "中", "green")
            t.printPos(ip, "下", "小", "white")
            time.sleep(3)
            return True
        t.clear()
        t.printPos("连接失败", "中间", "中", "red")
        t.printPos("重试配网", "下", "小", "gray")
        time.sleep(2)


def machine_reset():
    import machine
    machine.reset()


def force_download_window():
    """开机 5 秒引导窗口: 按住 A 键 1 秒 → 写强制位进下载模式 (屏幕可见提示)"""
    t.clear()
    _FB.text(30, 8, "UPDATE?", C_WHITE)
    _FB.text(16, 34, "hold A key 3s", C_WHITE)
    _FB.text(24, 60, "= upgrade mode", C_GRAY)
    hold_start = None
    t_end = time.ticks_ms() + 5000
    while time.ticks_diff(t_end, time.ticks_ms()) > 0:
        if hal.key_map[1].value() == 1:
            if hold_start is None:
                hold_start = time.ticks_ms()
            if time.ticks_diff(time.ticks_ms(), hold_start) > 800:
                t.clear()
                t.printPos("进入升级模式", "中间", "中", "red")
                force_download_now()
        else:
            hold_start = None
        time.sleep_ms(50)


def force_download_now():
    """写 RTC_CNTL_OPTION1 bit0 并复位 → ROM 下载模式 (实测有效)"""
    import machine
    machine.mem32[0x3F408128] = 1
    machine.reset()


# ---------------- 定位 ----------------

def locate():
    """IP 定位: 成功返回 (lat, lon, 城市名), 失败/非中文回落郑州"""
    try:
        d = parse_json(http_get(
            "http://ip-api.com/json/?fields=status,city,lat,lon&lang=zh-CN", 8))
        if d and d.get("status") == "success":
            city = d.get("city", "")
            # 只要中文城市名 (ASCII 拼音显示效果差, 按需求回落郑州)
            if city and any(ord(ch) > 127 for ch in city):
                return (float(d["lat"]), float(d["lon"]), city)
    except Exception as e:
        say("locate err: %s" % e)
    return ZHENGZHOU


# ---------------- 天气 ----------------

WMO = {
    0: ("晴", "sunny"), 1: ("多云", "cloud"), 2: ("多云", "cloud"),
    3: ("阴", "cloud"), 45: ("雾", "fog"), 48: ("雾", "fog"),
    51: ("小雨", "rain"), 53: ("小雨", "rain"), 55: ("小雨", "rain"),
    61: ("雨", "rain"), 63: ("中雨", "rain"), 65: ("大雨", "rain"),
    66: ("冻雨", "rain"), 67: ("冻雨", "rain"),
    71: ("小雪", "snow"), 73: ("中雪", "snow"), 75: ("大雪", "snow"),
    77: ("雪", "snow"), 80: ("阵雨", "rain"), 81: ("阵雨", "rain"),
    82: ("强阵雨", "rain"), 85: ("阵雪", "snow"), 86: ("阵雪", "snow"),
    95: ("雷雨", "storm"), 96: ("雷雨", "storm"), 99: ("雷雨", "storm"),
}


def wmo_text(code):
    return WMO.get(code, ("天气", "cloud"))[0]


def wmo_icon(code):
    return WMO.get(code, ("天气", "cloud"))[1]


def fetch_weather(lat, lon):
    url = ("http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
           "precipitation_probability_max&timezone=Asia%%2FShanghai&forecast_days=7"
           % (lat, lon))
    d = parse_json(http_get(url, 15))
    if not d or "daily" not in d:
        return None
    dl = d["daily"]
    days = []
    names = ["今天", "明天", "后天"]
    for i in range(len(dl["time"])):
        days.append({
            "name": names[i] if i < 3 else dl["time"][i][5:].replace("-", "/"),
            "code": dl["weather_code"][i],
            "tmax": round(dl["temperature_2m_max"][i]),
            "tmin": round(dl["temperature_2m_min"][i]),
            "pop": dl["precipitation_probability_max"][i],
        })
    return days


# ---------------- 帧缓冲 UI ----------------

# ---------------- 帧缓冲 UI ----------------
# 布局规范 (160x128, 全部点对点):
#   文本: CJK 16x16, ASCII 8x16 (textzh_hard scale=1, 无放大)
#   顶栏: y0..15 (城市 x4, 页码右对齐 x<130), 分隔线 y20
#   日卡: h34, y=24/61/98 (第 3 张 98+34=132-3=129? 修正: y=23/60/97, 末卡底 97+31=128 贴边)

def _accent_color(code):
    if code == 0:
        return fbui.rgb(216, 149, 18)      # 晴 - 琥珀金
    if code <= 3 or code in (45, 48):
        return fbui.rgb(146, 132, 112)     # 云雾 - 暖灰
    if code in (71, 73, 75, 77, 85, 86):
        return fbui.rgb(96, 136, 200)      # 雪 - 青蓝
    if code >= 95:
        return fbui.rgb(192, 74, 28)       # 雷暴 - 赭红
    return fbui.rgb(38, 104, 200)          # 雨 - 琥珀蓝


def render_weather_page(fb, days, city, pg, total_pages):
    C = fbui.rgb
    fb.grad_v(0, 0, 160, 128, C(196, 110, 14), C(240, 156, 38))
    # 顶栏: 城市最多 6 个 CJK (96px), 页码 24px 右对齐 → 无重叠
    if len(city) > 6:
        city = city[:6]
    fb.text(4, 2, city, C(255, 255, 255))
    fb.text_right(156, 2, "%d/%d" % (pg + 1, total_pages), C(255, 255, 255))
    fb.rect(0, 20, 160, 1, C(255, 214, 120))

    y = 23                                   # 卡片顶 (卡体 y-2..y+31, h33)
    for di, d in enumerate(days):
        if di % 2 == 0:
            fb.card(2, y - 2, 156, 33, C(140, 82, 10))
        ac = _accent_color(d["code"])
        fb.rect(2, y - 2, 2, 33, ac)
        # 行1: 图标 16x16 @x8 + 日期 + 天气(2字) + 温度右对齐
        fb.icon(wmo_icon(d["code"]), 8, y + 1, ac, C(120, 70, 8))
        fb.text(28, y + 1, d["name"], C(255, 255, 255))
        fb.text(72, y + 1, wmo_text(d["code"])[:2], C(255, 214, 120))
        fb.text_right(156, y + 1, "%d-%d" % (d["tmin"], d["tmax"]),
                      C(255, 255, 255))
        # 行2: 降水条 + 百分比
        fb.rect(28, y + 20, 92, 6, C(96, 58, 10))
        w = 92 * d["pop"] // 100
        if w:
            fb.rect(28, y + 20, w, 6, C(80, 165, 255) if d["pop"] >= 50
                    else C(160, 175, 205))
        fb.text_right(156, y + 15, "%d%%" % d["pop"], C(255, 255, 255))
        y += 36


def render_trend(fb, days, top=100):
    """7 天降水趋势 (末页空白区): 标签 + 7 柱"""
    C = fbui.rgb
    fb.text(4, top + 2, "降水", C(255, 255, 255))
    x0, bw, gap = 44, 10, 6
    for i, d in enumerate(days):
        x = x0 + i * (bw + gap)
        h = 18 * d["pop"] // 100
        if h:
            fb.rect(x, 122 - h, bw, h,
                    C(80, 165, 255) if d["pop"] >= 50 else C(160, 175, 205))
    fb.rect(x0, 123, 7 * bw + 6 * gap, 1, C(255, 214, 120))

def show_weather(days, city, lat, lon):
    fb = _FB
    pages = [days[0:3], days[3:5], days[5:7]]
    pg = 0
    total = len(pages)
    while True:
        render_weather_page(fb, pages[pg], city, pg, total)
        if pg == total - 1:
            render_trend(fb, days)
        t0 = time.ticks_ms()
        acted = False
        while time.ticks_diff(time.ticks_ms(), t0) < 60000:
            if voice_key():
                while voice_key():
                    time.sleep_ms(50)
                speak_weather(city, days)
                render_weather_page(fb, pages[pg], city, pg, total)
                if pg == total - 1:
                    render_trend(fb, days)
                t0 = time.ticks_ms()
            elif other_key():
                wait_release()
                acted = True
                break
            time.sleep_ms(50)
        if not acted or pg >= total - 1:
            return
        pg += 1


def speak_weather(city, days):
    """A 键触发: 确认音 right + TTS 语音 (tech.dat 由 Mac 端 gen_weather_voice 生成)"""
    try:
        t.clear()
        _FB.text(44, 56, "speak...", C_WHITE)
        t.playSound("right")
        t.playSound("tech")
    except Exception as e:
        say("speak err: %s" % e)
    t.clear()


# ---------------- 主流程 ----------------

def main():
    force_download_window()       # 开机 5 秒引导窗: 按住 A 键 1 秒进下载模式
    t.clear()
    t.printPos("天气站启动", "中间", "中", "white")
    t.setVolume(VOICE_VOLUME)     # 出厂默认 4/255 近乎静音, 开机强制拉满
    if not ensure_wifi():
        machine_reset()
    sta = network.WLAN(network.STA_IF)
    say("ip: " + sta.ifconfig()[0])

    while True:
        lat, lon, city = locate()
        say("city: %s (%.2f,%.2f)" % (city, lat, lon))
        t.clear()
        t.printPos("获取天气", "中间", "中", "white")
        days = fetch_weather(lat, lon)
        if not days:
            t.clear()
            t.printPos("获取失败", "中间", "中", "red")
            t.printPos("60秒后重试", "下", "小", "gray")
            time.sleep(60)
            continue
        show_weather(days, city, lat, lon)


main()
