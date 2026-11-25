# 色彩标定板 —— 临时 main.py, 用于确定 tft.image() 缓冲格式, 标定完换回天气站
import sys
import time
import forTeach231128 as t


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def put_le(buf, i, c):
    buf[2 * i] = c & 0xFF
    buf[2 * i + 1] = (c >> 8) & 0xFF


def put_be(buf, i, c):
    buf[2 * i] = (c >> 8) & 0xFF
    buf[2 * i + 1] = c & 0xFF


W, H = 160, 128
buf = bytearray(W * H * 2)

# 布局 (160x128):
#   顶部黑条: 系统字标签
#   上排 3 块 (BE 高字节在前): 红 绿 蓝
#   中排 3 块 (LE 低字节在前): 红 绿 蓝
#   底条 (BE): 黑 白 黄  (各 1/3 宽)

pw, ph = 50, 36
for row, put in ((0, put_be), (1, put_le)):
    for col, (r, g, b) in enumerate(((255, 0, 0), (0, 255, 0), (0, 0, 255))):
        x0 = 4 + col * 52
        y0 = 28 + row * 40
        for yy in range(ph):
            for xx in range(pw):
                put(buf, (y0 + yy) * W + x0 + xx, rgb565(r, g, b))

y0 = 108
for col, (r, g, b) in enumerate(((0, 0, 0), (255, 255, 255), (255, 255, 0))):
    x0 = 4 + col * 52
    for yy in range(16):
        for xx in range(48):
            put_be(buf, (y0 + yy) * W + x0 + xx, rgb565(r, g, b))

t.tft.image(0, 0, 159, 127, buf)
t.printPos("BE:1红 2绿 3蓝", "上", "小", "white")
t.printPos("192.168.4.1", "下", "小", "white")
sys.stdout.write("palette shown\n")
