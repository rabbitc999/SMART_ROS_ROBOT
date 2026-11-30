#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
OLED 界面模拟截图生成器

不是画示意图，是按真实字模与真实排版规则逐像素渲染：

  字模    Board/Hardware/bsp_oled_font.h（ASCII 8x16 / 6x8）
          Board/Hardware/bsp_oled_cn.c  （16x16 汉字 283 字）
  规则    OLED_ShowImage 的页式位序、OLED_ReverseArea 的取反、
          GUI_DrawTitle / GUI_DrawRow / GUI_DrawBar / GUI_DrawBatteryIcon /
          GUI_DrawWifiIcon 的坐标与调用顺序、
          PageHome_Draw / PageArmSpin_Draw 的逐行内容

所以图里出现的字、图标、反白范围都和下位机实际显示一致。
唯一的"编"是数值：用一组典型读数（12.4V / 92% / 192.168.1.50 / 62% ...）。

用法：
    python ui_mock.py                 # 输出 doc/Image/ui-fig*.png
    python ui_mock.py --scale 10      # 改放大倍数（默认 8）

改了版式之后要同步改本脚本的页面函数再重跑，否则图和代码会走散。
"""

import argparse
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
FONT_ASCII = os.path.join(ROOT, "Board", "Hardware", "bsp_oled_font.h")
FONT_CN = os.path.join(ROOT, "Board", "Hardware", "bsp_oled_cn.c")
OUT_DIR = os.path.normpath(os.path.join(ROOT, "..", "doc", "Image"))

W = 128
H = 64

HEX2 = re.compile(r"0x([0-9A-Fa-f]{2})")


# ======================= 字模 =======================

def load_ascii(path, decl):
    """读 s_OledFont8x16[95][16] / s_OledFont6x8[95][6]，返回 95 条字节列表。"""
    src = open(path, encoding="gbk").read()
    m = re.search(decl + r"\s*=\s*\{(.*?)\n\};", src, re.S)
    if m is None:
        raise SystemExit("找不到字模数组 %s，文件格式变了？" % decl)
    rows = re.findall(r"\{([0-9A-Fa-fx,\s]+)\}", m.group(1))
    font = [[int(v, 16) for v in HEX2.findall(r)] for r in rows]
    if len(font) != 95:
        raise SystemExit("%s 应有 95 个字符，实际 %d" % (decl, len(font)))
    return font


def load_cn(path):
    """读 g_OledCnFont[]，返回 (字形dict, 缺字兜底字形)。"""
    src = open(path, encoding="gbk").read()
    pairs = re.findall(r"\{\{([^}]*)\},\{\"(.*?)\"\}\}", src)
    glyph, fallback = {}, None
    for data, ch in pairs:
        vals = [int(v, 16) for v in HEX2.findall(data)]
        if len(vals) != 32:
            continue
        if ch == "":
            fallback = vals
        else:
            glyph[ch] = vals
    if not glyph:
        raise SystemExit("中文字模一个都没解析出来")
    return glyph, fallback


F8X16 = load_ascii(FONT_ASCII, r"s_OledFont8x16\[95\]\[16\]")
F6X8 = load_ascii(FONT_ASCII, r"s_OledFont6x8\[95\]\[6\]")
CN, CN_MISSING = load_cn(FONT_CN)


# ======================= 显存与基本图元 =======================

class Screen(object):
    def __init__(self):
        self.px = [[0] * W for _ in range(H)]

    # ---- 点 ----
    def dot(self, x, y, on):
        if 0 <= x < W and 0 <= y < H:
            self.px[int(y)][int(x)] = 1 if on else 0

    def get(self, x, y):
        if 0 <= x < W and 0 <= y < H:
            return self.px[int(y)][int(x)]
        return 0

    # ---- 线（Bresenham，与 OLED_DrawLine 等价）----
    def line(self, x0, y0, x1, y1, on=1):
        dx, dy = abs(x1 - x0), -abs(y1 - y0)
        sx = 1 if x0 < x1 else -1
        sy = 1 if y0 < y1 else -1
        err = dx + dy
        while True:
            self.dot(x0, y0, on)
            if x0 == x1 and y0 == y1:
                break
            e2 = 2 * err
            if e2 >= dy:
                err += dy
                x0 += sx
            if e2 <= dx:
                err += dx
                y0 += sy

    # ---- 矩形 ----
    def clear_area(self, x, y, w, h):
        for j in range(y, y + h):
            for i in range(x, x + w):
                self.dot(i, j, 0)

    def fill_rect(self, x, y, w, h, on):
        for row in range(y, y + h):
            self.line(x, row, x + w - 1, row, on)

    def border(self, x, y, w, h):
        r, b = x + w - 1, y + h - 1
        self.line(x, y, r, y, 1)
        self.line(x, b, r, b, 1)
        self.line(x, y, x, b, 1)
        self.line(r, y, r, b, 1)

    def reverse_area(self, x, y, w, h):
        for j in range(y, y + h):
            for i in range(x, x + w):
                self.dot(i, j, 0 if self.get(i, j) else 1)

    # ---- 字模贴图（页式：每字节一列，低位在上）----
    def blit(self, x, y, w, h, data):
        self.clear_area(x, y, w, h)
        for j in range((h - 1) // 8 + 1):
            for i in range(w):
                byte = data[j * w + i]
                for bit in range(8):
                    if (byte >> bit) & 1:
                        self.dot(x + i, y + j * 8 + bit, 1)

    def char(self, x, y, ch, size):
        code = ord(ch)
        if size == 8:
            if 0x20 <= code <= 0x7E:
                self.blit(x, y, 8, 16, F8X16[code - 0x20])
        else:
            if 0x20 <= code <= 0x7E:
                self.blit(x, y, 6, 8, F6X8[code - 0x20])

    def cn(self, x, y, ch):
        self.blit(x, y, 16, 16, CN.get(ch, CN_MISSING))

    def text(self, x, y, s, size):
        """等价 OLED_ShowStringEx：ASCII 推进 size 像素，8x16 汉字推进 16。"""
        offset = 0
        for ch in s:
            if ord(ch) < 0x80:
                self.char(x + offset, y, ch, size)
                offset += size
            elif size == 8:
                self.cn(x + offset, y, ch)
                offset += 16
            else:
                # 6x8 塞不下 16x16 汉字，驱动会画 '?' 占位
                self.char(x + offset, y, "?", size)
                offset += size

    # ---- 文本宽度（GUI_TextWidth：只按 8x16 度量）----
    @staticmethod
    def text_width(s):
        return sum(8 if ord(c) < 0x80 else 16 for c in s)


# ======================= 框架组件（gui.c） =======================

def draw_title(scr, title, info=None):
    scr.text(3, 0, title, 8)
    if info:
        x = W - 3 - scr.text_width(info)
        if x > 3:
            scr.text(x, 0, info, 8)
    scr.reverse_area(0, 0, W, 16)
    scr.line(0, 15, W - 1, 15, 0)


def draw_row(scr, row, label, highlight):
    y = 16 + row * 16
    scr.text(6, y, label, 8)
    if highlight:
        scr.reverse_area(4, y, W - 8, 16)


def draw_bar(scr, x, y, w, h, percent):
    if w <= 2 or h <= 2:
        return
    percent = min(percent, 100)
    inner = w - 2
    scr.border(x, y, w, h)
    scr.fill_rect(x + 1, y + 1, inner, h - 2, 0)
    if percent > 0:
        scr.fill_rect(x + 1, y + 1, inner * percent // 100, h - 2, 1)


def draw_battery(scr, x, y, percent):
    percent = min(percent, 100)
    scr.border(x, y, 12, 6)
    scr.fill_rect(x + 12, y + 2, 3, 2, 1)
    scr.fill_rect(x + 1, y + 1, 10, 4, 0)
    inner = 10 * percent // 100
    if inner > 0:
        scr.fill_rect(x + 1, y + 1, inner, 4, 1)


def draw_wifi(scr, x, y, level):
    level = min(level, 4)
    for i in range(4):
        height = 2 + i * 2
        scr.fill_rect(x + i * 3, y + 8 - height, 2, height, 1 if i < level else 0)


# ======================= 页面 =======================

def page_home():
    """镜像 PageHome_Draw()。"""
    scr = Screen()

    BAT_MV = 12410.0
    FULL, EMPTY = 12600.0, 9900.0
    pct = 100 if BAT_MV >= FULL else (0 if BAT_MV <= EMPTY else
                                      int((BAT_MV - EMPTY) * 100.0 / (FULL - EMPTY)))
    rssi_pct = 62          # -65 dBm → (-65+90)/40*100
    rssi_level = 3         # 62% 落在 >=50 档

    # 标题带
    scr.text(3, 0, "小车控制板", 8)
    scr.text(85, 0, "P=%4sV" % ("%.1f" % (BAT_MV / 1000.0)), 6)
    scr.text(85, 8, "%3d%%" % pct, 6)
    draw_battery(scr, 111, 8, pct)
    scr.reverse_area(0, 0, W, 16)
    scr.line(0, 15, W - 1, 15, 0)

    # 行 1：WiFi + IP + 信号
    draw_wifi(scr, 0, 16, rssi_level)
    scr.text(13, 16, "IP=192.168.1.50", 6)
    scr.text(104, 16, "%3d%%" % rssi_pct, 6)

    # 行 2：前后测距
    scr.text(0, 24, "FRONT=123cm", 6)
    back = "BACK=47cm"
    scr.text(W - len(back) * 6, 24, back, 6)

    # 行 3：速度
    scr.text(0, 32, "v=+0.35m/s w=-1.20r/s", 6)

    # 行 4：姿态
    scr.text(0, 40, "R=+2 P=-1 Y=+178.9", 6)

    # 底部入口
    scr.text(0, 48, "确定=>菜单", 8)
    scr.reverse_area(0, 48, W, 16)
    return scr


def page_main_menu():
    """镜像 s_MainItems + GUI_DrawMenu（选中第 1 项）。"""
    scr = Screen()
    draw_title(scr, "主菜单", "1/6")
    for i, label in enumerate(["状态监视", "参数设置", "标定"]):
        draw_row(scr, i, label, i == 0)
    return scr


def page_arm_spin():
    """镜像 PageArmSpin_Draw()，腕角取 30 度。"""
    scr = Screen()
    deg = 30.0
    lo, hi = -90.0, 90.0
    percent = int((deg - lo) * 100.0 / (hi - lo) + 0.5)

    draw_title(scr, "机械臂", "爪子旋转")
    draw_bar(scr, 6, 16, 100, 14, percent)
    scr.text(6, 32, "旋转 %d 度" % int(deg), 8)
    scr.text(6, 48, "确定=>下发", 8)
    return scr


# ======================= 输出 =======================

def save(scr, path, scale):
    from PIL import Image, ImageDraw

    pad = 2
    img = Image.new("RGB", (W * scale + pad * 2, H * scale + pad * 2), (85, 85, 85))
    pix = img.load()
    for y in range(H):
        for x in range(W):
            on = scr.px[y][x]
            for dy in range(scale):
                for dx in range(scale):
                    pix[pad + x * scale + dx, pad + y * scale + dy] = \
                        (255, 255, 255) if on else (0, 0, 0)

    # 边框画在外圈留白上，不覆盖任何 OLED 像素
    ImageDraw.Draw(img).rectangle([0, 0, img.size[0] - 1, img.size[1] - 1],
                                  outline=(85, 85, 85))
    img.save(path, optimize=True)
    return img.size


def main():
    ap = argparse.ArgumentParser(description="渲染 OLED 界面模拟截图")
    ap.add_argument("--scale", type=int, default=6, help="放大倍数，默认 6（128x64 → 768x384）")
    args = ap.parse_args()

    if not os.path.isdir(OUT_DIR):
        raise SystemExit("输出目录不存在：%s" % OUT_DIR)

    pages = [
        ("ui-fig1-home.png", page_home()),
        ("ui-fig2-main-menu.png", page_main_menu()),
        ("ui-fig3-arm-spin.png", page_arm_spin()),
    ]

    for name, scr in pages:
        path = os.path.join(OUT_DIR, name)
        size = save(scr, path, args.scale)
        print("%-24s %dx%d" % (name, size[0], size[1]))

    print("字模：ASCII 8x16 %d 字 / 6x8 %d 字，汉字 %d 字"
          % (len(F8X16), len(F6X8), len(CN)))


if __name__ == "__main__":
    main()
