"""纯 Python 版 HEX 协议实现（Rust 动态库不可用时的回退）。

与 Rust 核心共用同一套 API 和协议常量。注意 CRC32 结尾必须取反，
和下位机 `HexParser::crc32()` 的 `return ~crc` 对齐。
"""

from __future__ import annotations

import math
import struct
import time
from dataclasses import dataclass

HEADER = b"\x55\xAA"
TAIL = b"\xFF\xFE"
HEADER_LEN = 14
CRC_LEN = 4
TAIL_LEN = 2
MAX_PAYLOAD = 512

FUNC_OK = 0
FUNC_ERROR = 1
FUNC_DATA = 2

CMD_PING = 0x01
CMD_SET_TIME = 0x02
CMD_STATE_BROADCAST = 0x03
CMD_STATE_AUTO = 0x04
CMD_SET_VELOCITY = 0x05
CMD_QUERY_STATE = 0x06
CMD_ARM_MOVE = 0x07
CMD_ARM_HOME = 0x08
CMD_GRIPPER = 0x09
CMD_WRIST = 0x0A
CMD_RESET_ODOM = 0x0B
CMD_DIAGNOSTIC = 0x0C
CMD_PERIPHERAL = 0x0D
CMD_SET_BROADCAST = 0x0E
CMD_ESTOP = 0x0F

MAX_LINEAR_MPS = 1.0
MAX_ANGULAR_RPS = 4.0

ERROR_CODES = {
    0x01: "数据长度或 funcId 不匹配",
    0x02: "时间戳无效",
    0x03: "未知命令",
    0x04: "安全闸未开放（PD3 在 OFF 或急停锁存）",
    0x05: "参数非法（NaN / 越界）",
    0xFF: "CRC 校验失败（严格模式）",
}
ARM_ERROR_BASE = 0x10
ARM_ERROR_LAST = 0x18

_FLAG_HW_ENABLE = 1 << 0
_FLAG_ESTOP = 1 << 1
_FLAG_SW_ENABLE = 1 << 2
_FLAG_HOST = 1 << 3
_FLAG_PARAM_VALID = 1 << 4


def crc32(data: bytes) -> int:
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xEDB88320 if crc & 1 else 0)
    return (~crc) & 0xFFFFFFFF


def now_ms() -> int:
    return time.time_ns() // 1_000_000


def build_frame(command_id: int, func_id: int = FUNC_OK, payload: bytes = b"",
                timestamp_ms: int | None = None) -> bytes:
    if not 0 <= command_id <= 0xFF:
        raise ValueError("commandId 超出 1 字节范围")
    if not 0 <= func_id <= 0xFF:
        raise ValueError("funcId 超出 1 字节范围")
    if len(payload) > MAX_PAYLOAD:
        raise ValueError("payload 过长: %d" % len(payload))
    stamp = now_ms() if timestamp_ms is None else int(timestamp_ms)
    stamp &= 0xFFFFFFFFFFFFFFFF
    body = bytes((command_id, func_id)) + struct.pack(">H", len(payload)) + struct.pack(">Q", stamp) + payload
    return HEADER + body + struct.pack(">I", crc32(body)) + TAIL


@dataclass
class HexFrame:
    command_id: int
    func_id: int
    payload: bytes
    timestamp_ms: int
    crc_ok: bool

    def describe(self) -> str:
        if self.func_id == FUNC_ERROR:
            code = self.payload[0] if self.payload else -1
            text = ERROR_CODES.get(code, "机械臂逆解失败" if ARM_ERROR_BASE <= code <= ARM_ERROR_LAST else "未知错误")
            return "cmd=0x%02X ERROR 0x%02X (%s)" % (self.command_id, code, text)
        return "cmd=0x%02X func=%d len=%d" % (self.command_id, self.func_id, len(self.payload))


class HexStreamDecoder:
    def __init__(self, max_payload: int = 64, strict_crc: bool = False):
        if not 0 < max_payload <= MAX_PAYLOAD:
            raise ValueError("max_payload 超出范围")
        self.max_payload = max_payload
        self.strict_crc = strict_crc
        self._buf = bytearray()
        self.frames = 0
        self.crc_errors = 0
        self.resyncs = 0

    def feed(self, data: bytes) -> list[HexFrame]:
        self._buf.extend(data)
        out: list[HexFrame] = []
        while True:
            idx = self._buf.find(HEADER)
            if idx < 0:
                # 保留末尾可能是帧头首字节的 0x55，其余噪声丢弃。
                # 逐字节喂入时若直接 clear，帧头永远凑不齐。
                keep = 1 if self._buf.endswith(HEADER[:1]) else 0
                del self._buf[:len(self._buf) - keep]
                break
            if idx:
                del self._buf[:idx]
                self.resyncs += 1
            if len(self._buf) < HEADER_LEN:
                break
            length = int.from_bytes(self._buf[4:6], "big")
            if length > self.max_payload:
                del self._buf[:1]
                self.resyncs += 1
                continue
            total = HEADER_LEN + length + CRC_LEN + TAIL_LEN
            if len(self._buf) < total:
                break
            raw = bytes(self._buf[:total])
            del self._buf[:total]
            if raw[-TAIL_LEN:] != TAIL:
                self._buf[:0] = raw[1:]
                self.resyncs += 1
                continue
            body = raw[2:HEADER_LEN + length]
            got_crc = int.from_bytes(raw[HEADER_LEN + length:HEADER_LEN + length + CRC_LEN], "big")
            crc_ok = crc32(body) == got_crc
            if not crc_ok:
                self.crc_errors += 1
                if self.strict_crc:
                    continue
            self.frames += 1
            out.append(HexFrame(
                command_id=body[0], func_id=body[1], payload=body[12:],
                timestamp_ms=int.from_bytes(body[4:12], "big"), crc_ok=crc_ok,
            ))
        return out

    def reset(self) -> None:
        self._buf.clear()


@dataclass(frozen=True)
class ChassisState:
    ultrasound_front: int
    ultrasound_back: int
    battery_mv: int
    system_clock_khz: int
    runtime_ms: int
    odom_x: float
    odom_y: float
    odom_yaw: float
    linear_mps: float
    angular_rps: float
    wheel_left_mps: float
    wheel_right_mps: float
    imu_yaw_deg: float
    imu_roll_deg: float
    imu_pitch_deg: float


@dataclass(frozen=True)
class ChassisDiagnostic:
    flags: int
    estop_count: int
    watchdog_count: int
    guard_ms: int
    silent_ms: int
    broadcast_ms: int
    estop_hold_ms: int

    @property
    def hardware_enabled(self) -> bool:
        return bool(self.flags & _FLAG_HW_ENABLE)

    @property
    def estop_latched(self) -> bool:
        return bool(self.flags & _FLAG_ESTOP)

    @property
    def software_enabled(self) -> bool:
        return bool(self.flags & _FLAG_SW_ENABLE)

    @property
    def host_control(self) -> bool:
        return bool(self.flags & _FLAG_HOST)

    @property
    def param_valid(self) -> bool:
        return bool(self.flags & _FLAG_PARAM_VALID)


def _check_finite(values: tuple, names: tuple[str, ...]) -> None:
    for name, value in zip(names, values):
        if not math.isfinite(value):
            raise ValueError("状态帧出现非有限值: %s" % name)


def decode_state(payload: bytes) -> ChassisState:
    if len(payload) < 52:
        raise ValueError("状态帧长度 %d < 52" % len(payload))
    front, back, battery, clock, runtime = struct.unpack_from(">HHHIH", payload, 0)
    names = ("odom_x", "odom_y", "odom_yaw", "linear_mps", "angular_rps",
             "wheel_left_mps", "wheel_right_mps", "imu_yaw", "imu_roll", "imu_pitch")
    values = struct.unpack_from(">10f", payload, 12)
    _check_finite(values, names)
    return ChassisState(
        ultrasound_front=front, ultrasound_back=back, battery_mv=battery,
        system_clock_khz=clock, runtime_ms=runtime,
        odom_x=values[0], odom_y=values[1], odom_yaw=values[2],
        linear_mps=values[3], angular_rps=values[4],
        wheel_left_mps=values[5], wheel_right_mps=values[6],
        imu_yaw_deg=values[7], imu_roll_deg=values[8], imu_pitch_deg=values[9],
    )


def decode_diagnostic(payload: bytes) -> ChassisDiagnostic:
    if len(payload) < 20:
        raise ValueError("诊断帧长度 %d < 20" % len(payload))
    flags, estop, watchdog, guard, silent, broadcast, hold = struct.unpack_from(">IIIHHHH", payload, 0)
    return ChassisDiagnostic(flags, estop, watchdog, guard, silent, broadcast, hold)


def build_velocity_cmd(line_mps: float, angular_rps: float, clamp: bool = True) -> bytes:
    if not math.isfinite(line_mps) or not math.isfinite(angular_rps):
        raise ValueError("速度指令不能是 NaN/Inf")
    if clamp:
        line_mps = max(-MAX_LINEAR_MPS, min(MAX_LINEAR_MPS, line_mps))
        angular_rps = max(-MAX_ANGULAR_RPS, min(MAX_ANGULAR_RPS, angular_rps))
    return struct.pack(">ff", line_mps, angular_rps)


def build_broadcast_cmd(period_ms: int) -> bytes:
    if not 0 <= period_ms <= 0xFFFF:
        raise ValueError("广播周期超出 uint16 范围")
    return struct.pack(">H", period_ms)


def build_arm_cmd(x_mm: float, z_mm: float) -> bytes:
    if not math.isfinite(x_mm) or not math.isfinite(z_mm):
        raise ValueError("机械臂坐标不能是 NaN/Inf")
    return struct.pack(">ff", x_mm, z_mm)


def build_gripper_cmd(percent: int) -> bytes:
    if not 0 <= percent <= 75:
        raise ValueError("夹爪开合范围 0~75，收到 %r" % percent)
    return bytes((percent,))


def build_wrist_cmd(degrees: float) -> bytes:
    if not math.isfinite(degrees):
        raise ValueError("腕部角度不能是 NaN/Inf")
    return struct.pack(">f", degrees)


def build_peripheral_cmd(device: int, p1: int, p2: int, p3: int) -> bytes:
    values = (device, p1, p2, p3)
    if any(not 0 <= v <= 255 for v in values):
        raise ValueError("外设参数必须是 0~255")
    return bytes(values) + b"\x00"


def error_text(code: int) -> str:
    if ARM_ERROR_BASE <= code <= ARM_ERROR_LAST:
        return "机械臂逆解失败"
    return ERROR_CODES.get(code, "未知错误")


__all__ = [
    "HEADER", "TAIL", "HEADER_LEN", "CRC_LEN", "TAIL_LEN", "MAX_PAYLOAD",
    "FUNC_OK", "FUNC_ERROR", "FUNC_DATA",
    "CMD_PING", "CMD_SET_TIME", "CMD_STATE_BROADCAST", "CMD_STATE_AUTO",
    "CMD_SET_VELOCITY", "CMD_QUERY_STATE", "CMD_ARM_MOVE", "CMD_ARM_HOME",
    "CMD_GRIPPER", "CMD_WRIST", "CMD_RESET_ODOM", "CMD_DIAGNOSTIC",
    "CMD_PERIPHERAL", "CMD_SET_BROADCAST", "CMD_ESTOP",
    "MAX_LINEAR_MPS", "MAX_ANGULAR_RPS", "ERROR_CODES",
    "ARM_ERROR_BASE", "ARM_ERROR_LAST",
    "crc32", "now_ms", "build_frame", "HexFrame", "HexStreamDecoder",
    "ChassisState", "ChassisDiagnostic", "decode_state", "decode_diagnostic",
    "build_velocity_cmd", "build_broadcast_cmd", "build_arm_cmd",
    "build_gripper_cmd", "build_wrist_cmd", "build_peripheral_cmd", "error_text",
]
