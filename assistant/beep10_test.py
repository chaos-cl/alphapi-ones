# 扬声器验收 —— 满音量连续播放 10 声 beep (tech 音效)
import sys
import time

import forTeach231128 as t

sys.stdout.write("beep10 boot\n")
t.setVolume(255)                       # 音量刻度 0-255, 拉满
t.clear()
t.printPos("扬声器测试", "上", "中", "yellow")
t.printPos("10 声 beep", "中间", "中", "white")

for i in range(10):
    t.printPos("%d / 10" % (i + 1), "下", "中", "white")
    t.playSound("tech")                # tech.dat ≈ 1.3s

t.clear()
t.printPos("播放完成", "中间", "中", "green")
sys.stdout.write("beep10 done\n")
