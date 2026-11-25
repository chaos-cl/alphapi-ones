#!/usr/bin/env python3
"""把 SMB 素材 PNG 转成 C 头文件 (RGB565 + 1bit alpha), 供 ESP-IDF demo 使用.

素材来源: github.com/reruns/mario (NES SMB 复刻项目的 sprites/player.png 与 tiles.png)
- 小马里奥帧在 player.png 每列的 (16 宽 x 32 高), 列 5=站立, 6/7/8=跑步, 10=跳跃
- 云朵 = tiles.png (9,20)-(11,22), 32x32
- 地面砖 = tiles.png (1,0), 16x16

用法: .venv/bin/python idf-mario/tools/gen_assets.py
输出: idf-mario/main/mario_assets.h
"""

from PIL import Image
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ASSETS = ROOT / "assets"
OUT = ROOT / "main" / "mario_assets.h"

FRAME_COLS = {"stand": 5, "walk1": 6, "walk2": 7, "walk3": 8, "jump": 10}


def rgb565(px):
    r, g, b = px[0], px[1], px[2]
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def emit_image(f, name, img, scale=1):
    """img: RGBA PIL image; scale>1 时最近邻放大."""
    w, h = img.size
    w, h = w * scale, h * scale
    pixels = img.resize((w, h), Image.NEAREST).load()
    f.write(f"// {name}: {w}x{h}\n")
    f.write(f"#define {name.upper()}_W {w}\n#define {name.upper()}_H {h}\n")
    f.write(f"static const uint16_t {name}_pix[{w}*{h}] = {{\n")
    for y in range(h):
        row = ", ".join(f"0x{rgb565(pixels[x, y]):04X}" for x in range(w))
        f.write("  " + row + ",\n")
    f.write("};\n")
    f.write(f"static const uint8_t {name}_a[{w}*{h}] = {{\n")
    for y in range(h):
        row = ", ".join("1" if pixels[x, y][3] > 127 else "0" for x in range(w))
        f.write("  " + row + ",\n")
    f.write("};\n\n")


def main():
    player = Image.open(ASSETS / "player.png").convert("RGBA")
    tiles = Image.open(ASSETS / "tiles.png").convert("RGBA")

    with open(OUT, "w") as f:
        f.write("// 自动生成: idf-mario/tools/gen_assets.py, 勿手改\n")
        f.write("#pragma once\n#include <stdint.h>\n\n")
        for name, col in FRAME_COLS.items():
            emit_image(f, f"mario_{name}", player.crop((col * 16, 0, col * 16 + 16, 32)))
        emit_image(f, "cloud", tiles.crop((9 * 16, 20 * 16, 11 * 16, 22 * 16)))
        emit_image(f, "ground", tiles.crop((1 * 16, 0, 2 * 16, 16)))
    print(f"written: {OUT}")


if __name__ == "__main__":
    main()
