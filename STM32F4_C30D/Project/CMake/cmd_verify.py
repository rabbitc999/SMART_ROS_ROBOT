#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Command 中间件端到端验证脚本（STM32F4_C30D）

覆盖两条链路：
  1) 字符串命令：uart 回调 -> C++ StringParser -> cmd_user_string 命令表
  2) HEX 命令 ：uart 回调 -> C++ HexParser   -> cmd_user_hex 命令表

用法：
  python Project/cmd_verify.py COM8
  python Project/cmd_verify.py COM8 115200
"""

import sys
import struct
import time

import serial

PORT = sys.argv[1] if len(sys.argv) > 1 else "COM8"
BAUD = int(sys.argv[2]) if len(sys.argv) > 2 else 115200

results = []


def crc32(data: bytes) -> int:
    """与固件 Command::HexParser::crc32 完全一致（zlib 多项式 0xEDB88320）"""
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xEDB88320 & (0 - (crc & 1)))
    return crc ^ 0xFFFFFFFF


def build_frame(cmd: int, func: int, payload: bytes = b"", timestamp: int = 0,
                bad_crc: bool = False) -> bytes:
    body = bytes([cmd, func]) + len(payload).to_bytes(2, "big") \
        + timestamp.to_bytes(8, "big") + payload
    crc = crc32(body)
    if bad_crc:
        crc ^= 0x00000001
    return b"\x55\xAA" + body + crc.to_bytes(4, "big") + b"\xFF\xFE"


def read_for(ser: serial.Serial, duration: float) -> bytes:
    deadline = time.time() + duration
    data = b""
    while time.time() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            data += chunk
    return data


def check(name: str, ok: bool, detail: str) -> None:
    results.append((name, ok, detail))
    print(("[PASS] " if ok else "[FAIL] ") + name + "  " + detail)


def send_text(ser: serial.Serial, cmd: str, wait: float = 0.6) -> bytes:
    ser.reset_input_buffer()
    ser.write((cmd + "\r\n").encode("ascii"))
    ser.flush()
    return read_for(ser, wait)


def main() -> int:
    print("port=%s baud=%d" % (PORT, BAUD))
    ser = serial.Serial(PORT, BAUD, timeout=0.1)
    # COM7(USB1) 有 DTR/RTS 一键下载电路：打开串口时若 RTS 被断言会拉高 BOOT0，
    # 配合 DTR 的复位脉冲会让 MCU 进入系统 bootloader（PC 跑到 0x1FFFxxxx）而没响应。
    # 因此打开后立刻把两路都释放，保证 BOOT0 = 低。
    ser.rts = False
    ser.dtr = False
    time.sleep(0.3)
    ser.reset_input_buffer()

    # ---------- 字符串命令 ----------
    out = send_text(ser, "ping")
    check("string: ping -> pong", b"pong" in out, out.decode("gbk", "replace").strip()[:60])

    out = send_text(ser, "ver")
    check("string: ver", b"STM32F407VET6" in out, out.decode("gbk", "replace").strip()[:80])

    out = send_text(ser, "us")
    ok = b"front:" in out and b"back" in out
    check("string: us", ok, out.decode("gbk", "replace").replace("\r\n", " | ").strip()[:80])

    out = send_text(ser, "stat")
    check("string: stat", b"tick:" in out and b"rx:" in out,
          out.decode("gbk", "replace").replace("\r\n", " | ").strip()[:100])

    out = send_text(ser, "help", 0.8)
    check("string: help", b"ping" in out and b"list" in out,
          "%d bytes" % len(out))

    out = send_text(ser, "led 1")
    check("string: led 1", b"LED" in out, out.decode("gbk", "replace").strip()[:60])

    out = send_text(ser, "nosuchcmd", 0.8)
    check("string: unknown cmd has response", len(out) > 0,
          out.decode("gbk", "replace").replace("\r\n", " | ").strip()[:80])

    # ---------- HEX 命令 ----------
    ser.reset_input_buffer()
    ser.write(build_frame(0x01, 0x00, b"", 0))
    ser.flush()
    out = read_for(ser, 0.8)
    ok = len(out) >= 20 and out[0] == 0x55 and out[1] == 0xAA and out[2] == 0x01
    ok = ok and out[3] == 0x00 and out[-2:] == b"\xFF\xFE"
    check("hex: 0x01 ping", ok, out.hex(" "))

    ser.reset_input_buffer()
    ser.write(build_frame(0x03, 0x00, b"", 0))
    ser.flush()
    out = read_for(ser, 0.8)
    ok = len(out) >= 32 and out[0] == 0x55 and out[1] == 0xAA and out[2] == 0x03
    detail = out.hex(" ")
    if ok:
        length = int.from_bytes(out[4:6], "big")
        payload = out[14:14 + length]
        crc_ok = False
        if len(out) >= 20 + length:
            calc = crc32(out[2:14 + length])
            recv = int.from_bytes(out[14 + length:18 + length], "big")
            crc_ok = calc == recv
        # 2026-11-29：状态帧由 12 字节扩到 52（追加 odom + 姿态），旧断言会直接失败
        ok = length == 52 and crc_ok
        if length >= 52:
            # 固件 CMD_HexWriteXxx 在 STM32（小端）上按大端写，即网络字节序；
            # 浮点是 IEEE754 单精度，用 >f 解
            front = int.from_bytes(payload[0:2], "big")
            back = int.from_bytes(payload[2:4], "big")
            mv = int.from_bytes(payload[4:6], "big")
            khz = int.from_bytes(payload[6:10], "big")
            tick = int.from_bytes(payload[10:12], "big")
            ox, oy, oyaw, lv, av, wl, wr, yaw, roll, pitch = [
                struct.unpack_from(">f", payload, 12 + 4 * i)[0] for i in range(10)]
            detail = ("len=%d crc_ok=%s front=%.1fcm back=%.1fcm bat=%dmV clk=%dkHz tick=%d | "
                      "odom=(%.3f,%.3f,%.3f) v=%.3f w=%.3f wl=%.3f wr=%.3f "
                      "rpy=(%.1f,%.1f,%.1f)") % (
                length, crc_ok, front / 10.0, back / 10.0, mv, khz, tick,
                ox, oy, oyaw, lv, av, wl, wr, yaw, roll, pitch)
    check("hex: 0x03 state frame (52B)", ok, detail)

    # ---------- 0x05 设置速度 + 距离式看门狗 ----------
    # 前置条件：PD3 使能开关必须拨在 ON。0x05 会先查安全闸，闸没开就回 0x04 错误码，
    # 这一节会整段红，但红的原因跟 HEX 协议一点关系都没有。
    #
    # 只发 (0, 0)：切到 HOST 控制源但不下发任何运动，轮子就算没架空也不会动。
    # 注意别在跑这一节之前手敲过 motor 让它跑起来 —— (0, 0) 会立刻把它刹停。
    ser.reset_input_buffer()
    ser.write(build_frame(0x05, 0x00, struct.pack(">ff", 0.0, 0.0), 0))
    ser.flush()
    out = read_for(ser, 0.8)
    ok = len(out) >= 10 and out[0] == 0x55 and out[2] == 0x05 and out[3] == 0x00
    # funcId: 0=OK 1=ERROR 2=DATA。收到 1 说明被拒，把 payload 首字节的错误码翻出来，
    # 否则现场只看到一串 hex，分不清是"被拒"还是"帧没对上"。
    detail = out.hex(" ")
    if len(out) >= 15 and out[3] == 0x01:
        ERR = {0x01: "数据长度错", 0x02: "时间戳无效", 0x03: "未知命令",
               0x04: "安全闸未开放(PD3 拨到 ON 再来)", 0x05: "参数非法(NaN/Inf)"}
        detail += "   <- 被拒: 0x%02X %s" % (out[14], ERR.get(out[14], "?"))
    check("hex: 0x05 accepted", ok, detail)

    out = send_text(ser, "motor", 0.8).decode("gbk", "replace")
    src = [l for l in out.splitlines() if "控制源" in l]
    check("hex: source switched to HOST", "HOST" in out, src[0].strip() if src else out[:80])

    # 目标速度为 0 时看门狗取 2000 ms 上限，等 2.5 s 应触发并切回 LOCAL
    time.sleep(2.5)
    out = send_text(ser, "motor", 0.8).decode("gbk", "replace")
    src = [l for l in out.splitlines() if "控制源" in l]
    check("hex: watchdog fired, back to LOCAL", "LOCAL" in out,
          src[0].strip() if src else out[:80])

    # 宽松模式（默认）：CRC 错但命令仍执行，回 OK 帧
    ser.reset_input_buffer()
    ser.write(build_frame(0x01, 0x00, b"", 0, bad_crc=True))
    ser.flush()
    out = read_for(ser, 0.8)
    ok = len(out) >= 20 and out[0] == 0x55 and out[2] == 0x01 and out[3] == 0x00
    check("hex: bad CRC ignored in loose mode", ok, out.hex(" "))

    # 切到严格模式：同一帧应回错误帧（funcId=0x01，数据首字节 0xFF 校验失败命令）
    out = send_text(ser, "strict 1")
    check("string: strict 1", b"strict" in out or b"HEX" in out,
          out.decode("gbk", "replace").strip()[:60])

    ser.reset_input_buffer()
    ser.write(build_frame(0x01, 0x00, b"", 0, bad_crc=True))
    ser.flush()
    out = read_for(ser, 0.8)
    ok = len(out) >= 20 and out[0] == 0x55 and out[2] == 0x01 and out[3] == 0x01
    detail = out.hex(" ")
    if ok and len(out) >= 35:
        length = int.from_bytes(out[4:6], "big")
        body = out[14:14 + length]
        ok = length == 9 and body[0] == 0xFF
        detail = "len=%d first=0x%02X calc=%d recv=%d" % (
            length, body[0],
            int.from_bytes(body[1:5], "big"), int.from_bytes(body[5:9], "big"))
    check("hex: bad CRC error frame in strict mode", ok, detail)

    # ---------- 0x07 ~ 0x0E ----------
    # 这一组只测"不会让机构动"的路径：清零、读诊断、设广播、以及必须被拒绝的越界参数。
    # 刻意不测 0x07/0x08/0x0A 的成功路径 —— 脚本自己驱动机械臂不合适（臂可能撞到东西），
    # 那几条留给人工按 AGENTS E 组第 6 条验。这里只发逆解必然失败的坐标，
    # Arm_MoveTo 内部是先 Arm_Plan 再下发，算不出来就直接 return，舵机不会动。
    ser.reset_input_buffer()
    ser.write(build_frame(0x0B, 0x00, b"", 0))
    ser.flush()
    out = read_for(ser, 0.6)
    ok = len(out) >= 10 and out[0] == 0x55 and out[2] == 0x0B and out[3] == 0x00
    check("hex: 0x0B odom reset accepted", ok, out.hex(" "))

    # 0x0C 诊断帧：funcId=2(DATA)，20 字节
    ser.reset_input_buffer()
    ser.write(build_frame(0x0C, 0x00, b"", 0))
    ser.flush()
    out = read_for(ser, 0.6)
    ok = len(out) >= 40 and out[0] == 0x55 and out[2] == 0x0C and out[3] == 0x02
    detail = out.hex(" ")
    if ok:
        length = int.from_bytes(out[4:6], "big")
        body = out[14:14 + length]
        if length == 20 and len(body) == 20:
            flags = int.from_bytes(body[0:4], "big")
            estop_n = int.from_bytes(body[4:8], "big")
            wdog_n = int.from_bytes(body[8:12], "big")
            guard = int.from_bytes(body[12:14], "big")
            hold = int.from_bytes(body[18:20], "big")
            detail = "len=20 flags=0x%02X estop=%d wdog=%d guardMs=%d holdMs=%d" % (
                flags, estop_n, wdog_n, guard, hold)
            # 看门狗阈值有 150ms 下限，返回更小说明 GuardMs 没算或字段错位
            ok = guard >= 150
            # 18..19 是急停长按门限（常量 SAFETY_ESTOP_HOLD_MS），顺带校验字段有没有错位：
            # 之前这里报的是"实时踩住进度"，没按急停时恒为 0，既查不出错位也没实际用处。
            if ok and hold != 1500:
                ok = False
                detail += "  <- holdMs 应为 1500（字段错位？）"
        else:
            ok = False
            detail = "len=%d (expect 20)" % length
    check("hex: 0x0C safety frame (20B)", ok, detail)

    # 0x09 越界：>75 必须回 0x05 被拒，不能悄悄夹到 75 就去动爪子
    ser.reset_input_buffer()
    ser.write(build_frame(0x09, 0x00, bytes([200]), 0))
    ser.flush()
    out = read_for(ser, 0.6)
    ok = (len(out) >= 15 and out[2] == 0x09 and out[3] == 0x01
          and out[14] == 0x05)
    check("hex: 0x09 out-of-range rejected", ok, out.hex(" "))

    # 0x07 不可达：必须回 0x10~0x18 的逆解错误码，而不是静默成功
    ser.reset_input_buffer()
    ser.write(build_frame(0x07, 0x00, struct.pack(">ff", 9999.0, 0.0), 0))
    ser.flush()
    out = read_for(ser, 0.6)
    ok = (len(out) >= 15 and out[2] == 0x07 and out[3] == 0x01
          and 0x10 <= out[14] <= 0x18)
    st = ("  status=0x%02X" % out[14]) if len(out) >= 15 else ""
    check("hex: 0x07 unreachable rejected", ok, out.hex(" ") + st)

    # 0x0E 广播周期：50ms 开 -> 应持续收到 0x04 -> 发 0 关 -> 必须彻底停
    ser.reset_input_buffer()
    ser.write(build_frame(0x0E, 0x00, struct.pack(">H", 50), 0))
    ser.flush()
    out = read_for(ser, 0.6)
    ok = b"\x55\xAA\x0E\x00" in out
    check("hex: 0x0E broadcast enabled", ok, out[:32].hex(" "))

    time.sleep(0.6)
    got = read_for(ser, 0.6)
    frames = got.count(b"\x55\xAA\x04\x00")
    # 1.2s / 50ms 理论约 24 帧，取 4 帧作下限（容忍前面 read_for 吃掉的）
    check("hex: 0x04 broadcasting at 50ms", frames >= 4, "frames=%d" % frames)

    # 广播开着的时候，读回来的流里一定混着 0x04 帧，回帧不在偏移 0。
    # 这里必须"在流里找帧头"，不能按 out[2]/out[3] 取固定位置 ——
    # 第一版就是这么写的，结果被前一帧广播的尾巴挡了个正着，误判成失败。
    ser.reset_input_buffer()
    ser.write(build_frame(0x0E, 0x00, struct.pack(">H", 0), 0))
    ser.flush()
    out = read_for(ser, 0.6)
    ok = b"\x55\xAA\x0E\x00" in out
    check("hex: 0x0E broadcast disabled", ok, out[-32:].hex(" "))

    time.sleep(0.3)
    got = read_for(ser, 0.5)
    frames = got.count(b"\x55\xAA\x04\x00")
    check("hex: 0x04 fully stopped", frames == 0, "frames=%d" % frames)

    # 恢复宽松模式，避免影响后续手工调试
    send_text(ser, "strict 0")

    ser.close()

    passed = sum(1 for _, ok, _ in results if ok)
    print("\nRESULT: %d/%d cases passed" % (passed, len(results)))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
