#!/usr/bin/env python3
"""恢复 AlphaPi One S 出厂固件 (8MB 整片备份, 经 K1 钩子进下载模式).

前置: 板子当前运行 mario demo (带 K1 钩子)。用户操作:
    按住 K1 → 拔 USB 等 3 秒 → 插回 → 继续按住 2 秒松开
然后运行: .venv/bin/python idf-mario/tools/restore_factory.py
"""

import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
BACKUP = ROOT / "firmware" / "alphapi_ones_factory_backup.bin"
PORT = "/dev/cu.usbmodemAlphaPi_ONES2"
OPTION1 = 0x3F408128


def main():
    if not BACKUP.exists():
        sys.exit(f"缺少备份: {BACKUP}")
    sys.path.insert(0, str(ROOT / ".venv" / "lib" / "python3.12" / "site-packages"))
    from esptool.cmds import detect_chip, write_flash

    print("[1] 连接下载模式 (需已按住 K1 重新上电)")
    esp = detect_chip(port=PORT, baud=115200, connect_mode="no-reset")
    esp.ESP_RAM_BLOCK = 0x800          # OTG/桥接安全块大小
    esp.USB_RAM_BLOCK = 0x800

    print("[2] 整片恢复出厂固件 (8MB, 约 5 分钟)")
    write_flash(esp, [(0x0, str(BACKUP))], flash_mode="dio",
                flash_size="8MB", flash_freq="80m", no_progress=True)

    print("[3] 清除强制下载位 + 看门狗复位")
    esp.write_reg(OPTION1, 0)
    esp.watchdog_reset()
    print("完成! 出厂 MicroPython 已恢复 (番茄钟演示)。")


if __name__ == "__main__":
    main()
