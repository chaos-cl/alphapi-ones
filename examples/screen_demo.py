# TFT 屏幕显示示例 —— 官方 forTeach231128 教学 API
# 运行: make run FILE=examples/screen_demo.py
#
# forTeach231128 是板上固件自带的中文教学模块 (冻结 .mpy), import 时会
# 自动完成屏幕/协处理器初始化。API 速查见 docs/API.md。
import time

import forTeach231128 as t

t.clear()
t.printPos("Hello AlphaPi!", "中间", "大", "yellow")
t.printPos("One S 自检通过", "下", "小", "green")

# 颜色和字号可用的取值见 t.font_colors_dict / t.text_size
import sys

sys.stdout.write("font colors: " + str(list(t.font_colors_dict.keys())) + "\r\n")
sys.stdout.write("text sizes:  " + str(list(t.text_size)) + "\r\n")
time.sleep(3)
t.clear()
