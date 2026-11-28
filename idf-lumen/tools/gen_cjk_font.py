#!/usr/bin/env python3
"""
生成 ESP32 / LUMEN 用的 16x16 1bpp 中文点阵字库。

字源默认是 **HZK16**（UCDOS/WPS 时代的 16x16 宋体点阵，GB2312 全字集，
人工逐像素设计，笔画不断、不改形）。这是"点对点显示"的正确做法：
不要在 PC 上把大字号轮廓缩小再阈值化，那样细笔画必然丢失/粘连。

输出格式（小端，紧凑，与 components/lumen/core/lm_cjk.c 对应）：
    offset 0   'L' 'C' 'J' 'F'
    offset 4   u16 version = 1
    offset 6   u16 glyph_count
    offset 8   u16 width  = 16
    offset 10  u16 height = 16
    offset 12  index[glyph_count]: u16 codepoint, u16 bitmap_index（升序，二分查找）
    ...        bitmap[glyph_count]: 32 字节，每行 2 字节 MSB 在左，行序自上而下

用法：
    # 首选：HZK16
    python tools/gen_cjk_font.py --hzk tools/HZK16 --out .../fonts/cjk16.bin --preview p.png

    # 没 HZK16 时退回系统字体轮廓渲染（质量差一些，仅应急）
    python tools/gen_cjk_font.py --ttf C:/Windows/Fonts/simsun.ttc --out .../fonts/cjk16.bin

同时支持 HZK12（12x12 点阵，6080 字模），用于紧凑界面模式。
    https://raw.githubusercontent.com/pixel-font-legacy/hzk-pixel-font/master/assets/fonts/HZK16
"""
import argparse
import struct
import sys

CELL = 16
HZK_GLYPH_BYTES = 32


def gb2312_charset():
    """GB2312 全部可解码字符（符号区 1-9 + 汉字区 16-87）。"""
    chars = set()
    for hi in range(0xA1, 0xF8):
        for lo in range(0xA1, 0xFF):
            try:
                chars.add(bytes((hi, lo)).decode("gb2312"))
            except UnicodeDecodeError:
                continue
    return chars


def glyph_from_hzk(blob, ch, cell=16):
    """按区位码直接取 HZK 字模；不在 GB2312 里或文件没覆盖到返回 None。

    HZK16: 16x16, 32 字节/字，每行 2 字节(16 位)
    HZK12: 12x12, 24 字节/字，每行 2 字节但只用了低 12 位
    """
    try:
        b = ch.encode("gb2312")
    except UnicodeEncodeError:
        return None
    if len(b) != 2:
        return None
    stride = 32 if cell == 16 else 24
    off = ((b[0] - 0xA1) * 94 + (b[1] - 0xA1)) * stride
    if off + stride > len(blob):
        return None
    d = blob[off:off + stride]
    if not any(d):
        return None                      # 空字模当作缺字
    rows = []
    for y in range(cell):
        # 保持 16 位原始值（12px 时高 4 位为 0）；读取端统一按 nbytes*8-w 右移，
        # 这里再移一次会导致字形错位。
        rows.append((d[y * 2] << 8) | d[y * 2 + 1])
    return rows


def glyph_from_ttf(ttf, ch, cell=16, thresh=128):
    """应急路径：16px 轮廓直接渲染 + 阈值（不做倍率降采样）。"""
    from PIL import Image, ImageDraw, ImageFont

    font = ImageFont.truetype(ttf, cell)
    img = Image.new("L", (cell + 8, cell + 8), 0)
    d = ImageDraw.Draw(img)
    bb = d.textbbox((0, 0), ch, font=font)
    w, h = bb[2] - bb[0], bb[3] - bb[1]
    d.text(((cell - w) / 2 - bb[0], (cell - h) / 2 - bb[1]), ch, font=font, fill=255)
    p = img.load()
    return [sum((1 << (cell - 1 - x)) for x in range(cell) if p[x, y] >= thresh)
            for y in range(cell)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--hzk", help="HZK16 / HZK12 文件路径（首选）")
    ap.add_argument("--cell", type=int, default=16, choices=(12, 16),
                    help="点阵尺寸：16=HZK16，12=HZK12")
    ap.add_argument("--ttf", default="C:/Windows/Fonts/simsun.ttc",
                    help="HZK16 缺字时的兜底字体")
    ap.add_argument("--out", required=True)
    ap.add_argument("--preview", default=None)
    ap.add_argument("--sample", default="设置关于传感器时钟监控音乐温度姿态水平仪读数亮度")
    args = ap.parse_args()

    if not args.hzk:
        print("[!] 未提供 --hzk，将只用轮廓渲染，中文细笔画可能断裂")

    hzk = None
    if args.hzk:
        try:
            hzk = open(args.hzk, "rb").read()
        except OSError as e:
            sys.exit(f"读取 HZK16 失败: {e}")
        print(f"HZK16: {args.hzk}  {len(hzk) / 1024:.0f} KB / {len(hzk) // 32} 字模")

    cell = args.cell
    chars = sorted(gb2312_charset(), key=ord)
    glyphs, from_hzk, from_ttf, missing = [], 0, 0, []

    for ch in chars:
        rows = glyph_from_hzk(hzk, ch, cell) if hzk else None
        if rows is not None:
            from_hzk += 1
        else:
            try:
                rows = glyph_from_ttf(args.ttf, ch, cell)
                from_ttf += 1
            except Exception:
                missing.append(ch)
                continue
        glyphs.append((ord(ch), rows))

    blob = bytearray()
    blob += b"LCJF" + struct.pack("<HHHH", 1, len(glyphs), cell, cell)
    for i, (cp, _) in enumerate(glyphs):
        blob += struct.pack("<HH", cp, i)
    for _, rows in glyphs:
        for r in rows:
            blob += struct.pack(">H", r)

    with open(args.out, "wb") as f:
        f.write(blob)

    print(f"字库: {args.out}")
    print(f"  字符 {len(glyphs)}（HZK16 {from_hzk} / 轮廓兜底 {from_ttf} / 缺 {len(missing)}）")
    print(f"  体积 {len(blob) / 1024:.1f} KB "
          f"(索引 {len(glyphs) * 4 / 1024:.1f} KB + 位图 {(cell * cell + 7) // 8 * len(glyphs) / 1024:.1f} KB)")

    if args.preview:
        write_preview(args.preview, glyphs, args.sample, cell)


def write_preview(path, glyphs, sample, cell=16):
    from PIL import Image, ImageDraw

    idx = {cp: i for i, (cp, _) in enumerate(glyphs)}
    cols, pad, zoom = 16, 2, 5
    rows_n = (len(sample) + cols - 1) // cols
    img = Image.new("RGB", (cols * (cell + pad) + pad, rows_n * (cell + pad) + pad),
                    (12, 12, 16))
    d = ImageDraw.Draw(img)
    for i, ch in enumerate(sample):
        k = idx.get(ord(ch))
        if k is None:
            continue
        ox = pad + (i % cols) * (cell + pad)
        oy = pad + (i // cols) * (cell + pad)
        for y, bits in enumerate(glyphs[k][1]):
            for x in range(cell):
                if bits & (1 << (cell - 1 - x)):
                    d.point((ox + x, oy + y), fill=(238, 244, 255))
    img.resize((img.width * zoom, img.height * zoom), Image.NEAREST).save(path)
    print(f"  预览: {path}")


if __name__ == "__main__":
    main()
