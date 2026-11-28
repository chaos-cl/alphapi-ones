#!/usr/bin/env python3
"""
把预览器输出的 PGM 转成 PNG（1:1 复刻屏幕像素，默认放大 4 倍便于查看）。

屏幕是 ST7789 160x128 彩色屏，LUMEN 画的是 1bpp（亮/灭），配色在刷屏时
映射成两色。默认按固件当前主题（蒂凡尼蓝 + 深蓝黑底）上色，用 --fg/--bg
可以看任意配色，例如 --fg "#FFFFFF" --bg "#000000" 就是原来的黑白。

用法：
    python sim/render.py sim/build/out              # 目录里所有 pgm
    python sim/render.py a.pgm b.pgm --zoom 6
    python sim/render.py sim/build/out --sheet      # 拼成一张总览图
    python sim/render.py sim/build/out --fg "#FFFFFF" --bg "#000000"
"""
import argparse
import glob
import os

from PIL import Image, ImageOps


def read_pgm(path):
    with open(path, "rb") as f:
        data = f.read()
    # P5\n<w> <h>\n255\n
    if not data.startswith(b"P5"):
        raise ValueError(f"{path}: 不是 P5 PGM")
    pos, fields = 2, []
    while len(fields) < 3:
        while pos < len(data) and data[pos : pos + 1].isspace():
            pos += 1
        if data[pos : pos + 1] == b"#":
            while data[pos : pos + 1] not in (b"\n", b""):
                pos += 1
            continue
        start = pos
        while pos < len(data) and not data[pos : pos + 1].isspace():
            pos += 1
        fields.append(int(data[start:pos]))
    pos += 1
    w, h, _ = fields
    return Image.frombytes("L", (w, h), data[pos : pos + w * h])


def hex_rgb(s):
    s = s.lstrip("#")
    if len(s) == 3:
        s = "".join(c * 2 for c in s)
    return tuple(int(s[i : i + 2], 16) for i in (0, 2, 4))


def to_png(img, zoom, fg, bg):
    # 亮 -> 主色，灭 -> 底色；中间调（抗锯齿/抖色残留）自动插值
    rgb = ImageOps.colorize(img, black=bg, white=fg)
    return rgb.resize((img.width * zoom, img.height * zoom), Image.NEAREST)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("paths", nargs="+")
    ap.add_argument("--zoom", type=int, default=4)
    ap.add_argument("--outdir", default=None)
    ap.add_argument("--sheet", action="store_true", help="把所有图拼成一张总览")
    ap.add_argument("--cols", type=int, default=3)
    ap.add_argument("--fg", default="#0ABAB5", help="点亮像素的颜色（默认蒂凡尼蓝）")
    ap.add_argument("--bg", default="#070B0F", help="底色（默认深蓝黑）")
    args = ap.parse_args()
    fg, bg = hex_rgb(args.fg), hex_rgb(args.bg)

    files = []
    for p in args.paths:
        if os.path.isdir(p):
            files += sorted(glob.glob(os.path.join(p, "*.pgm")))
        else:
            files.append(p)
    if not files:
        raise SystemExit("没有找到 pgm 文件")

    outdir = args.outdir or os.path.dirname(files[0]) or "."
    os.makedirs(outdir, exist_ok=True)

    imgs = [(os.path.basename(f)[:-4], read_pgm(f)) for f in files]

    if args.sheet:
        zoom = args.zoom
        pad, label_h = 8, 14
        cw, ch = imgs[0][1].width * zoom, imgs[0][1].height * zoom
        cols = min(args.cols, len(imgs))
        rows = (len(imgs) + cols - 1) // cols
        sheet = Image.new("RGB", (cols * (cw + pad) + pad,
                                  rows * (ch + pad + label_h) + pad), (18, 18, 22))
        from PIL import ImageDraw
        d = ImageDraw.Draw(sheet)
        for i, (name, img) in enumerate(imgs):
            x = pad + (i % cols) * (cw + pad)
            y = pad + (i // cols) * (ch + pad + label_h)
            d.text((x, y), name, fill=(150, 150, 160))
            sheet.paste(to_png(img, zoom, fg, bg), (x, y + label_h))
        out = os.path.join(outdir, "sheet.png")
        sheet.save(out)
        print(out)
        return

    for name, img in imgs:
        out = os.path.join(outdir, name + ".png")
        to_png(img, args.zoom, fg, bg).save(out)
        print(out)


if __name__ == "__main__":
    main()
