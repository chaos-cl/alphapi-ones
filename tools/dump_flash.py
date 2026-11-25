#!/usr/bin/env python3
"""AlphaPi One S 整片 flash 备份工具 (经 raw REPL 读取, 只读操作).

用法:
    .venv/bin/python tools/dump_flash.py [输出文件]

说明:
- 该定制固件 (MicroPython 1.19.1, IDF-V4.4.6) 的 raw REPL 应答格式为
  ``OK + stdout + \\x04\\x04>``, 与标准格式不同, 本脚本已适配.
- ``esp.flash_read`` 必须传入 bytearray 缓冲区, 不能用整型长度.
- 板上的 built-in ``print`` 被官方教学模块劫持(重定向到 TFT 屏),
  因此数据回传统一走 ``sys.stdout.write``.
"""

import base64
import serial
import sys
import time

PORT = "/dev/cu.usbmodemAlphaPi_ONES2"
TOTAL = 8 * 1024 * 1024  # 8MB, esp.flash_size() 实测
CHUNK = 8192


def drain(s, t=0.3):
    time.sleep(t)
    try:
        return s.read(65536)
    except Exception:
        return b""


def raw_exec(s, code, timeout=20):
    s.write(code + b"\x04")
    buf = b""
    deadline = time.time() + timeout
    while time.time() < deadline:
        n = s.in_waiting
        c = s.read(n if n else 1)  # 非阻塞读取, 避免每块都吃满串口超时
        if c:
            buf += c
            if buf.endswith(b"\x04\x04>") or buf.endswith(b"\x04>"):
                break
    return buf


def main():
    out_path = sys.argv[1] if len(sys.argv) > 1 else "firmware/alphapi_ones_factory_backup.bin"
    s = serial.Serial(PORT, 115200, timeout=2)
    drain(s, 0.3)
    s.write(b"\x02"); drain(s, 0.3)          # 确保离开 raw 模式
    s.write(b"\x03\x03\r\n"); drain(s, 0.5)  # 中断正在运行的程序
    s.write(b"\x01"); drain(s, 0.5)          # 进入 raw REPL

    r = raw_exec(s, b"import esp,ubinascii,sys\nb=bytearray(%d)" % CHUNK)
    assert b"Traceback" not in r, r[:200]

    out = bytearray()
    t0 = time.time()
    while len(out) < TOTAL:
        addr = len(out)
        r = raw_exec(
            s,
            f"esp.flash_read({addr},b)\nsys.stdout.write(ubinascii.b2a_base64(b))\n".encode(),
        )
        if b"Traceback" in r:
            raise RuntimeError(f"read failed at {addr:#x}: {r[:150]}")
        out += base64.b64decode(r[2:].split(b"\x04")[0].strip())
        if (addr // CHUNK) % 128 == 0:
            el = time.time() - t0
            print(f"{addr:#010x} {addr * 100 // TOTAL}% {el:.0f}s", flush=True)

    s.write(b"\x02"); drain(s, 0.3)
    s.write(b"\x03\r\n"); drain(s, 0.2)
    s.close()

    with open(out_path, "wb") as f:
        f.write(out)
    print(f"DUMP OK: {len(out)} bytes -> {out_path} (magic {hex(out[0])})")


if __name__ == "__main__":
    main()
