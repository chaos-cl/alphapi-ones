# fillrect 颜色标定 —— 确认 wrapper 原生矩形绘制的颜色是否正确
import sys
import forTeach231128 as t

tf = t.tft
t.clear()

# 标题
t.textzh_hard((0, 0), "A行=rgb值 B行=TFTColor", t.font_colors_dict["white"],
              t.sysfont_zh16, 1, False)

def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)

# A 行: 直接 565 值
for i, (r, g, b) in enumerate(((255, 0, 0), (0, 255, 0), (0, 0, 255))):
    tf.fillrect((4 + i * 52, 22), (48, 24), rgb565(r, g, b))

# B 行: TFTColor 转换值
for i, (r, g, b) in enumerate(((255, 0, 0), (0, 255, 0), (0, 0, 255))):
    tf.fillrect((4 + i * 52, 52), (48, 24), t.TFTColor(r, g, b))

t.textzh_hard((0, 80), "A:1红2绿3蓝", t.font_colors_dict["white"],
              t.sysfont_zh16, 1, False)
t.textzh_hard((0, 98), "B:4红5绿6蓝", t.font_colors_dict["white"],
              t.sysfont_zh16, 1, False)
t.textzh_hard((0, 116), "底条: 黑白黄", t.font_colors_dict["gray"],
              t.sysfont_zh16, 1, False)
tf.fillrect((90, 116), (20, 10), 0x0000)
tf.fillrect((114, 116), (20, 10), 0xFFFF)
tf.fillrect((138, 116), (20, 10), rgb565(255, 255, 0))
sys.stdout.write("fillrect palette shown\n")
