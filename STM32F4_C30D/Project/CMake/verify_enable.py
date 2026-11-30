#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
使能开关响应验证（STM32F4_C30D）

轮询 `motor` 命令，记录「使能开关 当前电平」与「切换 N 次」的变化，打印时间差。

用法：
    python verify_enable.py COM7

操作：程序跑起来后，把 PD3 拨到 OFF 停一下，再拨回 ON，重复 2~3 次。

判据：
  - 拨到 OFF 后，应在 100 ms 量级内看到「失能」（失能方向不做二次确认）
  - 拨回 ON 后，应在 200 ms 量级内看到「使能」（使能方向要 2 拍确认）
  - 每完整拨一次（OFF 再 ON），`切换` 计数应 +2；
    如果 +4 甚至更多，说明开关接触不良、换挡抖动被采到了，该换开关或查线

注意：本脚本靠串口轮询，单次 `motor` 往返约 40~50 ms，所以打印出的延迟精度
也就是 ±50 ms 量级，用来判断「是 100 ms 级还是 200 ms 级」够用，
不要拿它去卡毫秒。
"""

import re
import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM7"
BAUD = int(sys.argv[2]) if len(sys.argv) > 2 else 115200
DURATION = float(sys.argv[3]) if len(sys.argv) > 3 else 25.0

RE_LEVEL = re.compile(r"当前电平\s*(使能|失能)")
RE_SWITCH = re.compile(r"切换\s*(\d+)\s*次")
KEY_SWITCH = "切换".encode("gbk")   # 别手写字节，GBK 和 UTF-8 的编码完全不同


def read_state(ser):
    """发一次 motor，返回 (电平字符串, 切换次数) 或 (None, None)"""
    ser.reset_input_buffer()
    ser.write(b"motor\r\n")
    ser.flush()
    deadline = time.time() + 0.25
    buf = b""
    while time.time() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            buf += chunk
            if KEY_SWITCH in buf and b"ms" in buf:
                break
    text = buf.decode("gbk", "replace")
    lv = RE_LEVEL.search(text)
    sw = RE_SWITCH.search(text)
    return (lv.group(1) if lv else None,
            int(sw.group(1)) if sw else None)


def main():
    ser = serial.Serial(PORT, BAUD, timeout=0.05)
    ser.rts = False
    ser.dtr = False
    time.sleep(0.4)

    print("port=%s  baud=%d  采样 %.0f 秒" % (PORT, BAUD, DURATION))
    print("请现在开始拨动 PD3：OFF 停一下 -> 拨回 ON，重复 2~3 次")
    print("-" * 62)

    level, count = read_state(ser)
    if level is None:
        print("读不到 motor 输出，检查端口/固件")
        ser.close()
        return 1

    t0 = time.time()
    last_t = t0
    prev_level, prev_count = level, count
    print("%7.2fs  起始  电平=%-2s  切换=%d" % (0.0, level, count))

    events = []
    while time.time() - t0 < DURATION:
        level, count = read_state(ser)
        now = time.time() - t0
        if level is None:
            continue
        if level != prev_level:
            dt = (now - last_t) * 1000.0
            print("%7.2fs  变化  电平 %s -> %-2s  (距上次事件 %4.0f ms)  切换=%d"
                  % (now, prev_level, level, dt, count))
            events.append(level)
            prev_level = level
            last_t = now
        if count != prev_count:
            if count - prev_count > 1:
                print("%7.2fs  !! 切换计数一次跳了 +%d（%d -> %d），"
                      "开关可能在抖/接触不良" % (now, count - prev_count, prev_count, count))
            prev_count = count

    ser.close()

    print("-" * 62)
    print("电平变化序列: %s" % (" -> ".join(events) if events else "(无)"))
    print("总切换次数: %d" % (prev_count if prev_count is not None else -1))
    print("判据: 每完整拨一次应 +2；次数明显多于拨动次数的 2 倍，说明开关抖动")
    return 0


if __name__ == "__main__":
    sys.exit(main())
