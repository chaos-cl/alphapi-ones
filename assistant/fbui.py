# fbui.py — AlphaPi One S UI 引擎 (v2: wrapper 原生绘制后端)
# 全部图形经 t.tft.fillrect((x,y),(w,h),color565) + t.textzh_hard 绘制,
# 这两条管线经用户肉眼标定确认颜色正确 (image() blit 路径颜色异常, 弃用)。
# 字模: 中文走 HZK16 文件 (textzh_hard 内部同源), ASCII 半宽 8px (charzh_hard 同款)。

W = 160
H = 128


def rgb(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


class FB:
    """与帧缓冲版同 API, 但直接绘制到屏幕 (无缓冲)"""

    def __init__(self, tft, gb=None, ascii_table=None, hzk_path="HZK16"):
        self.tft = tft
        self._gb = gb                  # getGB2312(ch) -> HZK16 偏移 (板端)
        self._ascii = ascii_table      # bytes/list, 每字符 16B, 8x16
        self._hzk_path = hzk_path
        self._hzk = None

    # ---------- 基础图元 ----------

    def rect(self, x, y, w, h, c):
        if w <= 0 or h <= 0:
            return
        self.tft.fillrect((x, y), (w, h), c)

    def hline(self, x, y, w, c):
        self.rect(x, y, w, 1, c)

    def card(self, x, y, w, h, fill, border=None):
        """1px 内缩圆角卡片"""
        self.rect(x + 1, y, w - 2, h, fill)
        self.rect(x, y + 1, w, h - 2, fill)
        if border:
            self.rect(x + 2, y, w - 4, 1, border)
            self.rect(x + 2, y + h - 1, w - 4, 1, border)
            self.rect(x, y + 2, 1, h - 4, border)
            self.rect(x + w - 1, y + 2, 1, h - 4, border)

    def grad_v(self, x, y, w, h, c1, c2, bands=16):
        """垂直渐变 (分带近似, bands 条)"""
        r1, g1, b1 = (c1 >> 11) << 3, ((c1 >> 5) & 0x3F) << 2, (c1 & 0x1F) << 3
        r2, g2, b2 = (c2 >> 11) << 3, ((c2 >> 5) & 0x3F) << 2, (c2 & 0x1F) << 3
        bh = h // bands or 1
        for i in range(bands):
            t = i / (bands - 1) if bands > 1 else 0
            self.rect(x, y + i * bh, w,
                      bh if i < bands - 1 else h - i * bh,
                      rgb(int(r1 + (r2 - r1) * t), int(g1 + (g2 - g1) * t),
                          int(b1 + (b2 - b1) * t)))

    # ---------- 文字 ----------

    def text_w(self, s, scale=1):
        w = 0
        for ch in s:
            g = self._glyph_rows(ch)
            w += (g[0] if g else 8) * scale
        return w

    def _glyph_rows(self, ch):
        """字模: 返回 (宽px, 行16bit整数列表, MSB=左) 或 None"""
        o = ord(ch)
        if o < 128:
            if self._ascii is None or o < 32 or o > 126:
                return None
            base = (o - 32) * 16
            return 8, [self._ascii[base + i] for i in range(16)]
        off = self._gb(ch) if self._gb else -1
        if off is None or off < 0:
            return None
        if self._hzk is None:
            self._hzk = open(self._hzk_path, "rb")
        self._hzk.seek(off)
        d = self._hzk.read(32)
        if len(d) < 32:
            return None
        return 16, [(d[r * 2] << 8) | d[r * 2 + 1] for r in range(16)]

    def text(self, x, y, s, c, scale=1):
        """透明背景文字: 只绘制笔画像素 (行内游程合并), 渐变/卡片背景透出"""
        cx = x
        for ch in s:
            g = self._glyph_rows(ch)
            if g is None:
                cx += 8 * scale
                continue
            wpx, rows = g
            for ry in range(16):
                row = rows[ry]
                yy = y + ry * scale
                rx = 0
                while rx < wpx:
                    if (row >> (wpx - 1 - rx)) & 1:
                        run = 1
                        while (rx + run < wpx and
                               (row >> (wpx - 1 - rx - run)) & 1):
                            run += 1
                        if scale == 1:
                            self.tft.fillrect((cx + rx, yy), (run, 1), c)
                        else:
                            self.rect(cx + rx * scale, yy,
                                      run * scale, scale, c)
                        rx += run
                    else:
                        rx += 1
            cx += wpx * scale
        return cx - x

    def text_right(self, xr, y, s, c, scale=1):
        self.text(xr - self.text_w(s, scale), y, s, c, scale)

    # ---------- 像素图标 (行程填充, 16x16 字符画) ----------

    ICONS = {
        "sun": (
            "......##........",
            "......##........",
            ".#....##....#...",
            "..#...##...#....",
            "...#.####.#.....",
            "....######......",
            "##.########.##..",
            "##.########.##..",
            "....######......",
            "...#.####.#.....",
            "..#...##...#....",
            ".#....##....#...",
            "......##........",
            "......##........",
            "................",
            "................",
        ),
        "cloud": (
            "................",
            "................",
            "................",
            ".....#####......",
            "...########.....",
            "..##########....",
            ".##############.",
            ".###############",
            "################",
            ".##############.",
            "...##########...",
            "................",
            "................",
            "................",
            "................",
            "................",
        ),
        "rain": (
            "................",
            "................",
            ".....#####......",
            "...########.....",
            "..##########....",
            ".##############.",
            ".###############",
            "################",
            ".##############.",
            "...##########...",
            "....#....#......",
            "...#....#.......",
            "..#....#........",
            ".#....#.........",
            "................",
            "................",
        ),
        "snow": (
            "................",
            "................",
            ".....#####......",
            "...########.....",
            "..##########....",
            ".##############.",
            ".###############",
            "################",
            ".##############.",
            "...##########...",
            "....#..#..#.....",
            "..#..#..#.......",
            "....#..#..#.....",
            "...#..#..#......",
            "................",
            "................",
        ),
        "storm": (
            "................",
            "................",
            ".....#####......",
            "...########.....",
            "..##########....",
            ".##############.",
            ".###############",
            "################",
            ".##############.",
            "....#######.....",
            "......####......",
            ".....###........",
            "....####........",
            "...#..#.........",
            "..#.............",
            "................",
        ),
        "fog": (
            "................",
            "................",
            "................",
            "................",
            "...##########...",
            ".##############.",
            "....#########...",
            "................",
            "..###########...",
            "###############.",
            "...##########...",
            "................",
            "..##########....",
            "................",
            "................",
            "................",
        ),
    }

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
