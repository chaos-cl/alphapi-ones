# 蜂鸣测试 —— 开机连续 beep 10 秒, 验证扬声器 (测完恢复 weather_app.py)
import sys
import time

import forTeach231128 as t

sys.stdout.write("beep test boot\n")
t.setVolume(255)
t.clear()
t.printPos("BEEP 测试", "上", "中", "yellow")
t.printPos("10秒", "中间", "中", "white")

end = time.ticks_ms() + 10000
n = 0
while time.ticks_diff(end, time.ticks_ms()) > 0:      # 剩余 > 0 才继续
    t.printPos("%d 秒" % (time.ticks_diff(end, time.ticks_ms()) // 1000 + 1),
               "下", "中", "white")
    t.playSound("tech")          # tech.dat ≈ 1.3s
    n += 1

t.clear()
t.printPos("BEEP 完成", "中间", "中", "green")
t.printPos("共 %d 声" % n, "下", "小", "gray")
sys.stdout.write("beep done, %d plays\n" % n)
