#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""RC500 手柄探头：周期性读取 pad 命令，统计摇杆通道范围与按键位图。

用法：
    python pad_probe.py COM7 40

窗口内按提示把手柄操作一遍，结束时给出：
  - 每个摇杆通道的最小值 / 最大值 / 是否回到中位
  - 方向推断（哪个方向让数值变大）
  - 整个窗口内出现过的按键位

为什么要这个过程：手册写「0x00 是左/上、0x80 是中位」，但手柄固件版本
可能不同，方向只能靠实测确认。单次读 pad 只能看到瞬时值，看不见行程。
"""

import re
import sys
import time

import serial

CENTER = 128
AXES = ('LX', 'LY', 'RX', 'RY')

KEY_NAMES = {
    0x0001: 'UP', 0x0002: 'DOWN', 0x0004: 'LEFT', 0x0008: 'RIGHT',
    0x0010: 'START', 0x0020: 'SELECT', 0x0040: 'L3', 0x0080: 'R3',
    0x0100: 'LB', 0x0200: 'RB', 0x0400: 'HOME', 0x0800: 'FN',
    0x1000: 'A', 0x2000: 'B', 0x4000: 'X', 0x8000: 'Y',
}

RE_AXIS = re.compile(r'LX=\s*(\d+)\s+LY=\s*(\d+)\s+RX=\s*(\d+)\s+RY=\s*(\d+)')
RE_TRIG = re.compile(r'LT=\s*(\d+)\s+RT=\s*(\d+)')
RE_KEYS = re.compile(r'按键\s+0x([0-9A-Fa-f]{4})')
RE_MODE = re.compile(r'状态=(\S+)')


def main():
    port = sys.argv[1] if len(sys.argv) > 1 else 'COM7'
    window = float(sys.argv[2]) if len(sys.argv) > 2 else 40.0

    ser = serial.Serial(port, 115200, timeout=0.05)
    ser.dtr = False
    ser.rts = False
    time.sleep(0.4)
    ser.reset_input_buffer()

    span = {a: [CENTER, CENTER] for a in AXES}
    trig = {'LT': [0, 0], 'RT': [0, 0]}
    keys_seen = {}          # bit -> 首次出现的时间偏移
    modes = {}
    samples = 0
    buf = ''
    t0 = time.time()

    print('端口 %s，采样窗口 %.0f 秒。' % (port, window))
    print('请在窗口内依次操作：左摇杆 前 -> 后 -> 左 -> 右；右摇杆 左 -> 右；')
    print('然后按一遍 A / B / X / Y / SELECT / START / LB / RB / 十字键。')
    print('-' * 62)

    while time.time() - t0 < window:
        ser.write(b'pad\r\n')
        deadline = time.time() + 0.25
        chunk = ''
        while time.time() < deadline:
            chunk += ser.read(4096).decode('gbk', errors='replace')
        buf = chunk

        m = RE_KEYS.search(buf)
        if not m:
            continue
        samples += 1
        elapsed = time.time() - t0

        am = RE_AXIS.search(buf)
        if am:
            for i, name in enumerate(AXES):
                v = int(am.group(i + 1))
                if v < span[name][0]:
                    span[name][0] = v
                if v > span[name][1]:
                    span[name][1] = v

        tm = RE_TRIG.search(buf)
        if tm:
            for i, name in enumerate(('LT', 'RT')):
                v = int(tm.group(i + 1))
                if v < trig[name][0]:
                    trig[name][0] = v
                if v > trig[name][1]:
                    trig[name][1] = v

        kv = int(m.group(1), 16)
        for bit, name in KEY_NAMES.items():
            if (kv & bit) and (bit not in keys_seen):
                keys_seen[bit] = elapsed

        mm = RE_MODE.search(buf)
        if mm:
            modes[mm.group(1)] = modes.get(mm.group(1), 0) + 1

    ser.close()

    print()
    print('采样 %d 次，用时 %.1f 秒' % (samples, time.time() - t0))
    print()
    print('摇杆通道      最小   最大   行程   说明')
    print('-' * 62)
    for name in AXES:
        lo, hi = span[name]
        print('  %-4s        %4d  %4d   %4d   %s' % (name, lo, hi, hi - lo, note_for(name, lo, hi)))

    print()
    print('扳机          最小   最大')
    print('-' * 62)
    for name in ('LT', 'RT'):
        lo, hi = trig[name]
        print('  %-4s        %4d  %4d' % (name, lo, hi))

    print()
    if keys_seen:
        print('窗口内按下过的按键（按出现顺序）：')
        for bit, t in sorted(keys_seen.items(), key=lambda kv: kv[1]):
            print('  0x%04X  %-7s  第 %.1f 秒' % (bit, KEY_NAMES[bit], t))
        missing = [n for b, n in KEY_NAMES.items() if b not in keys_seen]
        if missing:
            print('  未出现：%s' % (' '.join(missing)))
    else:
        print('窗口内没有检测到任何按键按下。')

    if modes:
        print()
        print('出现过的遥控状态：%s' % ', '.join('%s(%d)' % (k, v) for k, v in modes.items()))

    print()
    print('-' * 62)
    print('判定：摇杆能在中位两侧都拉开行程，说明通道正常；')
    print('      若某轴只有一侧变化，检查是否只往一个方向推过，或该轴损坏。')


def note_for(name, lo, hi):
    if (hi - lo) < 40:
        return '行程偏小，可能没推到位'
    down = lo < (CENTER - 25)
    up = hi > (CENTER + 25)
    if name in ('LY', 'RY'):
        side = []
        if down:
            side.append('推到上方时数值变小')
        if up:
            side.append('推到下方时数值变大')
    else:
        side = []
        if down:
            side.append('推到左侧时数值变小')
        if up:
            side.append('推到右侧时数值变大')
    return ' / '.join(side) if side else '未见明显偏转'


if __name__ == '__main__':
    main()
