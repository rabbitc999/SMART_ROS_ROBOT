"""协议层回归：Rust 后端与 Python 回退后端跑同一组断言。

不需要 ROS、串口或实车；在功能包目录下运行：
    python -m unittest discover -s test -v
"""

from __future__ import annotations

import struct
import unittest

from srr_serial_bridge import protocol, protocol_py


def make_state_payload() -> bytes:
    payload = bytearray(52)
    payload[0:2] = struct.pack(">H", 120)
    payload[4:6] = struct.pack(">H", 11500)
    payload[6:10] = struct.pack(">I", 168000)
    values = [1.5, -2.5, 0.75, 0.2, -0.4, 0.21, 0.19, 91.0, 1.0, -2.0]
    for i, value in enumerate(values):
        payload[12 + 4 * i:16 + 4 * i] = struct.pack(">f", value)
    return bytes(payload)


def make_diag_payload() -> bytes:
    return struct.pack(">IIIHHHH", 0x15, 0, 3, 700, 0, 50, 1500)


class ProtocolTests(unittest.TestCase):
    """对 protocol.py 实际选中的后端跑一遍。"""

    def test_crc32_known_vector(self):
        self.assertEqual(protocol.crc32(b"123456789"), 0xCBF43926)
        self.assertEqual(protocol.crc32(b""), 0)

    def test_frame_layout_and_roundtrip(self):
        frame = protocol.build_frame(protocol.CMD_PING, protocol.FUNC_OK,
                                     b"\x01\x02", 0x0102030405060708)
        self.assertEqual(frame[:2], b"\x55\xAA")
        self.assertEqual(frame[-2:], b"\xFF\xFE")
        self.assertEqual(frame[2:6], bytes([0x01, 0x00, 0x00, 0x02]))
        self.assertEqual(frame[6:14], (0x0102030405060708).to_bytes(8, "big"))
        decoder = protocol.HexStreamDecoder(strict_crc=True)
        frames = decoder.feed(b"noise" + frame[:8] + frame[8:])
        self.assertEqual(len(frames), 1)
        self.assertEqual(frames[0].payload, b"\x01\x02")
        self.assertTrue(frames[0].crc_ok)

    def test_frame_fed_byte_by_byte(self):
        frame = protocol.build_frame(protocol.CMD_PING, protocol.FUNC_OK, b"\xAA\x55", 7)
        decoder = protocol.HexStreamDecoder(strict_crc=True)
        out = []
        for byte in frame:
            out.extend(decoder.feed(bytes([byte])))
        self.assertEqual(len(out), 1)
        self.assertEqual(out[0].payload, b"\xAA\x55")

    def test_bad_crc_rejected_in_strict_mode(self):
        frame = bytearray(protocol.build_frame(0x01, 0, b"", 1))
        frame[14] ^= 0xFF
        decoder = protocol.HexStreamDecoder(strict_crc=True)
        self.assertEqual(decoder.feed(bytes(frame)), [])
        loose = protocol.HexStreamDecoder(strict_crc=False)
        frames = loose.feed(bytes(frame))
        self.assertEqual(len(frames), 1)
        self.assertFalse(frames[0].crc_ok)

    def test_decode_state(self):
        state = protocol.decode_state(make_state_payload())
        self.assertEqual(state.battery_mv, 11500)
        self.assertEqual(state.system_clock_khz, 168000)
        self.assertAlmostEqual(state.odom_x, 1.5)
        self.assertAlmostEqual(state.odom_y, -2.5)
        self.assertAlmostEqual(state.odom_yaw, 0.75)
        self.assertAlmostEqual(state.wheel_left_mps, 0.21)
        self.assertAlmostEqual(state.imu_pitch_deg, -2.0)

    def test_decode_state_rejects_nan(self):
        payload = bytearray(make_state_payload())
        payload[12:16] = struct.pack(">f", float("nan"))
        with self.assertRaises(ValueError):
            protocol.decode_state(bytes(payload))

    def test_decode_diagnostic(self):
        diag = protocol.decode_diagnostic(make_diag_payload())
        self.assertTrue(diag.hardware_enabled)
        self.assertTrue(diag.software_enabled)
        self.assertTrue(diag.param_valid)
        self.assertFalse(diag.estop_latched)
        self.assertFalse(diag.host_control)
        self.assertEqual(diag.watchdog_count, 3)
        self.assertEqual(diag.guard_ms, 700)
        self.assertEqual(diag.estop_hold_ms, 1500)

    def test_velocity_clamp_and_reject(self):
        cmd = protocol.build_velocity_cmd(9.9, -9.9)
        self.assertEqual(cmd, struct.pack(">ff", 1.0, -4.0))
        with self.assertRaises(ValueError):
            protocol.build_velocity_cmd(float("nan"), 0.0)

    def test_arm_and_peripheral_builders(self):
        self.assertEqual(protocol.build_gripper_cmd(75), b"\x4B")
        with self.assertRaises(ValueError):
            protocol.build_gripper_cmd(200)
        self.assertEqual(protocol.build_broadcast_cmd(50), struct.pack(">H", 50))
        self.assertEqual(protocol.build_peripheral_cmd(1, 0xFF, 60, 1), b"\x01\xFF\x3C\x01\x00")


class BackendParityTests(unittest.TestCase):
    """Rust 与 Python 两套实现对同一输入必须给出逐字节一致的结果。"""

    @classmethod
    def setUpClass(cls):
        try:
            from srr_serial_bridge import protocol_rs
            cls.rs = protocol_rs
        except (ImportError, OSError):
            cls.rs = None

    def test_backend_is_rust_when_library_built(self):
        if self.rs is not None:
            self.assertEqual(protocol.BACKEND, "rust")

    def test_crc_and_frame_parity(self):
        if self.rs is None:
            self.skipTest("Rust 动态库未构建")
        for data in (b"", b"123456789", b"\x55\xAA\xFF"):
            self.assertEqual(self.rs.crc32(data), protocol_py.crc32(data))
        payload = b"\x01\x02\x03"
        self.assertEqual(
            self.rs.build_frame(0x05, 0, payload, 1234),
            protocol_py.build_frame(0x05, 0, payload, 1234),
        )

    def test_decode_parity(self):
        if self.rs is None:
            self.skipTest("Rust 动态库未构建")
        state = protocol_py.decode_state(make_state_payload())
        self.assertEqual(self.rs.decode_state(make_state_payload()), state)
        diag = protocol_py.decode_diagnostic(make_diag_payload())
        self.assertEqual(self.rs.decode_diagnostic(make_diag_payload()), diag)


if __name__ == "__main__":
    unittest.main()
