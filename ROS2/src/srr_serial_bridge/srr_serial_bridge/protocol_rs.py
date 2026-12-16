"""通过 ctypes 调用 Rust `srr_protocol` cdylib 的协议后端。

动态库搜索顺序：
1. 环境变量 SRR_PROTOCOL_LIB
2. 本包目录（部署时把 libsrr_protocol.so / srr_protocol.dll 拷进来）
3. 同工作空间 `ROS2/src/srr_protocol_rs/target/release` 和 `target/debug`

找不到库或 ABI 版本不符时抛 ImportError，由 protocol.py 回退到纯 Python 实现。
"""

from __future__ import annotations

import ctypes
import math
import os
import struct
import sys
from pathlib import Path

from . import protocol_py as _py
from .protocol_py import (
    ARM_ERROR_BASE, ARM_ERROR_LAST, CMD_ARM_HOME, CMD_ARM_MOVE, CMD_DIAGNOSTIC,
    CMD_ESTOP, CMD_GRIPPER, CMD_PERIPHERAL, CMD_PING, CMD_QUERY_STATE,
    CMD_RESET_ODOM, CMD_SET_BROADCAST, CMD_SET_TIME, CMD_SET_VELOCITY,
    CMD_STATE_AUTO, CMD_STATE_BROADCAST, CMD_WRIST, CRC_LEN, ERROR_CODES,
    FUNC_DATA, FUNC_ERROR, FUNC_OK, HEADER, HEADER_LEN, MAX_ANGULAR_RPS,
    MAX_LINEAR_MPS, MAX_PAYLOAD, TAIL, TAIL_LEN, ChassisDiagnostic,
    ChassisState, HexFrame, build_arm_cmd, build_broadcast_cmd,
    build_gripper_cmd, build_peripheral_cmd, build_wrist_cmd, error_text, now_ms,
)

CAP = 64
_OUT_CAP = 256


class _CSrrFrame(ctypes.Structure):
    _fields_ = [
        ("command_id", ctypes.c_uint8),
        ("func_id", ctypes.c_uint8),
        ("crc_ok", ctypes.c_uint8),
        ("reserved", ctypes.c_uint8),
        ("payload_len", ctypes.c_uint16),
        ("reserved2", ctypes.c_uint16),
        ("timestamp_ms", ctypes.c_uint64),
        ("payload", ctypes.c_uint8 * CAP),
    ]


class _CSrrState(ctypes.Structure):
    _fields_ = [
        ("system_clock_khz", ctypes.c_uint32),
        ("ultrasound_front", ctypes.c_uint16),
        ("ultrasound_back", ctypes.c_uint16),
        ("battery_mv", ctypes.c_uint16),
        ("runtime_ms", ctypes.c_uint16),
        ("reserved", ctypes.c_uint32),
        ("odom_x", ctypes.c_double),
        ("odom_y", ctypes.c_double),
        ("odom_yaw", ctypes.c_double),
        ("linear_mps", ctypes.c_float),
        ("angular_rps", ctypes.c_float),
        ("wheel_left_mps", ctypes.c_float),
        ("wheel_right_mps", ctypes.c_float),
        ("imu_yaw_deg", ctypes.c_float),
        ("imu_roll_deg", ctypes.c_float),
        ("imu_pitch_deg", ctypes.c_float),
    ]


class _CSrrDiagnostic(ctypes.Structure):
    _fields_ = [
        ("flags", ctypes.c_uint32),
        ("estop_count", ctypes.c_uint32),
        ("watchdog_count", ctypes.c_uint32),
        ("guard_ms", ctypes.c_uint16),
        ("silent_ms", ctypes.c_uint16),
        ("broadcast_ms", ctypes.c_uint16),
        ("estop_hold_ms", ctypes.c_uint16),
    ]


def _library_names() -> list[str]:
    if sys.platform.startswith("win"):
        return ["srr_protocol.dll"]
    if sys.platform == "darwin":
        return ["libsrr_protocol.dylib"]
    return ["libsrr_protocol.so"]


def _find_library() -> Path:
    override = os.environ.get("SRR_PROTOCOL_LIB")
    if override:
        path = Path(override)
        if not path.is_file():
            raise ImportError("SRR_PROTOCOL_LIB 指向的文件不存在: %s" % path)
        return path
    here = Path(__file__).resolve().parent
    crate = here.parent.parent / "srr_protocol_rs"
    roots = [here, crate / "target" / "release", crate / "target" / "debug"]
    for root in roots:
        for name in _library_names():
            candidate = root / name
            if candidate.is_file():
                return candidate
    raise ImportError("找不到 Rust 协议动态库，请先在 srr_protocol_rs 下 cargo build --release")


_LIB_PATH = _find_library()
_LIB = ctypes.CDLL(str(_LIB_PATH))

_LIB.srr_abi_version.restype = ctypes.c_uint32
if _LIB.srr_abi_version() != 1:
    raise ImportError("srr_protocol ABI 版本不匹配")

_LIB.srr_crc32.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
_LIB.srr_crc32.restype = ctypes.c_uint32
_LIB.srr_build_frame.argtypes = [
    ctypes.c_uint8, ctypes.c_uint8, ctypes.c_void_p, ctypes.c_size_t,
    ctypes.c_uint64, ctypes.c_void_p, ctypes.c_size_t,
]
_LIB.srr_build_frame.restype = ctypes.c_ssize_t
_LIB.srr_decode_state.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(_CSrrState)]
_LIB.srr_decode_state.restype = ctypes.c_int32
_LIB.srr_decode_diagnostic.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(_CSrrDiagnostic)]
_LIB.srr_decode_diagnostic.restype = ctypes.c_int32
_LIB.srr_decoder_new.argtypes = [ctypes.c_size_t, ctypes.c_uint8]
_LIB.srr_decoder_new.restype = ctypes.c_void_p
_LIB.srr_decoder_free.argtypes = [ctypes.c_void_p]
_LIB.srr_decoder_free.restype = None
_LIB.srr_decoder_feed.argtypes = [
    ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t,
    ctypes.POINTER(_CSrrFrame), ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t),
]
_LIB.srr_decoder_feed.restype = ctypes.c_int32

LIB_PATH = str(_LIB_PATH)


def _byte_array(data: bytes):
    return (ctypes.c_uint8 * len(data)).from_buffer_copy(data) if data else None


def crc32(data: bytes) -> int:
    arr = _byte_array(data)
    if arr is None:
        arr = (ctypes.c_uint8 * 0)()
    return int(_LIB.srr_crc32(arr, len(data)))


def build_frame(command_id: int, func_id: int = FUNC_OK, payload: bytes = b"",
                timestamp_ms: int | None = None) -> bytes:
    stamp = now_ms() if timestamp_ms is None else int(timestamp_ms)
    out = (ctypes.c_uint8 * (HEADER_LEN + len(payload) + CRC_LEN + TAIL_LEN + 8))()
    payload_arr = _byte_array(payload)
    written = _LIB.srr_build_frame(command_id, func_id, payload_arr, len(payload),
                                   stamp & 0xFFFFFFFFFFFFFFFF, out, len(out))
    if written < 0:
        raise ValueError("Rust build_frame 失败: %d" % written)
    return bytes(out[:written])


def decode_state(payload: bytes) -> ChassisState:
    state = _CSrrState()
    arr = _byte_array(payload)
    rc = _LIB.srr_decode_state(arr, len(payload), ctypes.byref(state))
    if rc != 0:
        raise ValueError("Rust decode_state 失败: %d" % rc)
    return ChassisState(
        ultrasound_front=state.ultrasound_front,
        ultrasound_back=state.ultrasound_back,
        battery_mv=state.battery_mv,
        system_clock_khz=state.system_clock_khz,
        runtime_ms=state.runtime_ms,
        odom_x=state.odom_x, odom_y=state.odom_y, odom_yaw=state.odom_yaw,
        linear_mps=state.linear_mps, angular_rps=state.angular_rps,
        wheel_left_mps=state.wheel_left_mps, wheel_right_mps=state.wheel_right_mps,
        imu_yaw_deg=state.imu_yaw_deg, imu_roll_deg=state.imu_roll_deg,
        imu_pitch_deg=state.imu_pitch_deg,
    )


def decode_diagnostic(payload: bytes) -> ChassisDiagnostic:
    diag = _CSrrDiagnostic()
    arr = _byte_array(payload)
    rc = _LIB.srr_decode_diagnostic(arr, len(payload), ctypes.byref(diag))
    if rc != 0:
        raise ValueError("Rust decode_diagnostic 失败: %d" % rc)
    return ChassisDiagnostic(
        flags=diag.flags, estop_count=diag.estop_count,
        watchdog_count=diag.watchdog_count, guard_ms=diag.guard_ms,
        silent_ms=diag.silent_ms, broadcast_ms=diag.broadcast_ms,
        estop_hold_ms=diag.estop_hold_ms,
    )


def build_velocity_cmd(line_mps: float, angular_rps: float, clamp: bool = True) -> bytes:
    if not math.isfinite(line_mps) or not math.isfinite(angular_rps):
        raise ValueError("速度指令不能是 NaN/Inf")
    if clamp:
        line_mps = max(-MAX_LINEAR_MPS, min(MAX_LINEAR_MPS, line_mps))
        angular_rps = max(-MAX_ANGULAR_RPS, min(MAX_ANGULAR_RPS, angular_rps))
    return struct.pack(">ff", line_mps, angular_rps)


class HexStreamDecoder:
    """Rust 解码器的 ctypes 包装，API 与纯 Python 版一致。"""

    def __init__(self, max_payload: int = CAP, strict_crc: bool = False):
        self._ptr = _LIB.srr_decoder_new(min(max_payload, CAP), 1 if strict_crc else 0)
        if not self._ptr:
            raise RuntimeError("Rust srr_decoder_new 返回空指针")
        self.frames = 0
        self.crc_errors = 0
        self.resyncs = 0

    def feed(self, data: bytes) -> list[HexFrame]:
        out = (_CSrrFrame * _OUT_CAP)()
        count = ctypes.c_size_t(0)
        arr = _byte_array(data)
        rc = _LIB.srr_decoder_feed(self._ptr, arr, len(data), out, _OUT_CAP, ctypes.byref(count))
        if rc != 0:
            raise RuntimeError("Rust srr_decoder_feed 失败: %d" % rc)
        frames = []
        for i in range(count.value):
            item = out[i]
            frames.append(HexFrame(
                command_id=item.command_id,
                func_id=item.func_id,
                payload=bytes(item.payload[:item.payload_len]),
                timestamp_ms=item.timestamp_ms,
                crc_ok=bool(item.crc_ok),
            ))
        return frames

    def reset(self) -> None:
        # Rust 侧没有单独 reset；释放后重建即可
        _LIB.srr_decoder_free(self._ptr)
        self._ptr = _LIB.srr_decoder_new(CAP, 0)

    def __del__(self):
        ptr = getattr(self, "_ptr", None)
        if ptr:
            _LIB.srr_decoder_free(ptr)
            self._ptr = None


__all__ = _py.__all__
