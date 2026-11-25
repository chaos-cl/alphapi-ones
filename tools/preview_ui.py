#!/usr/bin/env python3
"""天气站 UI 预览工具 —— 在 Mac 上渲染与板子像素级一致的界面 PNG.

原理: 渲染函数与板端共用同一份 weather_app.py 源码; 本地缓冲渲染器使用
真实 HZK16 中文字模 + 板上 dump 的 ASCII 字模表; 绘制管线 (fillrect +
textzh_hard) 已经用户肉眼标定正确, 因此本地渲染 = 板子实际显示。

用法: .venv/bin/python tools/preview_ui.py [城市]   (默认郑州; 输出 /tmp/preview_pN.png)
"""

import json
import re
import sys
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "assistant"))
import fbui  # noqa: E402
from PIL import Image  # noqa: E402

W, H = 160, 128


def rgb(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def gb_offset(ch):
    try:
        b = ch.encode("gb2312")
        return ((b[0] - 0xA1) * 94 + (b[1] - 0xA1)) * 32
    except Exception:
        return -1


ASCII = (ROOT / "assistant" / "ascii_table.bin").read_bytes()


class FBLocal:
    """本地缓冲渲染器: 与板端 fbui.FB 同 API, 像素级同构 (用于预览)"""

    ICONS = fbui.FB.ICONS

    def __init__(self):
        self.buf = bytearray(W * H * 2)
        self._hzk = None

    def px(self, x, y, c):
        if 0 <= x < W and 0 <= y < H:
            o = (y * W + x) * 2
            self.buf[o] = (c >> 8) & 0xFF
            self.buf[o + 1] = c & 0xFF

    def rect(self, x, y, w, h, c):
        if x < 0:
            w += x; x = 0
        if y < 0:
            h += y; y = 0
        w = min(w, W - x); h = min(h, H - y)
        if w <= 0 or h <= 0:
            return
        for yy in range(y, y + h):
            o = (yy * W + x) * 2
            for xx in range(w):
                self.buf[o + 2 * xx] = (c >> 8) & 0xFF
                self.buf[o + 2 * xx + 1] = c & 0xFF

    def hline(self, x, y, w, c):
        self.rect(x, y, w, 1, c)

    def card(self, x, y, w, h, fill, border=None):
        self.rect(x + 1, y, w - 2, h, fill)
        self.rect(x, y + 1, w, h - 2, fill)
        if border:
            self.rect(x + 2, y, w - 4, 1, border)
            self.rect(x + 2, y + h - 1, w - 4, 1, border)
            self.rect(x, y + 2, 1, h - 4, border)
            self.rect(x + w - 1, y + 2, 1, h - 4, border)

    def grad_v(self, x, y, w, h, c1, c2):
        r1, g1, b1 = (c1 >> 11) << 3, ((c1 >> 5) & 0x3F) << 2, (c1 & 0x1F) << 3
        r2, g2, b2 = (c2 >> 11) << 3, ((c2 >> 5) & 0x3F) << 2, (c2 & 0x1F) << 3
        for j in range(h):
            t = j / (h - 1) if h > 1 else 0
            self.rect(x, y + j, w, 1,
                      rgb(int(r1 + (r2 - r1) * t), int(g1 + (g2 - g1) * t),
                          int(b1 + (b2 - b1) * t)))

    def _glyph(self, ch):
        o = ord(ch)
        if o < 128:
            if o < 32 or o > 126:
                return None
            base = (o - 32) * 16
            return 8, [ASCII[base + i] for i in range(16)], 8
        off = gb_offset(ch)
        if off < 0:
            return None
        if self._hzk is None:
            self._hzk = open(ROOT / "board_fs" / "HZK16", "rb")
        self._hzk.seek(off)
        data = self._hzk.read(32)
        if len(data) < 32:
            return None
        return 16, data, 16

    def text(self, x, y, s, c, scale=1):
        cx = x
        for ch in s:
            g = self._glyph(ch)
            if g is None:
                cx += 8 * scale
                continue
            wpx, rows, bpr = g
            for ry in range(16):
                for rx in range(bpr):
                    byte = rows[ry * (bpr // 8) + rx // 8]
                    if (byte >> (7 - (rx & 7))) & 1:
                        self.rect(cx + rx * scale, y + ry * scale,
                                  scale, scale, c)
            cx += wpx * scale
        return cx - x

    def text_w(self, s, scale=1):
        return sum((self._glyph(ch)[0] if self._glyph(ch) else 8) * scale
                   for ch in s)

    def text_right(self, xr, y, s, c, scale=1):
        self.text(xr - self.text_w(s, scale), y, s, c, scale)

    def icon(self, name, x, y, c_main, c_sub=None):
        art = self.ICONS.get(name)
        if not art:
            return
        for ry in range(16):
            row = art[ry]
            xx = 0
            while xx < 16:
                if row[xx] == "#":
                    run = 1
                    while xx + run < 16 and row[xx + run] == "#":
                        run += 1
                    self.rect(x + xx, y + ry, run, 1, c_main)
                    xx += run
                else:
                    xx += 1


def fetch(lat, lon):
    url = ("https://api.open-meteo.com/v1/forecast?latitude=%s&longitude=%s"
           "&daily=weather_code,temperature_2m_max,temperature_2m_min,"
           "precipitation_probability_max&timezone=Asia%%2FShanghai&forecast_days=7"
           % (lat, lon))
    d = json.loads(urllib.request.urlopen(url, timeout=20).read())
    dl = d["daily"]
    names = ["今天", "明天", "后天"]
    return [{
        "name": names[i] if i < 3 else dl["time"][i][5:].replace("-", "/"),
        "code": dl["weather_code"][i],
        "tmax": round(dl["temperature_2m_max"][i]),
        "tmin": round(dl["temperature_2m_min"][i]),
        "pop": dl["precipitation_probability_max"][i],
    } for i in range(len(dl["time"]))]


def main():
    city = sys.argv[1] if len(sys.argv) > 1 else "郑州"
    lat, lon = 34.7466, 113.6254
    if city != "郑州":
        try:
            geo = json.loads(urllib.request.urlopen(
                "http://ip-api.com/json/?fields=lat,lon", timeout=10).read())
            lat, lon = geo["lat"], geo["lon"]
        except Exception:
            pass
    days = fetch(lat, lon)
    print("城市=%s 天数=%d" % (city, len(days)))

    wa = (ROOT / "assistant" / "weather_app.py").read_text()
    blocks = {}
    for m in re.finditer(r"^(def \w+|# -+ .*|WMO = )", wa, re.M):
        blocks[m.start()] = m.group(1)
    keys = sorted(blocks)
    ns = {"fbui": fbui}
    want = {"wmo_text", "wmo_icon", "_accent_color", "render_weather_page", "render_trend"}
    for i, k in enumerate(keys):
        end = keys[i + 1] if i + 1 < len(keys) else len(wa)
        fname = blocks[k].replace("def ", "").split("(")[0].strip()
        if fname in want or blocks[k].startswith("WMO"):
            exec(wa[k:end], ns)

    pages = [days[0:3], days[3:5], days[5:7]]
    for pg in range(len(pages)):
        fb = FBLocal()
        ns["render_weather_page"](fb, pages[pg], city, pg, len(pages))
        if pg == len(pages) - 1:
            ns["render_trend"](fb, days)
        img = Image.new("RGB", (W, H))
        px = img.load()
        for y in range(H):
            for x in range(W):
                o = (y * W + x) * 2
                v = (fb.buf[o] << 8) | fb.buf[o + 1]
                px[x, y] = (((v >> 11) & 0x1F) << 3,
                            ((v >> 5) & 0x3F) << 2, (v & 0x1F) << 3)
        out = "/tmp/preview_p%d.png" % (pg + 1)
        img.resize((W * 4, H * 4), Image.NEAREST).save(out)
        print("saved", out)


if __name__ == "__main__":
    main()
