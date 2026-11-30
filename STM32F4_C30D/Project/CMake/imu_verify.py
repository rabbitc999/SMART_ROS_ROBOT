#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""IMU 实测：扫描软件 I2C 总线 + 读 IMU 数据

用法：
  python Project/imu_verify.py            # 默认 COM7 / 115200
  python Project/imu_verify.py COM7
"""

import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM7"
BAUD = int(sys.argv[2]) if len(sys.argv) > 2 else 115200


def read_for(ser, duration):
    end = time.time() + duration
    data = b""
    while time.time() < end:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            data += chunk
    return data


def cmd(ser, text, wait=1.0):
    ser.reset_input_buffer()
    ser.write((text + "\r\n").encode("ascii"))
    ser.flush()
    return read_for(ser, wait)


def main():
    ser = serial.Serial(PORT, BAUD, timeout=0.1)
    ser.rts = False
    ser.dtr = False
    time.sleep(0.3)
    ser.reset_input_buffer()

    out = cmd(ser, "ping", 0.6)
    print("[1] ping -> %r" % out.decode("gbk", "replace").strip())

    print("\n[2] i2c 总线扫描")
    out = cmd(ser, "i2c", 2.5)
    print(out.decode("gbk", "replace").rstrip())

    print("\n[3] imu 单帧")
    out = cmd(ser, "imu", 2.0)
    print(out.decode("gbk", "replace").rstrip())

    print("\n[4] imu 5 帧（每帧间隔 100ms，可抖动板子看数据是否跟随）")
    out = cmd(ser, "imu 5", 3.5)
    print(out.decode("gbk", "replace").rstrip())

    ser.close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
