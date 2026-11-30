#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
WS2812 尾灯颜色核对脚本（PC7 + CYCCNT 时序版）

按固定顺序发一串已知颜色，用来核对三件事：

  1) GRB 字节顺序是否接反 —— 发纯红必须出纯红，出绿就是顺序错了。
     WS2812 的数据顺序是 G→R→B，而人写代码时习惯 R,G,B，
     `WS2812_SetPixel()` 里如果 g/r 放反，编译、时序全都正常，只有颜色不对。
  2) 两颗级联是否都在亮（custom 模式下两颗同色是设计如此）。
  3) 亮度百分比是不是线性乘在颜色上。

用法：
  python light_test.py COM7                # 10 色循环，每色 1.2 秒
  python light_test.py COM7 --bright 60    # 指定亮度百分比（默认 40）
  python light_test.py COM7 --step         # 每色等回车再切下一个，逐个人工核对
  python light_test.py COM7 --breath       # 呼吸两轮：0 -> 100 -> 0

说明：
  - 只发字符串命令，走的是命令控制台（COM7 / 115200），不碰 HEX 协议。
  - 不动 DTR/RTS：板上 DTR 接 NRST，乱拉会把板子复位。
  - `light rear rgb` 只改颜色、不自动切模式，所以脚本先发 `mode custom`。
"""

import argparse
import sys
import time

import serial

# (肉眼应该看到的颜色, R, G, B)
COLORS = [
    ("红色", 255, 0, 0),
    ("绿色", 0, 255, 0),
    ("蓝色", 0, 0, 255),
    ("白色", 255, 255, 255),
    ("黄色", 255, 255, 0),
    ("青色", 0, 255, 255),
    ("品红", 255, 0, 255),
    ("橙色", 255, 128, 0),
    ("紫色", 128, 0, 255),
    ("熄灭", 0, 0, 0),
]


def open_port(port: str, baud: int) -> serial.Serial:
    ser = serial.Serial(port, baud, timeout=0.1)
    time.sleep(0.15)
    ser.rts = False
    ser.dtr = False
    time.sleep(0.15)
    ser.reset_input_buffer()
    return ser


def send(ser: serial.Serial, cmd: str, wait: float = 0.25) -> str:
    """发一条命令并收回显（设备回显是 GBK）。"""
    ser.reset_input_buffer()
    ser.write((cmd + "\r\n").encode("gbk"))
    ser.flush()

    end = time.time() + wait
    buf = bytearray()
    while time.time() < end:
        chunk = ser.read(64)
        if chunk:
            buf += chunk
    return buf.decode("gbk", "replace").strip().replace("\r\n", " | ")


def run_breath(ser: serial.Serial, restore: int) -> None:
    print("\n呼吸两轮（亮度 0 -> 100 -> 0），观察有没有跳变、闪烁或丢灯：")
    steps = list(range(0, 101, 5)) + list(range(100, -1, -5))
    for _ in range(2):
        for pct in steps:
            # 不等回显：这一步要的是视觉连续性，等回显会一顿一顿
            ser.write(("light rear bright %d\r\n" % pct).encode("gbk"))
            ser.flush()
            time.sleep(0.04)
    ser.reset_input_buffer()
    ser.write(("light rear bright %d\r\n" % restore).encode("gbk"))
    ser.write(b"light rear rgb 0 0 0\r\n")
    ser.flush()
    time.sleep(0.2)
    print("  完成，已恢复亮度 %d%% 并熄灭。" % restore)


def main() -> int:
    ap = argparse.ArgumentParser(description="WS2812 尾灯颜色核对")
    ap.add_argument("port", help="串口号，例如 COM7")
    ap.add_argument("--baud", type=int, default=115200, help="默认 115200")
    ap.add_argument("--bright", type=int, default=40, help="亮度百分比 1~100，默认 40")
    ap.add_argument("--hold", type=float, default=1.2, help="每色停留秒数，默认 1.2")
    ap.add_argument("--step", action="store_true", help="每色等回车再切下一个")
    ap.add_argument("--breath", action="store_true", help="只跑呼吸，不发静态色")
    args = ap.parse_args()

    bright = max(1, min(100, args.bright))

    try:
        ser = open_port(args.port, args.baud)
    except serial.SerialException as exc:
        print("打不开 %s：%s" % (args.port, exc))
        return 1

    try:
        print("切到 custom 模式：%s" % send(ser, "light rear mode custom"))
        print("设置亮度 %d%%：%s" % (bright, send(ser, "light rear bright %d" % bright)))

        if args.breath:
            run_breath(ser, bright)
            return 0

        print("\n按顺序发送 %d 种颜色，请核对灯上的实际颜色：" % len(COLORS))
        for name, r, g, b in COLORS:
            echo = send(ser, "light rear rgb %d %d %d" % (r, g, b))
            print("  %-4s rgb(%3d,%3d,%3d)  %s" % (name, r, g, b, echo))
            if args.step:
                input("    看完按回车继续 ...")
            else:
                time.sleep(args.hold)

        send(ser, "light rear rgb 0 0 0")
        print("\n已熄灭。")
        print("判据：")
        print("  发红出红        -> GRB 顺序正确")
        print("  发红出绿        -> bsp_ws2812.c 的 SetPixel 里 g/r 位置写反了")
        print("  两颗都亮        -> 级联链路正常（custom 模式两颗同色是设计如此）")
        print("  某色缺失        -> 该通道数据位丢了，重点看时序高电平宽度")
        return 0
    finally:
        ser.close()


if __name__ == "__main__":
    sys.exit(main())
