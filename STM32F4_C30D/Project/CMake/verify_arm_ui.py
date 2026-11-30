# -*- coding: utf-8 -*-
"""机械臂 X/Z 页 + 菜单页离线渲染核对

从 bsp_oled_cn.c 抠出真实字模，按 GUI_DrawTitle / OLED_ShowStringEx 的
排版规则逐行累加像素宽度，检查：
  1) 每行右边界是否越过 128
  2) 文案里有没有字库里不存在的字（上电会变成空心框）
"""
import re
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
CN = os.path.join(ROOT, "Board", "Hardware", "bsp_oled_cn.c")

WIDTH = 128
TITLE_H = 16
ROW_H = 16
RIGHT = 125        # 标题栏右侧 info 的右边界
ROW_LEFT = 6       # GUI_DrawRow / 页面正文的左边距
TITLE_LEFT = 3


def load_font():
    """bsp_oled_cn.c 每条形如 {{32 字节},{"汉"}},/*n*/，取那一个汉字"""
    src = open(CN, "rb").read().decode("gbk", errors="replace")
    return set(re.findall(r'\},\{"(.)"\}\}', src))


def char_width(ch):
    return 8 if ord(ch) < 0x80 else 16


def text_width(s):
    return sum(char_width(c) for c in s)


def check_line(tag, x0, s, font):
    w = text_width(s)
    end = x0 + w
    miss = [c for c in s if ord(c) > 0x7F and c not in font]
    ok = "OK " if end <= WIDTH else "溢出"
    print("   %-4s %-26s x=%3d w=%3d 右边界=%3d  %s%s"
          % (tag, s, x0, w, end, ok,
             ("  缺字:" + "".join(miss)) if miss else ""))
    return end, miss


def page(title, info, rows, font, label):
    print("\n[%s]" % label)
    end, miss = check_line("标题", TITLE_LEFT, title, font)
    if info:
        ix = RIGHT - text_width(info)
        print("   info %-26s x=%3d w=%3d 右边界=%3d  %s"
              % (info, ix, text_width(info), ix + text_width(info),
                 "OK " if ix > end else "与标题重叠"))
        if ix <= end:
            miss.append("<title/info overlap>")
    for r in rows:
        e, m = check_line("行", ROW_LEFT, r, font)
        miss += m
    return miss


def main():
    font = load_font()
    print("字模 %d 个" % len(font))

    all_miss = []

    # 1. 机械臂菜单页（标题 + 6 项，一屏三行，info 显示 选中/总数）
    items = ["X 坐标", "Z 坐标", "爪子开合", "爪子旋转", "全部回中", "全部卸力"]
    all_miss += page("机械臂", "1/6", items[:3], font, "机械臂菜单 第1屏")
    all_miss += page("机械臂", "6/6", items[3:], font, "机械臂菜单 第2屏(滚动到底)")

    # 2. X/Z 页各种状态
    status = ["可到达", "x 太小", "z 太低", "太远了", "太近了",
              "大臂超限", "肘部超限", "腕部超限", "够不到"]
    for st in status:
        rows = ["X %.0fmm" % 200, "Z %.0fmm" % 0, st]
        all_miss += page("机械臂 XZ", "X", rows, font, "X/Z 页 状态=" + st)

    # 3. 大数值 / 边界值（z 地面 -220、上限 360、负号与三位数组合最长）
    for x, z in [(350, 360), (65, -220), (0, -220), (999, 999), (350, -220)]:
        rows = ["X %.0fmm" % x, "Z %.0fmm" % z, "确定=>移动"]
        all_miss += page("机械臂 XZ", "Z", rows, font, "X/Z 页 x=%d z=%d" % (x, z))

    # 4. 已移动
    rows = ["X %.0fmm" % 210, "Z %.0fmm" % -50, "已移动"]
    all_miss += page("机械臂 XZ", "Z", rows, font, "X/Z 页 已移动")

    # 5. 爪子旋转页：第一行是进度条（不占文字宽度），这里只核对下面两行文字。
    #    角度取两端与负号/一位数组合，-90 是最宽的一档（"-90" 三位 + 汉字）
    for deg in (-90, -45, 0, 5, 90):
        rows = ["旋转 %d 度" % deg, "确定=>下发"]
        all_miss += page("机械臂", "爪子旋转", rows, font, "爪子旋转页 %d 度" % deg)
    rows = ["旋转 30 度", "已下发"]
    all_miss += page("机械臂", "爪子旋转", rows, font, "爪子旋转页 已下发")

    print("\n缺字合计: %s" % (sorted(set(all_miss)) if all_miss else "无"))


if __name__ == "__main__":
    main()
