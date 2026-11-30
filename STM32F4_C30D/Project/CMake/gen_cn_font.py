#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
OLED 16x16 中文字模生成器

按江协科技 OLED 的存储格式输出：
    纵向 8 点，低位在上（bit0 = 该列最上面的像素）
    先左后右（16 列），先上后下（上半 16 字节 + 下半 16 字节，共 32 字节）

用法:
    python gen_cn_font.py           生成 bsp_oled_cn.c（写入 Board/Hardware/，GBK）
    python gen_cn_font.py --preview 只打印点阵，不写文件
"""

import sys
import os

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8")

from PIL import Image, ImageDraw, ImageFont

FONT_PATH = "C:/Windows/Fonts/simsun.ttc"
FONT_SIZE = 16
THRESHOLD = 96          # 二值化阈值
CELL = 16

# ------------------------------------------------------------------ 文案来源
#
# 字表从源码里自动捞，不再手写。
#
# 手写词表的教训：界面文案改了以后忘了同步，屏幕上就出现一片空心框，
# 而且编译完全正常、没有任何告警，只有上电才看得见。这里直接扫 User/ 下
# 所有 .c/.h 的双引号字面量，界面用到什么字就生成什么字，改文案后重跑一次
# 脚本即可，不会漏。
#
# 副作用：注释里用 ASCII 双引号括起来的汉字也会被收进来（比如 "参数存储"），
# 多收几十个字、每个 35 字节，几 KB 而已，比漏字安全得多。

import glob
import re

SCAN_SUBDIR = os.path.join("..", "..", "User")
LITERAL_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')

# 驱动层里也有直接上屏的文案（例如 bsp_arm.c 的 Arm_StatusText()，
# GUI 会把返回值原样画到第三行）。只扫 User/ 会漏掉这几个字，
# 上电就是几个空心框，所以把这些文件一起算进来。
EXTRA_SCAN = [os.path.join("..", "..", "Board", "Hardware", "bsp_arm.c")]


def build_char_list():
    root = os.path.dirname(os.path.abspath(__file__))
    user = os.path.normpath(os.path.join(root, SCAN_SUBDIR))

    files = sorted(glob.glob(os.path.join(user, "*.c"))) + \
            sorted(glob.glob(os.path.join(user, "*.h")))
    files += [os.path.normpath(os.path.join(root, p)) for p in EXTRA_SCAN]

    chars = []
    seen = set()

    for path in files:
        try:
            text = open(path, "rb").read().decode("gbk")
        except (UnicodeDecodeError, OSError):
            continue

        for m in LITERAL_RE.finditer(text):
            for ch in m.group(1):
                if (ord(ch) > 0x7F) and (ch not in seen):
                    seen.add(ch)
                    chars.append(ch)

    if not chars:
        raise SystemExit("没有从 User/ 里扫到任何汉字，检查路径")

    print(f"扫到 {len(files)} 个源文件（含 {len(EXTRA_SCAN)} 个驱动层），去重后 {len(chars)} 个汉字")
    return chars


def render(ch):
    """把一个汉字渲染成 16x16 的二值矩阵，返回 16 行，每行 16 个 0/1。"""
    img = Image.new("L", (CELL, CELL), 0)
    draw = ImageDraw.Draw(img)
    font = ImageFont.truetype(FONT_PATH, FONT_SIZE)

    # 用 bbox 做垂直居中，避免小字整体偏下
    bbox = draw.textbbox((0, 0), ch, font=font)
    w = bbox[2] - bbox[0]
    h = bbox[3] - bbox[1]
    ox = (CELL - w) // 2 - bbox[0]
    oy = (CELL - h) // 2 - bbox[1]
    draw.text((ox, oy), ch, font=font, fill=255)

    px = img.load()
    return [[1 if px[x, y] >= THRESHOLD else 0 for x in range(CELL)]
            for y in range(CELL)]


def to_bytes(rows):
    """16x16 矩阵 -> 32 字节：前 16 字节上半页，后 16 字节下半页，bit0 在上。"""
    out = []
    for half in (0, 1):
        for x in range(CELL):
            b = 0
            for bit in range(8):
                y = half * 8 + bit
                if rows[y][x]:
                    b |= (1 << bit)
            out.append(b)
    return out


def preview(ch, rows):
    print(f"--- {ch} ---")
    for row in rows:
        print("  " + "".join("#" if v else "." for v in row))


def fmt_bytes(data):
    return ",".join(f"0x{v:02X}" for v in data)


def main():
    chars = build_char_list()
    only_preview = "--preview" in sys.argv

    if only_preview:
        for ch in (sys.argv[sys.argv.index("--preview") + 1]
                   if len(sys.argv) > sys.argv.index("--preview") + 1 else "状态监视参数"):
            rows = render(ch)
            preview(ch, rows)
            print("  " + fmt_bytes(to_bytes(rows)))
        return 0

    # 生成 C 文件
    lines = []
    lines.append('/*')
    lines.append(' * 16x16 中文字模表（自动生成，勿手改）')
    lines.append(' * 生成脚本：Project/CMake/gen_cn_font.py')
    lines.append(f' * 字体：simsun {FONT_SIZE}px  阈值 {THRESHOLD}')
    lines.append(f' * 字数：{len(chars)}')
    lines.append(' */')
    lines.append('')
    lines.append('#include "bsp_oled_cn.h"')
    lines.append('')
    lines.append('const ChineseCell_t g_OledCnFont[] = {')
    for i, ch in enumerate(chars):
        data = to_bytes(render(ch))
        lines.append(f'    {{{{{fmt_bytes(data)}}},{{"{ch}"}}}},/*{i}*/')
    # 未收录字时的默认图形：一个空心方框
    box = []
    for half in (0, 1):
        for x in range(CELL):
            b = 0
            for bit in range(8):
                y = half * 8 + bit
                if x == 0 or x == CELL - 1 or y == 0 or y == CELL - 1:
                    b |= (1 << bit)
            box.append(b)
    lines.append('    /* 未收录汉字时的默认图形（空心框），必须位于数组末尾 */')
    lines.append(f'    {{{{{fmt_bytes(box)}}},{{""}}}},')
    lines.append('};')
    lines.append('')
    lines.append(f'const uint16_t g_OledCnFontCount = {len(chars)}U;')
    lines.append('')

    out_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                           "..", "..", "Board", "Hardware")
    out_path = os.path.normpath(os.path.join(out_dir, "bsp_oled_cn.c"))
    with open(out_path, "w", encoding="gbk", newline="\r\n") as f:
        f.write("\n".join(lines))

    print(f"已生成 {out_path}  共 {len(chars)} 字")
    print("汉字表：" + "".join(chars))
    return 0


if __name__ == "__main__":
    sys.exit(main())
