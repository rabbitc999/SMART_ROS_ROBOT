#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
轮距（CHASSIS_WHEEL_BASE_M）标定脚本（STM32F4_C30D）

用法：
  python Project/CMake/wheelbase_probe.py COM7              # 原地转两圈，默认 0.6 rad/s
  python Project/CMake/wheelbase_probe.py COM7 3.0          # 转 3 圈
  python Project/CMake/wheelbase_probe.py COM7 2 0.4        # 转 2 圈，角速度 0.4 rad/s

原理（为什么不用 motor 打印的「航向」）：
  motor 里的 航向 = odomYaw，是设备内部按 L=CHASSIS_WHEEL_BASE_M 积分出来的：
      odomYaw = Σ (vR - vL) / L_assume * dt
  拿它当参考去验证 L，等于用 L 验证 L，是循环论证。
  必须用 IMU（att 的 Yaw）作为独立的角度真值：

      ω_reported = (vR - vL) / L_assume
      ω_real     = (vR - vL) / L_real
      =>  L_real = L_assume * ω_reported / ω_real
                 = L_assume * ΔodomYaw / Δθ_IMU

  好处是分子用设备内部 20 ms 精确积分的 odomYaw，不受串口采样率影响；
  分母用 IMU 积分角度，完全独立于轮径和轮距。

前置条件（顺序不能反）：
  1) 先标轮径！轮速绝对值 ∝ 1/每米计数，轮径错了 vR-vL 也是错的，
     算出来的 L 会跟着错同样比例。
  2) 烧录后先 param default + param save，让新的每米计数生效。
  3) 车放在平整地面，周围留出转圈空间，安全闸打开、急停未锁存。

退出码：0 成功，1 串口打不开，2 IMU 不可用，3 转动角度太小（没转起来）
"""

import math
import re
import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM7"
BAUD = 115200

TURNS = float(sys.argv[2]) if len(sys.argv) > 2 else 2.0
RATE = float(sys.argv[3]) if len(sys.argv) > 3 else 0.6

L_ASSUME = 0.170          # 当前固件里的 CHASSIS_WHEEL_BASE_M，改固件后同步改这里
SAMPLE_DT = 0.2
SETTLE_S = 0.8


def read_for(ser, duration):
    deadline = time.time() + duration
    data = b""
    while time.time() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            data += chunk
    return data


def send(ser, cmd, wait=0.5):
    ser.reset_input_buffer()
    ser.write((cmd + "\r\n").encode("ascii"))
    ser.flush()
    return read_for(ser, wait).decode("gbk", "replace")


def open_port():
    ser = serial.Serial(PORT, BAUD, timeout=0.1)
    ser.rts = False
    ser.dtr = False
    time.sleep(0.3)
    ser.dtr = True
    time.sleep(0.08)
    ser.dtr = False
    time.sleep(0.9)
    ser.reset_input_buffer()
    return ser


RE_YAW = re.compile(r"Yaw=\s*(-?\d+\.\d+)")
RE_ODOMYAW = re.compile(r"航向\s*(-?\d+\.\d+)\s*rad")
RE_WHEEL = re.compile(r"轮速\s*左=\s*(-?\d+\.\d+)\s*右=\s*(-?\d+\.\d+)")


def read_yaw_deg(ser):
    m = RE_YAW.search(send(ser, "att", 0.3))
    return float(m.group(1)) if m else None


def read_odom_yaw_rad(ser):
    m = RE_ODOMYAW.search(send(ser, "motor", 0.3))
    return float(m.group(1)) if m else None


def unwrap(prev, cur):
    """把 att 的 ±180 折返展开成连续角度"""
    d = cur - prev
    while d > 180.0:
        d -= 360.0
    while d < -180.0:
        d += 360.0
    return d


def main():
    try:
        ser = open_port()
    except Exception as exc:                        # noqa: BLE001
        print("[ERR] 打不开 %s：%s" % (PORT, exc))
        return 1

    try:
        pong = send(ser, "ping")
        if "pong" not in pong:
            print("[WARN] ping 没有回应，继续尝试：%r" % pong.strip()[:60])

        # ---- 前置检查：IMU 与底盘状态 ----
        att = send(ser, "att", 0.8)
        if "磁力计" in att:
            print("IMU 状态：%s" % att.split("\n")[0].strip())
        if "Yaw=" not in att:
            print("[ERR] 读不到 IMU 的 Yaw，无法做独立角度参考。先排查 att")
            return 2

        mot = send(ser, "motor", 0.6)
        for line in mot.replace("\r\n", "\n").split("\n"):
            if line.strip():
                print("  " + line.strip())
        if "使能=OFF" in mot:
            print("[ERR] 安全闸未开放（使能=OFF），电机不会转")
            return 2

        target_deg = TURNS * 360.0
        print()
        print("---- 开始：请求原地转 %.0f 度（%.1f 圈），角速度 %.2f rad/s ----"
              % (target_deg, TURNS, RATE))
        print("     当前假定轮距 L = %.4f m，转完会给出实测值" % L_ASSUME)

        odom_start = read_odom_yaw_rad(ser)
        yaw_prev = read_yaw_deg(ser)
        if odom_start is None or yaw_prev is None:
            print("[ERR] 起始读数解析失败")
            return 1

        send(ser, "motor 0 %.3f" % RATE, 0.4)
        time.sleep(SETTLE_S)          # 让速度环进入稳态，丢掉起步段

        # 稳态后重新取基准，避免把起步瞬态算进去
        odom_start = read_odom_yaw_rad(ser)
        yaw_prev = read_yaw_deg(ser)
        yaw_total = 0.0
        t0 = time.time()

        max_seconds = TURNS * 2.0 * math.pi / RATE * 1.6 + 5.0
        while abs(yaw_total) < target_deg:
            time.sleep(SAMPLE_DT)
            cur = read_yaw_deg(ser)
            if cur is None:
                continue
            d = unwrap(yaw_prev, cur)
            yaw_total += d
            yaw_prev = cur
            print("  [%5.1fs] IMU 累计 %+8.2f°  (目标 %+.0f°)" % (time.time() - t0, yaw_total, target_deg))
            if time.time() - t0 > max_seconds:
                print("  [WARN] 超时，按当前角度结算")
                break

        send(ser, "motor 0 0", 0.5)
        time.sleep(0.4)

        odom_end = read_odom_yaw_rad(ser)
        if odom_end is None:
            print("[ERR] 结束读数解析失败")
            return 1

        d_odom_deg = math.degrees(odom_end - odom_start)
        d_imu_deg = yaw_total

        print()
        print("---- 结果 ----")
        print("  IMU 实测转角      Δθ_IMU  = %+9.2f 度（真值）" % d_imu_deg)
        print("  固件报告转角      ΔodomYaw= %+9.2f 度（按 L=%.4f 积分）" % (d_odom_deg, L_ASSUME))

        if abs(d_imu_deg) < 45.0:
            print("  [ERR] 转过的角度太小（<45 度），车可能没转起来，无法标定")
            return 3

        ratio = d_odom_deg / d_imu_deg
        l_real = L_ASSUME * ratio
        print("  比值              %.4f" % ratio)
        print()
        print("  实测轮距  L_real = L_assume x ΔodomYaw / Δθ_IMU")
        print("                   = %.4f x %.4f = %.4f m  (%.1f mm)"
              % (L_ASSUME, ratio, l_real, l_real * 1000.0))
        print("  相对当前值        %+.2f%%" % ((ratio - 1.0) * 100.0))

        print()
        print("---- 怎么用 ----")
        print("  1) 改 bsp_chassis.h:  #define CHASSIS_WHEEL_BASE_M  %.4ff" % l_real)
        print("  2) 重编译 + 烧录，再跑一次本脚本，比值应接近 1.000")
        print("  3) 轮距不进参数区，是编译期常量，所以必须改代码重烧")

        if abs(ratio - 1.0) < 0.02:
            print()
            print("  当前值已经很准（偏差 <2%），可以不改。")
        return 0
    finally:
        ser.close()


if __name__ == "__main__":
    sys.exit(main())
