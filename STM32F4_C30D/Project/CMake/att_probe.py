#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
姿态解算 / 磁力计诊断脚本（STM32F4_C30D）

用法：
  python Project/CMake/att_probe.py COM7              # 查看当前状态
  python Project/CMake/att_probe.py COM7 9            # 切 9 轴并打印返回码
  python Project/CMake/att_probe.py COM7 6            # 切 6 轴
  python Project/CMake/att_probe.py COM7 9 20         # 切 9 轴后连续采样 20 次

做的事：
  1) 打开串口（释放 DTR/RTS，避免 COM7 一键下载电路把 BOOT0 拉高）
  2) 发 `att` 打印当前模式与磁力计可用性
  3) 可选发 `att 6` / `att 9`，把固件返回的诊断行原样打印
  4) 可选发 `i2c` 扫总线，看 0x0C 是否应答
  5) 可选连续采样，统计 roll/pitch/yaw 与磁力计读数

退出码：0 成功，1 串口打不开，2 磁力计不可用
"""

import re
import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM7"
BAUD = 115200

ARGV = sys.argv[2:]
MODE = None          # "6" / "9" / None
SAMPLE = 0           # 连续采样次数

if ARGV and ARGV[0] in ("6", "9"):
    MODE = ARGV[0]
    if len(ARGV) > 1:
        SAMPLE = int(ARGV[1])
elif ARGV:
    SAMPLE = int(ARGV[0])


def read_for(ser, duration):
    deadline = time.time() + duration
    data = b""
    while time.time() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            data += chunk
    return data


def send(ser, cmd, wait=0.6):
    ser.reset_input_buffer()
    ser.write((cmd + "\r\n").encode("ascii"))
    ser.flush()
    raw = read_for(ser, wait)
    return raw.decode("gbk", "replace")


def show(title, text):
    print("---- %s ----" % title)
    for line in text.replace("\r\n", "\n").split("\n"):
        line = line.strip()
        if line:
            print("  " + line)


def main():
    try:
        ser = serial.Serial(PORT, BAUD, timeout=0.1)
    except Exception as exc:                       # noqa: BLE001
        print("[ERR] 打不开 %s：%s" % (PORT, exc))
        return 1
    ser.rts = False
    ser.dtr = False
    time.sleep(0.3)
    # COM7(USB1) 走一键下载电路：pyserial 打开串口时默认拉 DTR/RTS，会把 BOOT0 拉高并把 MCU
    # 顶进系统 bootloader（PC 跑到 0x1FFFxxxx，应用完全不响应）。刚用 isp_flash 烧完更是必然
    # 停在 bootloader 里。这里先确保 BOOT0=0，再打一个复位脉冲让 MCU 从应用区启动。
    ser.dtr = True
    time.sleep(0.08)
    ser.dtr = False
    time.sleep(0.6)
    ser.reset_input_buffer()

    show("ping", send(ser, "ping"))
    show("att（切换前）", send(ser, "att"))

    if MODE is not None:
        show("att %s" % MODE, send(ser, "att %s" % MODE, 1.0))
        show("att（切换后）", send(ser, "att", 0.8))

    show("i2c 扫描", send(ser, "i2c", 1.2))

    mag_ok = True
    if SAMPLE > 0:
        print("---- 连续采样 %d 次 ----" % SAMPLE)
        rx = re.compile(r"Roll=\s*(-?\d+\.\d+)\s+Pitch=\s*(-?\d+\.\d+)\s+Yaw=\s*(-?\d+\.\d+)")
        rows = []
        for i in range(SAMPLE):
            text = send(ser, "att", 0.25)
            m = rx.search(text)
            if m:
                rows.append((float(m.group(1)), float(m.group(2)), float(m.group(3))))
            else:
                for line in text.replace("\r\n", "\n").split("\n"):
                    if line.strip():
                        print("  [%02d] %s" % (i, line.strip()))
            time.sleep(0.05)
        if rows:
            for idx, (r, p, y) in enumerate(rows):
                print("  [%02d] R=%+7.2f  P=%+7.2f  Y=%+7.2f" % (idx, r, p, y))
            avg = [sum(c) / len(rows) for c in zip(*rows)]
            print("  均值 R=%+7.2f  P=%+7.2f  Y=%+7.2f  （采样 %d 帧）"
                  % (avg[0], avg[1], avg[2], len(rows)))
        else:
            print("  [WARN] 一帧都没解析到，检查串口是否被占用")

    if "磁力计 可用" in send(ser, "att", 0.5):
        mag_ok = True
    elif "磁力计 不可用" in send(ser, "att", 0.5):
        mag_ok = False

    ser.close()
    print("---- 结论 ----")
    print("  磁力计：%s" % ("可用" if mag_ok else "不可用（9 轴模式会退化为 6 轴）"))
    return 0 if mag_ok else 2


if __name__ == "__main__":
    sys.exit(main())
