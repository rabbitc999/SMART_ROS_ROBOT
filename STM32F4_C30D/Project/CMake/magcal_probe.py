#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
磁力计标定流程诊断脚本（STM32F4_C30D）

用法：
  python Project/CMake/magcal_probe.py COM7                # 全自动 15 秒采集后结算
  python Project/CMake/magcal_probe.py COM7 30             # 采集 30 秒
  python Project/CMake/magcal_probe.py COM7 check          # 只查参数区与磁力计状态，不标定
  python Project/CMake/magcal_probe.py COM7 reset          # 清除标定

做的事：
  1) 复位 MCU（COM7 一键下载电路会把 BOOT0 拉高进 bootloader，必须先打复位脉冲）
  2) ping / param / att 读基线状态，确认参数区版本与默认 6 轴
  3) att 9 切九轴，确认磁力计可用
  4) att magcal 启动采集，采集期间轮询 att 看进度
  5) att magcal stop 结算，把三轴跨度/偏置/比例表格原样打印
  6) 可选 param save 落盘

退出码：0 成功，1 串口打不开，2 磁力计不可用，3 结算结果无效（没转到）
"""

import re
import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM7"
BAUD = 115200

ARG = sys.argv[2] if len(sys.argv) > 2 else ""
MODE = "run"                 # run / check / reset
SECONDS = 15.0

if ARG == "check":
    MODE = "check"
elif ARG == "reset":
    MODE = "reset"
elif ARG:
    SECONDS = float(ARG)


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
    return read_for(ser, wait).decode("gbk", "replace")


def show(title, text):
    print("---- %s ----" % title)
    body = text.replace("\r\n", "\n").strip("\n")
    for line in body.split("\n"):
        line = line.rstrip()
        if line.strip():
            print("  " + line)


def open_port():
    ser = serial.Serial(PORT, BAUD, timeout=0.1)
    ser.rts = False
    ser.dtr = False
    time.sleep(0.3)
    # 一键下载电路：打开串口时 DTR/RTS 默认电平会把 BOOT0 拉高，
    # 先确保 BOOT0=0，再打一个复位脉冲让 MCU 从应用区启动
    ser.dtr = True
    time.sleep(0.08)
    ser.dtr = False
    time.sleep(0.9)
    ser.reset_input_buffer()
    return ser


def main():
    try:
        ser = open_port()
    except Exception as exc:                       # noqa: BLE001
        print("[ERR] 打不开 %s：%s" % (PORT, exc))
        return 1

    try:
        show("ping", send(ser, "ping"))
        show("param（参数区状态）", send(ser, "param", 1.0))
        show("att（初始）", send(ser, "att"))

        if MODE == "reset":
            show("att magcal reset", send(ser, "att magcal reset", 0.8))
            show("param save", send(ser, "param save", 1.5))
            show("att（清除后）", send(ser, "att", 0.8))
            return 0

        # 切九轴
        show("att 9", send(ser, "att 9", 1.2))
        after = send(ser, "att", 0.8)
        show("att（切九轴后）", after)

        if "磁力计 不可用" in after:
            print("[ERR] 磁力计不可用，标定无从谈起，先看 att 9 的探测返回码")
            return 2

        if MODE == "check":
            return 0

        # 启动采集
        show("att magcal", send(ser, "att magcal", 0.8))

        # 分段采集，每段打印一次进度，让操作者知道还在跑
        print("---- 采集 %.0f 秒：请把车原地水平转两整圈，再前后左右各倾斜一次 ----" % SECONDS)
        t0 = time.time()
        last_print = 0.0
        while True:
            elapsed = time.time() - t0
            if elapsed >= SECONDS:
                break
            if elapsed - last_print >= 2.0:
                last_print = elapsed
                text = send(ser, "att", 0.25)
                m = re.search(r"标定\s+采集中\s+(\d+)%", text)
                field = re.search(r"磁场\s+X=\s*(-?[\d.]+)\s+Y=\s*(-?[\d.]+)\s+Z=\s*(-?[\d.]+)", text)
                prog = (m.group(1) + "%") if m else "??"
                if field:
                    print("  [%5.1fs] 进度 %-4s 磁场 X=%s Y=%s Z=%s"
                          % (elapsed, prog, field.group(1), field.group(2), field.group(3)))
                else:
                    print("  [%5.1fs] 进度 %s" % (elapsed, prog))
            time.sleep(0.2)

        # 结算
        result = send(ser, "att magcal stop", 1.5)
        show("att magcal stop（结算）", result)
        show("att（结算后）", send(ser, "att", 0.8))

        ok = ("已应用" in result)
        if ok:
            print("---- 落盘：发 param save ----")
            show("param save", send(ser, "param save", 1.5))
            show("att（落盘后）", send(ser, "att", 0.8))

        print("---- 结论 ----")
        if ok:
            print("  标定成功并已应用，掉电前记得 param save")
        else:
            print("  结算结果无效：车体转动幅度不够，跨度不足")
            print("  请把车水平转满两整圈，每个方向都转过再重试")
        return 0 if ok else 3
    finally:
        ser.close()


if __name__ == "__main__":
    sys.exit(main())
