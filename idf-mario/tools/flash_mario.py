#!/usr/bin/env python3
"""AlphaPi One S 一键烧录: MicroPython REPL → ROM 下载模式 → 烧录 → 启动新固件.

关键点 (这台板子上踩过的坑):
- S2 强制下载 = RTC_CNTL_OPTION1 (0x3F408128) bit0 置 1, machine.reset() 生效;
- 持久化的 USB CDC 让 macOS 仍以 HETAO VID/PID 看到设备, esptool 的
  uses_usb_otg() 判定为假, 会用默认大块传 stub 把 ROM OTG CDC 撑死 ——
  所以必须手动把 ESP_RAM_BLOCK / USB_RAM_BLOCK 降到 0x800;
- 烧完清掉 OPTION1 再用 stub 的 RTC 看门狗复位, 直接进新固件。

用法: .venv/bin/python idf-mario/tools/flash_mario.py
前置: 板子正在运行出厂 MicroPython 且 REPL 可用 (若 CDC 卡死, 拔插一次 USB)。
"""

import glob
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent   # alphapi/
BUILD = ROOT / "idf-mario" / "build"
MPREMOTE = str(ROOT / ".venv" / "bin" / "mpremote")
PORT_MP = "/dev/cu.usbmodemAlphaPi_ONES2"
OPTION1 = 0x3F408128

IMAGES = [
    (0x1000, BUILD / "bootloader" / "bootloader.bin"),
    (0x8000, BUILD / "partition_table" / "partition-table.bin"),
    (0x10000, BUILD / "mario.bin"),
]


def sh(cmd, timeout=30, check=True):
    print(f"+ {cmd}", flush=True)
    try:
        r = subprocess.run(cmd, shell=True, timeout=timeout)
        if check and r.returncode != 0:
            sys.exit(f"command failed: {cmd}")
    except subprocess.TimeoutExpired:
        if check:
            raise


def ports():
    return [p for p in glob.glob("/dev/cu.*")
            if not any(k in p for k in ("Bluetooth", "debug-console", "wlan"))]


def enter_download_mode():
    """经 MicroPython raw REPL 写强制下载位并复位, 盯到 ROM 说 waiting for download."""
    if "--skip-repl" in sys.argv:
        print("[1] 跳过 REPL (板子应已按住 K1 重新上电, 固件钩子已强制下载模式)")
        return
    for attempt in range(2):
        try:
            s = __import__("serial").Serial(PORT_MP, 115200, timeout=2)
        except Exception as e:
            sys.exit(f"打不开 {PORT_MP}: {e}\n若 CDC 卡死, 拔插一次 USB 再运行")
        time.sleep(0.3); s.read(4096)
        s.write(b"\x03\x03\r\n"); time.sleep(0.6); s.read(4096)
        s.write(b"\x01"); time.sleep(0.5); s.read(4096)     # raw REPL
        s.write(b"import sys\n"); time.sleep(0.6); s.read(4096)
        code = (b"import machine\n"
                b"machine.mem32[0x3F408128] = 0x1\n"
                b'sys.stdout.write("RB=" + str(machine.mem32[0x3F408128]) + "\\n")\n'
                b'sys.stdout.write("RESETTING_NOW\\n")\n'
                b"machine.reset()\n")
        s.write(code + b"\x04")
        buf = b""; t0 = time.time()
        while time.time() - t0 < 8:
            n = s.in_waiting
            if n:
                buf += s.read(n)
                if b"waiting for download" in buf:
                    break
            else:
                time.sleep(0.05)
        print("    device:", buf[-80:])
        if b"waiting for download" in buf:
            time.sleep(0.5)                 # 让 ROM CDC 完全就绪
            s.close()
            return
        s.close()
        print("    未进入下载模式, 重试...")
    sys.exit("进入下载模式失败; 请拔插 USB 后重跑")


def flash():
    sys.path.insert(0, str(ROOT / ".venv" / "lib" / "python3.12" / "site-packages"))
    from esptool.cmds import detect_chip, write_flash

    print("[2] 连接 ROM (no-reset) 并修正 OTG 块大小")
    esp = detect_chip(port=PORT_MP, baud=115200, connect_mode="no-reset")
    esp.ESP_RAM_BLOCK = 0x800
    esp.USB_RAM_BLOCK = 0x800

    print("[3] 烧录")
    write_flash(esp, [(a, str(p)) for a, p in IMAGES],
                flash_mode="dio", flash_size="8MB", flash_freq="80m")

    print("[4] 清除强制下载位 + 看门狗复位")
    esp.write_reg(OPTION1, 0)
    esp.watchdog_reset()
    print("完成! 屏幕应显示马里奥; 串口日志若看不到, 拔插一次 USB (S2 CDC 复位特性)")


if __name__ == "__main__":
    for _, p in IMAGES:
        if not p.exists():
            sys.exit(f"缺少镜像: {p}, 先 idf.py build")
    print("[1] 进入 ROM 下载模式")
    enter_download_mode()
    flash()
