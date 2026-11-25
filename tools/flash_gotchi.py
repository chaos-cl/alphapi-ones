#!/usr/bin/env python3
"""GotchiS2 烧录 (单会话版) —— 完全复刻已两次成功的流程.

前提: 板子正常运行天气站 (REPL 可用)。
流程 (全程同一个串口会话, 这是关键 —— 历史上分开操作会在桥上翻车):
  1. raw REPL 写 RTC_CNTL_OPTION1 bit0 + machine.reset()
  2. 端口保持打开, 监视 ROM 输出直到 "waiting for download"
  3. 关闭后 esptool detect(no-reset, 块大小 0x800) → 烧录 → 清位 → 看门狗复位
"""

import sys
import time

ROOT = '/Users/chaos/ZCodeProject/alphapi'
PORT = '/dev/cu.usbmodemAlphaPi_ONES2'
BUILD = ROOT + '/idf-gotchi/build'

import serial  # noqa: E402


def drain(s, t=0.3):
    time.sleep(t)
    try:
        return s.read(65536)
    except Exception:
        return b''


def raw_exec(s, code, timeout=20):
    s.write(code + b'\x04')
    buf = b''
    deadline = time.time() + timeout
    while time.time() < deadline:
        n = s.in_waiting
        c = s.read(n if n else 1)
        if c:
            buf += c
            if buf.endswith(b'\x04\x04>') or buf.endswith(b'\x04>'):
                break
    return buf


def main():
    import base64
    import struct
    sys.path.insert(0, ROOT + '/.venv/lib/python3.12/site-packages')
    from esptool.cmds import detect_chip, write_flash

    s = serial.Serial(PORT, 115200, timeout=2)
    drain(s, 0.3)
    s.write(b'\x02'); drain(s, 0.3)          # 确保普通 REPL
    s.write(b'\x03\x03\r\n'); drain(s, 0.6)  # 打断 main.py
    s.write(b'\x01'); r = drain(s, 0.6)
    if b'raw REPL' not in r:
        sys.exit('无法进入 raw REPL —— 板子固件状态异常, 请拔插一次 USB 再跑')

    # 写强制下载位并回读验证
    r = raw_exec(s, b'import machine, sys\n'
                    b'machine.mem32[0x3F408128] = 1\n'
                    b'sys.stdout.write("RB=" + str(machine.mem32[0x3F408128]) + "\\n")\n')
    if b'RB=1' not in r:
        sys.exit('强制位写入失败: ' + repr(r[:100]))
    print('[1] 强制位已写入, 复位进下载模式 (保持端口打开)...')

    s.write(b'machine.reset()\n')
    # 复位后 ROM 日志从同一 CDC 流出, 盯到 waiting for download
    buf = b''
    deadline = time.time() + 10
    while time.time() < deadline:
        n = s.in_waiting
        if n:
            buf += s.read(n)
            if b'waiting for download' in buf:
                break
        else:
            time.sleep(0.05)
    if b'waiting for download' in buf:
        print('    ROM: waiting for download ✓')
    else:
        print('    未见确认 (端口将重枚举, 继续尝试连接)')

    print('[2] esptool 连接')
    esp = None
    for attempt in range(6):
        try:
            drain(s, 0.2)
            from esptool.cmds import detect_chip
            esp = detect_chip(port=PORT, baud=115200, connect_mode='no-reset')
            break
        except SystemExit:
            raise
        except Exception:
            try:
                s.close()
            except Exception:
                pass
            time.sleep(1)
            try:
                s = serial.Serial(PORT, 115200, timeout=2)
                s.dtr = True; s.rts = True
            except Exception:
                pass
    if esp is None:
        sys.exit('连接失败 —— 请拔插一次 USB, 确认屏幕出现天气站后, '
                 '按住 A 键重新上电, 再跑本脚本')

    esp.ESP_RAM_BLOCK = 0x800
    esp.USB_RAM_BLOCK = 0x800
    imgs = [(0x1000, BUILD + '/bootloader/bootloader.bin'),
            (0x8000, BUILD + '/partition_table/partition-table.bin'),
            (0x10000, BUILD + '/gotchi.bin')]
    print('[3] 烧录 GotchiS2...')
    write_flash(esp, imgs, flash_mode='dio', flash_size='8MB', flash_freq='80m',
                no_progress=True)

    print('[4] 清强制位 + 看门狗复位')
    esp.write_reg(0x3F408128, 0)
    esp.watchdog_reset()
    try:
        s.close()
    except Exception:
        pass
    print('完成! GotchiS2 已启动 —— A=选择 B=确认 C=取消 D=暂停')


if __name__ == '__main__':
    main()
