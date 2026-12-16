"""端到端协议自检：拉起 Rust 假固件，用 pyserial 的 socket:// 跑一遍 HEX 流程。

不需要 ROS、不需要 STM32 板卡。运行：
    python -m srr_serial_bridge.protocol_check

它验证的是 Rust C ABI -> ctypes -> 串口字节流 -> Rust 解码器这条完整链路。
"""

from __future__ import annotations

import argparse
import socket
import subprocess
import sys
import time
from pathlib import Path

import serial

from . import protocol as proto


def find_fake_firmware() -> Path:
    override = __import__("os").environ.get("SRR_FAKE_FIRMWARE")
    if override:
        path = Path(override)
        if path.is_file():
            return path
        raise FileNotFoundError(override)
    crate = Path(__file__).resolve().parent.parent.parent / "srr_protocol_rs"
    exe = "srr_fake_firmware.exe" if sys.platform.startswith("win") else "srr_fake_firmware"
    for profile in ("release", "debug"):
        candidate = crate / "target" / profile / exe
        if candidate.is_file():
            return candidate
    raise FileNotFoundError("请先 cargo build --release 生成假固件，或设置 SRR_FAKE_FIRMWARE")


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def read_frames(ser, decoder, seconds: float):
    end = time.monotonic() + seconds
    out = []
    while time.monotonic() < end:
        # socket:// 的 in_waiting 只返回 0/1，不是字节数；有数据时一次多读一点
        if ser.in_waiting:
            chunk = ser.read(4096)
            if chunk:
                out.extend(decoder.feed(bytes(chunk)))
        else:
            time.sleep(0.005)
    return out


def send(ser, command_id: int, payload: bytes = b"", func: int = proto.FUNC_OK):
    ser.write(proto.build_frame(command_id, func, payload))
    ser.flush()


def expect_ok(frames, command_id: int) -> bool:
    return any(f.command_id == command_id and f.func_id == proto.FUNC_OK and f.crc_ok for f in frames)


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="HEX 协议端到端自检（Rust 假固件）")
    parser.add_argument("--port", type=int, default=0, help="TCP 端口，0 = 自动分配")
    args = parser.parse_args(argv)

    port = args.port or free_port()
    firmware = find_fake_firmware()
    proc = subprocess.Popen([str(firmware), "127.0.0.1:%d" % port],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    results = []
    ser = None
    try:
        deadline = time.monotonic() + 5.0
        while True:
            try:
                ser = serial.serial_for_url("socket://127.0.0.1:%d" % port,
                                            baudrate=115200, timeout=0.05)
                break
            except Exception:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)
        decoder = proto.HexStreamDecoder(strict_crc=True)
        time.sleep(0.05)
        decoder.feed(b"")  # 清掉连接瞬间可能挂着的半帧
        print("backend=%s  fake=%s  tcp=127.0.0.1:%d" % (proto.BACKEND, firmware.name, port))

        # 1. ping
        send(ser, proto.CMD_PING)
        frames = read_frames(ser, decoder, 0.5)
        ok = expect_ok(frames, proto.CMD_PING)
        results.append(("ping", ok, "%d frames" % len(frames)))

        # 2. 0x05 速度
        send(ser, proto.CMD_SET_VELOCITY, proto.build_velocity_cmd(0.2, 0.0))
        frames = read_frames(ser, decoder, 0.5)
        ok = expect_ok(frames, proto.CMD_SET_VELOCITY)
        results.append(("0x05 velocity", ok, "%d frames" % len(frames)))

        # 3. 0x0C 诊断
        send(ser, proto.CMD_DIAGNOSTIC)
        frames = read_frames(ser, decoder, 0.5)
        diag_frames = [f for f in frames if f.command_id == proto.CMD_DIAGNOSTIC
                       and f.func_id == proto.FUNC_DATA]
        ok = False
        detail = "len=%d" % len(frames)
        if diag_frames:
            diag = proto.decode_diagnostic(diag_frames[-1].payload)
            ok = diag.guard_ms >= 150 and diag.estop_hold_ms == 1500 and diag.param_valid
            detail = "guard=%dms hold=%dms flags=0x%X" % (
                diag.guard_ms, diag.estop_hold_ms, diag.flags)
        results.append(("0x0C diagnostic", ok, detail))

        # 4. 50 ms 广播 -> 52B 状态帧，里程应在增长
        send(ser, proto.CMD_SET_BROADCAST, proto.build_broadcast_cmd(50))
        frames = read_frames(ser, decoder, 0.5)
        ok = expect_ok(frames, proto.CMD_SET_BROADCAST)
        results.append(("0x0E broadcast on", ok, ""))

        states = [f for f in read_frames(ser, decoder, 1.0)
                  if f.command_id == proto.CMD_STATE_AUTO and f.func_id == proto.FUNC_DATA]
        ok = len(states) >= 5 and all(len(f.payload) == 52 and f.crc_ok for f in states)
        detail = "frames=%d" % len(states)
        if states:
            state = proto.decode_state(states[-1].payload)
            detail += " x=%.3fm v=%.3fm/s" % (state.odom_x, state.linear_mps)
            ok = ok and state.odom_x > 0.01
        results.append(("0x04 broadcast frames", ok, detail))

        # 5. 里程清零
        send(ser, proto.CMD_RESET_ODOM)
        frames = read_frames(ser, decoder, 0.5)
        results.append(("0x0B reset odom", expect_ok(frames, proto.CMD_RESET_ODOM), ""))

        # 6. 关广播后必须彻底停
        send(ser, proto.CMD_SET_BROADCAST, proto.build_broadcast_cmd(0))
        frames = read_frames(ser, decoder, 0.3)
        ok = expect_ok(frames, proto.CMD_SET_BROADCAST)
        results.append(("0x0E broadcast off", ok, ""))
        decoder.feed(b"")
        time.sleep(0.3)
        tail = read_frames(ser, decoder, 0.4)
        leftovers = [f for f in tail if f.command_id == proto.CMD_STATE_AUTO]
        results.append(("0x04 fully stopped", not leftovers, "leftover=%d" % len(leftovers)))

        # 7. 急停
        send(ser, proto.CMD_ESTOP)
        frames = read_frames(ser, decoder, 0.5)
        results.append(("0x0F estop", expect_ok(frames, proto.CMD_ESTOP), ""))
    finally:
        if ser is not None:
            try:
                ser.close()
            except Exception:
                pass
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            proc.kill()

    print("")
    for name, ok, detail in results:
        print("[%s] %-24s %s" % ("PASS" if ok else "FAIL", name, detail))
    passed = sum(1 for _, ok, _ in results if ok)
    print("\nRESULT: %d/%d cases passed" % (passed, len(results)))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
