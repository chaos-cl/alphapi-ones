# AlphaPi One S 语音助手 —— 板端程序 (上传为 main.py 运行)
#
# 流程: 待机显示提示 → 按任意键 → 倒数 → record(3) 录音 (最长 8.36s) →
#       写 'req' 标志文件 → 等 Mac 守护进程写回 'ans' 答案文件 →
#       屏幕分页显示 → 任意键翻页 → 20 秒后回待机
#
# 显示规范 (实测): 屏宽 160px; '大'=48px 只放单字, '中'=32px 一行最多 5 字,
# '小'=16px 一行最多 10 字。合法位置: 上/下/中间/左上/右上/左下/右下/左/右
# 合法颜色: purple blue navy pink yellow white gray red maroon green forest
# 注意: print 已被固件劫持到屏幕, 串口输出用 sys.stdout.write
import sys
import time
import os

import hal
import forTeach231128 as t

sys.stdout.write("assistant boot\n")

KEYS = list(hal.key_map.values())


def say(s):
    sys.stdout.write(s + "\n")


def wait_release():
    while any(k.value() == 1 for k in KEYS):
        time.sleep_ms(50)


def any_key():
    return any(k.value() == 1 for k in KEYS)


def show_pages(text, color="green"):
    """答案按每行 10 字、每页 5 行分页, 任意键翻页, 20s 无操作回待机"""
    text = text.replace("\r", "").replace("*", "").replace("#", "").strip()
    lines = []
    for para in text.split("\n"):
        para = para.strip()
        while len(para) > 10:
            lines.append(para[:10])
            para = para[10:]
        if para:
            lines.append(para)
    if not lines:
        lines = ["(空)"]
    pages = [lines[i:i + 5] for i in range(0, len(lines), 5)]
    pg = 0
    while True:
        t.clear()
        t.printPos("%d/%d" % (pg + 1, len(pages)), "右上", "小", "gray")
        for i, ln in enumerate(pages[pg]):
            t.printPos(ln, ["上", "左上", "左", "左下", "下"][i], "小", color)
        t0 = time.ticks_ms()
        flipped = False
        while time.ticks_diff(time.ticks_ms(), t0) < 20000:
            if any_key():
                wait_release()
                flipped = True
                break
            time.sleep_ms(50)
        if flipped and pg < len(pages) - 1:
            pg += 1
        else:
            break
    t.clear()


def idle_screen():
    t.clear()
    t.printPos("按任意键", "中间", "中", "yellow")
    t.printPos("开始对话", "下", "中", "yellow")


def countdown():
    for n in ("3", "2", "1"):
        t.clear()
        t.printPos(n, "中间", "大", "white")
        time.sleep(1)


def main():
    idle_screen()
    say("idle, waiting key")
    while True:
        if any_key():
            wait_release()
            countdown()
            t.clear()
            t.printPos("请说话", "中间", "中", "green")
            try:
                t.record(3)
            except Exception as e:
                say("record err: %s" % e)
            while "req" in os.listdir():
                os.remove("req")
            open("req", "w").write("1")
            t.clear()
            t.printPos("识别中", "中间", "中", "blue")
            say("req written, waiting answer")
            waited = 0
            while "ans" not in os.listdir():
                time.sleep(0.5)
                waited += 0.5
                if waited > 120:
                    break
            if "ans" in os.listdir():
                f = open("ans", "r")
                ans = f.read()
                f.close()
                os.remove("ans")
                say("answer %d chars" % len(ans))
                show_pages(ans, "green")
            else:
                t.clear()
                t.printPos("超时", "中间", "中", "red")
                time.sleep(2)
            idle_screen()
        time.sleep_ms(50)


main()
