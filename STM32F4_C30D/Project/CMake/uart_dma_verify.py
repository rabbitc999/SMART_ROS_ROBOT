#!/usr/bin/env python3
"""L150Pro_C30D DMA + FIFO 双中断串口验证脚本（USART3 / 板载第二颗 CH9102F）。

固件侧：User/main.c 的自验证版本会把收到的数据原样回显，并在静默 600ms 后输出
[SUM] count/sum/xor/weighted ...；每秒输出一次 [ALIVE]。
本脚本移除 [ALIVE]/[SUM] 控制行后，对 echo 做逐字节比对，并核对四项校验和。
weighted（位置加权和）专门用来检测字节错位，而不只是内容损坏。

用法：python Project/uart_dma_verify.py [COM8]
"""

import re
import sys
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM8"
BAUD = 115200

# 控制行统一格式：\r\n[ALIVE]...\r\n / \r\n[SUM]...\r\n
CONTROL_LINE = re.compile(rb"\r\n\[(?:ALIVE|SUM)\][^\r\n]*\r\n")
SUM_LINE = re.compile(rb"\[SUM\][^\r\n]*")

CASES = [
    ("SHORT4", 4, 1),
    ("HT200", 200, 2),
    ("TC500", 500, 3),
    ("WRAP1000", 1000, 4),
    ("REPEAT300", 300, 5),
    ("STREAM2048", 2048, 6),
]


def make_data(length, seed):
    """生成确定性数据；排除 CR/LF，避免与控制行分隔混淆。"""
    out = bytearray()
    for i in range(length):
        byte = (i * 73 + seed * 31 + 11) & 0xFF
        if byte in (0x0D, 0x0A):
            byte = 0x5A
        out.append(byte)
    return bytes(out)


def checksum(data):
    xor_value = 0
    weighted = 0
    for index, byte in enumerate(data):
        xor_value ^= byte
        weighted += byte * (index + 1)
    return len(data), sum(data), xor_value, weighted


def drain(ser, seconds):
    deadline = time.time() + seconds
    buffer = bytearray()
    while time.time() < deadline:
        chunk = ser.read(4096)
        if chunk:
            buffer.extend(chunk)
        else:
            time.sleep(0.005)
    return bytes(buffer)


def first_diff(expected, actual):
    limit = min(len(expected), len(actual))
    for i in range(limit):
        if expected[i] != actual[i]:
            return i, expected[i], actual[i]
    if len(expected) != len(actual):
        return limit, None, None
    return None


def main():
    ser = serial.Serial(PORT, BAUD, timeout=0.02)
    # COM8 那颗 CH9102F 未接一键下载电路；显式释放 BOOT0/复位，避免误入系统 bootloader
    ser.rts = False
    ser.dtr = True
    time.sleep(0.2)
    ser.reset_input_buffer()

    boot = drain(ser, 2.0)
    print("BOOT:", repr(boot[:160]))
    if b"[ALIVE]" not in boot:
        print("!! 未收到 [ALIVE]，请检查固件/接线/复位")
        ser.close()
        return 1
    print("固件存活心跳正常\n")

    failures = 0
    for name, length, seed in CASES:
        payload = make_data(length, seed)
        exp_count, exp_sum, exp_xor, exp_weighted = checksum(payload)

        ser.reset_input_buffer()
        ser.write(payload)
        ser.flush()
        raw = drain(ser, 2.0)

        echo = CONTROL_LINE.sub(b"", raw)
        sums = SUM_LINE.findall(raw)

        diff = first_diff(payload, echo)
        echo_ok = (diff is None)
        sum_ok = False
        parsed = None
        if sums:
            text = sums[-1].decode("ascii", "replace")
            values = dict(re.findall(r"(\w+)=(\d+)", text))
            parsed = {
                "count": int(values.get("count", -1)),
                "sum": int(values.get("sum", -1)),
                "xor": int(values.get("xor", -1)),
                "weighted": int(values.get("weighted", -1)),
            }
            sum_ok = (parsed["count"] == exp_count
                      and parsed["sum"] == exp_sum
                      and parsed["xor"] == exp_xor
                      and parsed["weighted"] == exp_weighted)

        status = "OK" if (echo_ok and sum_ok) else "FAIL"
        if status == "FAIL":
            failures += 1
        print(f"[{status}] {name:<12} sent={length} echo={len(echo)} "
              f"sum_count={parsed['count'] if parsed else 'NA'}")
        if diff is not None:
            pos, exp_byte, act_byte = diff
            print(f"        echo mismatch at {pos}: expected={exp_byte} actual={act_byte}")
        if not sum_ok:
            print(f"        checksum expected count={exp_count} sum={exp_sum} "
                  f"xor={exp_xor} weighted={exp_weighted}")
            print(f"        checksum reported {parsed}")
        if sums:
            print("        " + sums[-1].decode("ascii", "replace"))
        print()

    ser.close()
    print(f"RESULT: {len(CASES) - failures}/{len(CASES)} cases passed")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
