# -*- coding: utf-8 -*-
"""生成 OLED 24px 数字大字库 src/oled_font_big.h（Bahnschrift Bold，Windows 系统字体）。
约定与 oled_font.h 相同：rows[] 每个元素是一行，bit0 = 最左列，height = 24。
用法: python tools/gen_oled_big_digits.py
"""
from PIL import Image, ImageDraw, ImageFont
import os

FONT_PATH = r"C:\Windows\Fonts\bahnschrift.ttf"
FONT_SIZE = 34          # 实测数字墨迹高 24px
THRESHOLD = 128
CHARS = "0123456789:.-"
OUT_PATH = r"E:\Project\GPS_project\src\oled_font_big.h"
OUT_H = 24
OUT_PREVIEW = r"E:\Project\GPS_project\tools\oled_big_digits_preview.png"


def crop_bitmap(ch, font, y_top, y_bot):
    canvas = Image.new("L", (96, 96), 0)
    d = ImageDraw.Draw(canvas)
    d.text((20, 10), ch, font=font, fill=255)
    px = canvas.load()
    # 水平墨迹范围（含整体 y_top..y_bot 区域）
    xs = []
    for y in range(y_top, y_bot + 1):
        for x in range(96):
            if px[x, y] >= THRESHOLD:
                xs.append(x)
    if not xs:
        return [], 0
    x0, x1 = min(xs), max(xs)
    w = x1 - x0 + 1
    rows = []
    for y in range(y_top, y_bot + 1):
        bits = 0
        for x in range(x0, x1 + 1):
            if px[x, y] >= THRESHOLD:
                bits |= 1 << (x - x0)
        rows.append(bits)
    # 去掉全空的最底行？保持统一 24 行网格，不单独裁剪
    return rows, w


def main():
    font = ImageFont.truetype(FONT_PATH, FONT_SIZE)
    # 用全部数字确定统一垂直网格
    canvas = Image.new("L", (96, 96), 0)
    d = ImageDraw.Draw(canvas)
    d.text((20, 10), "0123456789", font=font, fill=255)
    px = canvas.load()
    ys = [y for y in range(96) for x in range(96) if px[x, y] >= THRESHOLD]
    y0, y1 = min(ys), max(ys)
    h = y1 - y0 + 1
    assert h == 24, f"unexpected digit ink height {h}"
    # 预留基线底部空白，保证冒号/小数点位置与原 16px 风格一致（数字占满 24 行）
    glyphs = []
    for ch in CHARS:
        rows, w = crop_bitmap(ch, font, y0, y1)
        if w == 0:
            # 空白字符备用，不写入
            continue
        glyphs.append((ch, w, rows))
    # 生成头文件
    lines = []
    lines.append("/*")
    lines.append(" * oled_font_big.h —— OLED 24px 数字大字库（自动生成，请勿手改）")
    lines.append(" * 生成脚本: tools/gen_oled_big_digits.py；字体: Bahnschrift Bold 34px 阈值化点阵")
    lines.append(" * 点阵约定: rows[] 每个元素是一行, bit0 = 最左列。")
    lines.append(" */")
    lines.append("#ifndef OLED_FONT_BIG_H")
    lines.append("#define OLED_FONT_BIG_H")
    lines.append("")
    lines.append("#include <stdint.h>")
    lines.append("")
    lines.append("#define OLED_DIGIT24_H 24")
    lines.append("")
    lines.append("typedef struct {")
    lines.append("    char     ch;")
    lines.append("    uint8_t  width;")
    lines.append("    uint32_t rows[24];")
    lines.append("} oled_digit24_t;")
    lines.append("")
    lines.append("static const oled_digit24_t s_digit24_font[] = {")
    for ch, w, rows in glyphs:
        rstr = ", ".join(f"0x{r:04X}" for r in rows)
        lines.append(f"    {{'{ch}', {w:2d}, {{{rstr}}}}}, /* {ch} w={w} */")
    lines.append("};")
    lines.append("")
    lines.append("#endif /* OLED_FONT_BIG_H */")
    os.makedirs(os.path.dirname(OUT_PATH), exist_ok=True)
    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")

    # 预览图：按 24px 网格拼一行示例时间
    sample = "00:00:00  12:34:56  23:59:59"
    lookup = {ch: (w, rows) for ch, w, rows in glyphs}
    total_w = sum(lookup[c][0] if c in lookup else 8 for c in sample)
    img = Image.new("RGB", (total_w + 20, 40), (0, 0, 0))
    ipx = img.load()
    x = 10
    for c in sample:
        if c not in lookup:
            x += 8
            continue
        w, rows = lookup[c]
        for yy in range(24):
            bits = rows[yy]
            for xx in range(w):
                if bits & (1 << xx):
                    ipx[x + xx, 8 + yy] = (255, 255, 255)
        x += w
    img.save(OUT_PREVIEW)
    print("glyphs:", len(glyphs), "->", OUT_PATH)
    for ch, w, _ in glyphs:
        print(f"  {ch}: w={w}")
    for s in ("00:00:00", "12:34:56", "23:59:59", "44:44:44", "88:88:88"):
        print(f"  '{s}' width = {sum(lookup[c][0] for c in s)}")


if __name__ == "__main__":
    main()