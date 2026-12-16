//! STM32F407 <-> ROS 2 HEX 协议核心。
//!
//! 纯 std 实现，无第三方依赖：既能编成 Rust 库给假固件/单测用，也能编成
//! cdylib 通过 C ABI 给 Python 节点调用。帧格式与
//! `STM32F4_C30D/Middleware/Command/cmd_hex.c` 逐字节对齐。

use std::slice;

pub const HEADER: [u8; 2] = [0x55, 0xAA];
pub const TAIL: [u8; 2] = [0xFF, 0xFE];
pub const HEADER_LEN: usize = 14; // 2 帧头 + 1 cmd + 1 func + 2 len + 8 时间戳
pub const CRC_LEN: usize = 4;
pub const TAIL_LEN: usize = 2;
pub const MAX_PAYLOAD: usize = 512;

pub const FUNC_OK: u8 = 0;
pub const FUNC_ERROR: u8 = 1;
pub const FUNC_DATA: u8 = 2;

pub const CMD_PING: u8 = 0x01;
pub const CMD_SET_TIME: u8 = 0x02;
pub const CMD_STATE_BROADCAST: u8 = 0x03;
pub const CMD_STATE_AUTO: u8 = 0x04;
pub const CMD_SET_VELOCITY: u8 = 0x05;
pub const CMD_QUERY_STATE: u8 = 0x06;
pub const CMD_ARM_MOVE: u8 = 0x07;
pub const CMD_ARM_HOME: u8 = 0x08;
pub const CMD_GRIPPER: u8 = 0x09;
pub const CMD_WRIST: u8 = 0x0A;
pub const CMD_RESET_ODOM: u8 = 0x0B;
pub const CMD_DIAGNOSTIC: u8 = 0x0C;
pub const CMD_PERIPHERAL: u8 = 0x0D;
pub const CMD_SET_BROADCAST: u8 = 0x0E;
pub const CMD_ESTOP: u8 = 0x0F;

pub const MAX_LINEAR_MPS: f32 = 1.0;
pub const MAX_ANGULAR_RPS: f32 = 4.0;

#[derive(Debug, Clone, PartialEq)]
pub struct HexFrame {
    pub command_id: u8,
    pub func_id: u8,
    pub payload: Vec<u8>,
    pub timestamp_ms: u64,
    pub crc_ok: bool,
}

#[derive(Debug, Clone, PartialEq)]
pub struct ChassisState {
    pub ultrasound_front: u16,
    pub ultrasound_back: u16,
    pub battery_mv: u16,
    pub system_clock_khz: u32,
    pub runtime_ms: u16,
    pub odom_x: f64,
    pub odom_y: f64,
    pub odom_yaw: f64,
    pub linear_mps: f32,
    pub angular_rps: f32,
    pub wheel_left_mps: f32,
    pub wheel_right_mps: f32,
    pub imu_yaw_deg: f32,
    pub imu_roll_deg: f32,
    pub imu_pitch_deg: f32,
}

#[derive(Debug, Clone, PartialEq)]
pub struct ChassisDiagnostic {
    pub flags: u32,
    pub estop_count: u32,
    pub watchdog_count: u32,
    pub guard_ms: u16,
    pub silent_ms: u16,
    pub broadcast_ms: u16,
    pub estop_hold_ms: u16,
}

impl ChassisDiagnostic {
    pub fn hardware_enabled(&self) -> bool { self.flags & 0x01 != 0 }
    pub fn estop_latched(&self) -> bool { self.flags & 0x02 != 0 }
    pub fn software_enabled(&self) -> bool { self.flags & 0x04 != 0 }
    pub fn host_control(&self) -> bool { self.flags & 0x08 != 0 }
    pub fn param_valid(&self) -> bool { self.flags & 0x10 != 0 }
}

/// 与固件 Command::HexParser::crc32() 一致：反射多项式 0xEDB88320。
pub fn crc32(data: &[u8]) -> u32 {
    let mut crc = 0xFFFF_FFFFu32;
    for &byte in data {
        crc ^= byte as u32;
        for _ in 0..8 {
            crc = (crc >> 1) ^ (0xEDB8_8320u32 & 0u32.wrapping_sub(crc & 1));
        }
    }
    // 固件 HexParser::crc32() 结尾是 `return ~crc`，这里必须补上取反，
    // 否则自环测试能过、一到真实下位机就全部判 CRC 错。
    !crc
}

/// 构造完整帧：帧头 + cmd/func/len/时间戳 + payload + CRC32 + 帧尾。
pub fn build_frame(command_id: u8, func_id: u8, payload: &[u8], timestamp_ms: u64) -> Vec<u8> {
    let total = HEADER_LEN + payload.len() + CRC_LEN + TAIL_LEN;
    let mut out = Vec::with_capacity(total);
    out.extend_from_slice(&HEADER);
    out.push(command_id);
    out.push(func_id);
    out.extend_from_slice(&(payload.len() as u16).to_be_bytes());
    out.extend_from_slice(&timestamp_ms.to_be_bytes());
    out.extend_from_slice(payload);
    out.extend_from_slice(&crc32(&out[2..]).to_be_bytes());
    out.extend_from_slice(&TAIL);
    out
}

/// 流式解码器：能处理串口粘包、半帧、噪声和坏 CRC，自动重新对齐帧头。
pub struct HexStreamDecoder {
    buf: Vec<u8>,
    max_payload: usize,
    strict_crc: bool,
    pub frames: u64,
    pub crc_errors: u64,
    pub resyncs: u64,
}

impl HexStreamDecoder {
    pub fn new(max_payload: usize, strict_crc: bool) -> Self {
        assert!((1..=MAX_PAYLOAD).contains(&max_payload));
        Self {
            buf: Vec::new(),
            max_payload,
            strict_crc,
            frames: 0,
            crc_errors: 0,
            resyncs: 0,
        }
    }

    pub fn reset(&mut self) {
        self.buf.clear();
    }

    pub fn feed(&mut self, data: &[u8]) -> Vec<HexFrame> {
        self.buf.extend_from_slice(data);
        let mut out = Vec::new();
        loop {
            let idx = match self.buf.windows(2).position(|w| w == HEADER) {
                Some(i) => i,
                None => {
                    // 串口可能一次只送来 1 字节：绝对不能把尚未凑齐的 0x55 清掉，
                    // 否则逐字节喂入时帧头永远拼不出来。只丢弃不可能成为帧头的数据。
                    if self.buf.len() > 1 {
                        let keep = usize::from(self.buf.last() == Some(&HEADER[0]));
                        let drop = self.buf.len() - keep;
                        self.buf.drain(..drop);
                    }
                    break;
                }
            };
            if idx > 0 {
                self.buf.drain(..idx);
                self.resyncs += 1;
            }
            if self.buf.len() < HEADER_LEN {
                break;
            }
            let length = u16::from_be_bytes([self.buf[4], self.buf[5]]) as usize;
            if length > self.max_payload {
                self.buf.remove(0);
                self.resyncs += 1;
                continue;
            }
            let total = HEADER_LEN + length + CRC_LEN + TAIL_LEN;
            if self.buf.len() < total {
                break;
            }
            let raw: Vec<u8> = self.buf[..total].to_vec();
            self.buf.drain(..total);
            if raw[total - 2..] != TAIL {
                // 帧尾不可信：塞回除首字节以外的内容，继续找下一个帧头
                let mut rest = raw[1..].to_vec();
                rest.extend_from_slice(&self.buf);
                self.buf = rest;
                self.resyncs += 1;
                continue;
            }
            let body = &raw[2..HEADER_LEN + length];
            let got_crc = u32::from_be_bytes([
                raw[HEADER_LEN + length],
                raw[HEADER_LEN + length + 1],
                raw[HEADER_LEN + length + 2],
                raw[HEADER_LEN + length + 3],
            ]);
            let crc_ok = crc32(body) == got_crc;
            if !crc_ok {
                self.crc_errors += 1;
                if self.strict_crc {
                    continue;
                }
            }
            self.frames += 1;
            out.push(HexFrame {
                command_id: body[0],
                func_id: body[1],
                payload: body[12..].to_vec(),
                timestamp_ms: u64::from_be_bytes(body[4..12].try_into().unwrap()),
                crc_ok,
            });
        }
        out
    }
}

fn read_f32(payload: &[u8], offset: usize) -> Result<f32, &'static str> {
    let bytes: [u8; 4] = payload
        .get(offset..offset + 4)
        .ok_or("状态帧长度不足")?
        .try_into()
        .map_err(|_| "状态帧长度不足")?;
    let value = f32::from_be_bytes(bytes);
    if value.is_finite() {
        Ok(value)
    } else {
        Err("状态帧出现 NaN/Inf")
    }
}

/// 解析 52 字节状态帧（0x03 / 0x04 / 0x06 共用）。
pub fn decode_state(payload: &[u8]) -> Result<ChassisState, &'static str> {
    if payload.len() < 52 {
        return Err("状态帧长度小于 52");
    }
    let front = u16::from_be_bytes([payload[0], payload[1]]);
    let back = u16::from_be_bytes([payload[2], payload[3]]);
    let battery = u16::from_be_bytes([payload[4], payload[5]]);
    let clock = u32::from_be_bytes([payload[6], payload[7], payload[8], payload[9]]);
    let runtime = u16::from_be_bytes([payload[10], payload[11]]);
    let f = |i: usize| read_f32(payload, 12 + 4 * i);
    Ok(ChassisState {
        ultrasound_front: front,
        ultrasound_back: back,
        battery_mv: battery,
        system_clock_khz: clock,
        runtime_ms: runtime,
        odom_x: f(0)? as f64,
        odom_y: f(1)? as f64,
        odom_yaw: f(2)? as f64,
        linear_mps: f(3)?,
        angular_rps: f(4)?,
        wheel_left_mps: f(5)?,
        wheel_right_mps: f(6)?,
        imu_yaw_deg: f(7)?,
        imu_roll_deg: f(8)?,
        imu_pitch_deg: f(9)?,
    })
}

/// 解析 20 字节诊断帧（0x0C）。
pub fn decode_diagnostic(payload: &[u8]) -> Result<ChassisDiagnostic, &'static str> {
    if payload.len() < 20 {
        return Err("诊断帧长度小于 20");
    }
    Ok(ChassisDiagnostic {
        flags: u32::from_be_bytes(payload[0..4].try_into().unwrap()),
        estop_count: u32::from_be_bytes(payload[4..8].try_into().unwrap()),
        watchdog_count: u32::from_be_bytes(payload[8..12].try_into().unwrap()),
        guard_ms: u16::from_be_bytes([payload[12], payload[13]]),
        silent_ms: u16::from_be_bytes([payload[14], payload[15]]),
        broadcast_ms: u16::from_be_bytes([payload[16], payload[17]]),
        estop_hold_ms: u16::from_be_bytes([payload[18], payload[19]]),
    })
}

/// 0x05 速度指令 payload；NaN/Inf 拒绝，越限按固件限幅。
pub fn build_velocity_cmd(line_mps: f32, angular_rps: f32, clamp: bool) -> Result<[u8; 8], &'static str> {
    if !line_mps.is_finite() || !angular_rps.is_finite() {
        return Err("速度指令不能是 NaN/Inf");
    }
    let v = if clamp { line_mps.clamp(-MAX_LINEAR_MPS, MAX_LINEAR_MPS) } else { line_mps };
    let w = if clamp { angular_rps.clamp(-MAX_ANGULAR_RPS, MAX_ANGULAR_RPS) } else { angular_rps };
    let mut out = [0u8; 8];
    out[..4].copy_from_slice(&v.to_be_bytes());
    out[4..].copy_from_slice(&w.to_be_bytes());
    Ok(out)
}

// ------------------------------ C ABI ------------------------------

pub const FRAME_PAYLOAD_CAP: usize = 64;

#[repr(C)]
pub struct CSrrFrame {
    pub command_id: u8,
    pub func_id: u8,
    pub crc_ok: u8,
    pub reserved: u8,
    pub payload_len: u16,
    pub reserved2: u16,
    pub timestamp_ms: u64,
    pub payload: [u8; FRAME_PAYLOAD_CAP],
}

#[repr(C)]
pub struct CSrrState {
    pub system_clock_khz: u32,
    pub ultrasound_front: u16,
    pub ultrasound_back: u16,
    pub battery_mv: u16,
    pub runtime_ms: u16,
    pub reserved: u32,
    pub odom_x: f64,
    pub odom_y: f64,
    pub odom_yaw: f64,
    pub linear_mps: f32,
    pub angular_rps: f32,
    pub wheel_left_mps: f32,
    pub wheel_right_mps: f32,
    pub imu_yaw_deg: f32,
    pub imu_roll_deg: f32,
    pub imu_pitch_deg: f32,
}

impl From<ChassisState> for CSrrState {
    fn from(s: ChassisState) -> Self {
        Self {
            system_clock_khz: s.system_clock_khz,
            ultrasound_front: s.ultrasound_front,
            ultrasound_back: s.ultrasound_back,
            battery_mv: s.battery_mv,
            runtime_ms: s.runtime_ms,
            reserved: 0,
            odom_x: s.odom_x,
            odom_y: s.odom_y,
            odom_yaw: s.odom_yaw,
            linear_mps: s.linear_mps,
            angular_rps: s.angular_rps,
            wheel_left_mps: s.wheel_left_mps,
            wheel_right_mps: s.wheel_right_mps,
            imu_yaw_deg: s.imu_yaw_deg,
            imu_roll_deg: s.imu_roll_deg,
            imu_pitch_deg: s.imu_pitch_deg,
        }
    }
}

#[repr(C)]
pub struct CSrrDiagnostic {
    pub flags: u32,
    pub estop_count: u32,
    pub watchdog_count: u32,
    pub guard_ms: u16,
    pub silent_ms: u16,
    pub broadcast_ms: u16,
    pub estop_hold_ms: u16,
}

impl From<ChassisDiagnostic> for CSrrDiagnostic {
    fn from(d: ChassisDiagnostic) -> Self {
        Self {
            flags: d.flags,
            estop_count: d.estop_count,
            watchdog_count: d.watchdog_count,
            guard_ms: d.guard_ms,
            silent_ms: d.silent_ms,
            broadcast_ms: d.broadcast_ms,
            estop_hold_ms: d.estop_hold_ms,
        }
    }
}

#[no_mangle]
pub extern "C" fn srr_abi_version() -> u32 { 1 }

#[no_mangle]
pub unsafe extern "C" fn srr_crc32(data: *const u8, len: usize) -> u32 {
    if data.is_null() {
        return 0;
    }
    crc32(slice::from_raw_parts(data, len))
}

#[no_mangle]
pub unsafe extern "C" fn srr_build_frame(
    command_id: u8,
    func_id: u8,
    payload: *const u8,
    payload_len: usize,
    timestamp_ms: u64,
    out: *mut u8,
    out_cap: usize,
) -> isize {
    if out.is_null() || (payload_len > 0 && payload.is_null()) || payload_len > MAX_PAYLOAD {
        return -1;
    }
    let payload_slice = if payload_len == 0 { &[] } else { slice::from_raw_parts(payload, payload_len) };
    let frame = build_frame(command_id, func_id, payload_slice, timestamp_ms);
    if frame.len() > out_cap {
        return -2;
    }
    slice::from_raw_parts_mut(out, frame.len()).copy_from_slice(&frame);
    frame.len() as isize
}

#[no_mangle]
pub unsafe extern "C" fn srr_decode_state(
    payload: *const u8,
    len: usize,
    out: *mut CSrrState,
) -> i32 {
    if payload.is_null() || out.is_null() {
        return -3;
    }
    match decode_state(slice::from_raw_parts(payload, len)) {
        Ok(state) => {
            *out = state.into();
            0
        }
        Err(_) => -1,
    }
}

#[no_mangle]
pub unsafe extern "C" fn srr_decode_diagnostic(
    payload: *const u8,
    len: usize,
    out: *mut CSrrDiagnostic,
) -> i32 {
    if payload.is_null() || out.is_null() {
        return -3;
    }
    match decode_diagnostic(slice::from_raw_parts(payload, len)) {
        Ok(diag) => {
            *out = diag.into();
            0
        }
        Err(_) => -1,
    }
}

#[no_mangle]
pub extern "C" fn srr_decoder_new(max_payload: usize, strict_crc: u8) -> *mut HexStreamDecoder {
    let max_payload = max_payload.clamp(1, FRAME_PAYLOAD_CAP);
    Box::into_raw(Box::new(HexStreamDecoder::new(max_payload, strict_crc != 0)))
}

#[no_mangle]
pub unsafe extern "C" fn srr_decoder_free(decoder: *mut HexStreamDecoder) {
    if !decoder.is_null() {
        drop(Box::from_raw(decoder));
    }
}

#[no_mangle]
pub unsafe extern "C" fn srr_decoder_feed(
    decoder: *mut HexStreamDecoder,
    data: *const u8,
    len: usize,
    out: *mut CSrrFrame,
    out_cap: usize,
    out_len: *mut usize,
) -> i32 {
    if decoder.is_null() || out.is_null() || out_len.is_null() || (len > 0 && data.is_null()) {
        return -1;
    }
    *out_len = 0;
    let decoder = &mut *decoder;
    let frames = decoder.feed(if len == 0 { &[] } else { slice::from_raw_parts(data, len) });
    let count = frames.len();
    if count > out_cap {
        return -2;
    }
    for (slot, frame) in slice::from_raw_parts_mut(out, count).iter_mut().zip(frames) {
        if frame.payload.len() > FRAME_PAYLOAD_CAP {
            return -3;
        }
        *slot = CSrrFrame {
            command_id: frame.command_id,
            func_id: frame.func_id,
            crc_ok: if frame.crc_ok { 1 } else { 0 },
            reserved: 0,
            payload_len: frame.payload.len() as u16,
            reserved2: 0,
            timestamp_ms: frame.timestamp_ms,
            payload: {
                let mut arr = [0u8; FRAME_PAYLOAD_CAP];
                arr[..frame.payload.len()].copy_from_slice(&frame.payload);
                arr
            },
        };
    }
    *out_len = count;
    0
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn crc32_known_vector() {
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
    }

    #[test]
    fn frame_roundtrip() {
        let payload = [1u8, 2, 3, 4];
        let frame = build_frame(CMD_PING, FUNC_OK, &payload, 0x0102_0304_0506_0708);
        assert_eq!(&frame[..2], &HEADER);
        assert_eq!(frame[2], CMD_PING);
        assert_eq!(frame[3], FUNC_OK);
        assert_eq!(frame[4..6], [0, 4]);
        assert_eq!(&frame[6..14], &0x0102_0304_0506_0708u64.to_be_bytes());
        assert_eq!(&frame[14..18], &payload);
        assert_eq!(&frame[frame.len() - 2..], &TAIL);
        let mut decoder = HexStreamDecoder::new(64, true);
        let out = decoder.feed(&frame);
        assert_eq!(out.len(), 1);
        assert_eq!(out[0].payload, payload);
        assert_eq!(out[0].timestamp_ms, 0x0102_0304_0506_0708);
        assert!(out[0].crc_ok);
    }

    #[test]
    fn decoder_accepts_byte_by_byte_stream() {
        // pyserial 的 socket:// 每次只给 1 字节；半帧头不能被清掉
        let frame = build_frame(CMD_PING, FUNC_OK, &[1, 2, 3], 42);
        let mut decoder = HexStreamDecoder::new(64, true);
        let mut total = Vec::new();
        for byte in frame {
            total.extend(decoder.feed(&[byte]));
        }
        assert_eq!(total.len(), 1);
        assert_eq!(total[0].payload, vec![1, 2, 3]);
    }

    #[test]
    fn decoder_resyncs_from_noise_and_bad_frames() {
        let good = build_frame(CMD_PING, FUNC_OK, &[], 1);
        let mut corrupt = good.clone();
        let last = corrupt.len() - 3;
        corrupt[last] ^= 0x01; // CRC 字节改坏
        let mut stream = Vec::new();
        stream.extend_from_slice(b"garbage");
        stream.extend_from_slice(&corrupt);
        stream.extend_from_slice(&good[..7]); // 半帧
        stream.extend_from_slice(&good[7..]);
        let mut decoder = HexStreamDecoder::new(64, true);
        let out = decoder.feed(&stream);
        assert_eq!(out.len(), 1, "只应保留 CRC 正确的完整帧");
        assert_eq!(out[0].command_id, CMD_PING);
        assert_eq!(decoder.crc_errors, 1);
        assert!(decoder.resyncs > 0);
    }

    #[test]
    fn loose_mode_delivers_bad_crc_with_flag() {
        let mut frame = build_frame(CMD_PING, FUNC_OK, &[], 2);
        frame[14] ^= 0xFF;
        let mut decoder = HexStreamDecoder::new(64, false);
        let out = decoder.feed(&frame);
        // 改 payload 会同时破坏 CRC 与帧内数据，但宽松模式仍要交付
        assert_eq!(out.len(), 1);
        assert!(!out[0].crc_ok);
    }

    #[test]
    fn decode_state_fields() {
        let mut payload = vec![0u8; 52];
        payload[0..2].copy_from_slice(&100u16.to_be_bytes());
        payload[4..6].copy_from_slice(&11500u16.to_be_bytes());
        let values = [1.5f32, -2.5, 0.75, 0.2, -0.4, 0.21, 0.19, 91.0, 1.0, -2.0];
        for (i, value) in values.iter().enumerate() {
            payload[12 + 4 * i..16 + 4 * i].copy_from_slice(&value.to_be_bytes());
        }
        let state = decode_state(&payload).unwrap();
        assert_eq!(state.odom_x, 1.5);
        assert_eq!(state.odom_y, -2.5);
        assert_eq!(state.battery_mv, 11500);
        assert_eq!(state.imu_yaw_deg, 91.0);
    }

    #[test]
    fn decode_diagnostic_flags() {
        let mut payload = vec![0u8; 20];
        payload[0..4].copy_from_slice(&0x15u32.to_be_bytes());
        payload[18..20].copy_from_slice(&1500u16.to_be_bytes());
        let diag = decode_diagnostic(&payload).unwrap();
        assert!(diag.hardware_enabled());
        assert!(diag.software_enabled());
        assert!(diag.param_valid());
        assert!(!diag.estop_latched());
        assert!(!diag.host_control());
        assert_eq!(diag.estop_hold_ms, 1500);
    }

    #[test]
    fn velocity_clamps_and_rejects_nan() {
        assert_eq!(build_velocity_cmd(9.9, -9.9, true).unwrap(),
                   build_velocity_cmd(1.0, -4.0, true).unwrap());
        assert!(build_velocity_cmd(f32::NAN, 0.0, true).is_err());
    }
}
