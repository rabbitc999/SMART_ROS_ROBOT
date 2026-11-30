#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""速度环 / 参数区 / 校准命令的现场测试脚本。

用法：
  python Project/CMake/speed_verify.py COM7            # 只读检查
  python Project/CMake/speed_verify.py COM7 flash      # 参数区 Flash 往返
  python Project/CMake/speed_verify.py COM7 calibrate  # 追加 calibrate speed（车轮必须架空）
  python Project/CMake/speed_verify.py COM7 drive      # 追加低速驱动测试（车轮必须架空）
"""

import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM7"
MODE = sys.argv[2] if len(sys.argv) > 2 else "read"
BAUD = 115200


def open_port():
    ser = serial.Serial(PORT, BAUD, timeout=0.1)
    # 板载 CH9102 带一键下载电路，打开后必须立刻释放，否则芯片进系统 bootloader
    ser.rts = False
    ser.dtr = False
    time.sleep(0.3)
    ser.reset_input_buffer()
    return ser


def read_for(ser, duration):
    deadline = time.time() + duration
    data = b""
    while time.time() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            data += chunk
    return data


def send(ser, cmd, wait=0.8):
    ser.reset_input_buffer()
    ser.write((cmd + "\r\n").encode("ascii"))
    ser.flush()
    return read_for(ser, wait)


def show(title, raw):
    text = raw.decode("gbk", "replace").replace("\r", "")
    text = "\n".join(line for line in text.split("\n") if line.strip())
    print("--- %s ---" % title)
    print(text if text else "(无回显)")
    print()


def main():
    ser = open_port()
    print("port=%s baud=%d mode=%s\n" % (PORT, BAUD, MODE))

    show("ping", send(ser, "ping", 0.6))
    show("ver", send(ser, "ver", 0.8))
    show("param", send(ser, "param", 0.8))
    show("motor（静止读速度）", send(ser, "motor", 0.8))

    if MODE in ("flash", "all"):
        # 先改两个可观测字段，确认存的是 RAM 里的当前值而不是编进固件的默认值
        show("param save", send(ser, "param save", 2.5))
        show("param（save 后应立即报 Flash 有效）", send(ser, "param", 0.8))
        show("param default", send(ser, "param default", 0.8))
        show("param（default 后）", send(ser, "param", 0.8))
        show("param load", send(ser, "param load", 2.5))
        show("param（load 后应回到 save 时的值）", send(ser, "param", 0.8))

    if MODE in ("calibrate", "all"):
        show("calibrate speed", send(ser, "calibrate speed", 1.0))
        # 状态机超时上限 1400 拍 x 20ms = 28s，留余量等 35s
        print("等待校准完成（最长约 28 秒，等 35 秒）...\n")
        show("校准回显", read_for(ser, 35.0))
        show("param（校准后）", send(ser, "param", 0.8))

    if MODE in ("drive", "all"):
        for v, w in ((0.1, 0.0), (0.0, 0.5), (0.0, 0.0)):
            show("motor %.1f %.1f" % (v, w), send(ser, "motor %.1f %.1f" % (v, w), 0.4))
            show("  -> 实测", send(ser, "motor", 2.0)[-400:])

    ser.close()


main()
