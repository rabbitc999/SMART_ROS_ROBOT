//! 用 Rust 协议核心实现的假下位机：监听 TCP，讲 HEX 帧，周期广播 52B 状态帧。
//!
//! pyserial 的 `socket://127.0.0.1:5000` 可以直接连它，因此上位机在没有
//! STM32 板卡的情况下也能端到端跑一遍。既是测试工具，也是 Rust 核心的调用示例。

use srr_protocol::{
    build_frame, CMD_DIAGNOSTIC, CMD_ESTOP, CMD_QUERY_STATE, CMD_SET_BROADCAST,
    CMD_SET_VELOCITY, CMD_STATE_AUTO, FUNC_DATA, FUNC_ERROR, FUNC_OK, HexStreamDecoder,
};
use std::env;
use std::io::{ErrorKind, Read, Write};
use std::net::TcpListener;
use std::thread;
use std::time::{Duration, Instant};

const WHEEL_BASE: f64 = 0.17;

fn state_payload(x: f64, y: f64, yaw: f64, v: f32, w: f32, period_ms: u16) -> Vec<u8> {
    let mut p = Vec::with_capacity(52);
    p.extend_from_slice(&120u16.to_be_bytes()); // 前超声波 12.0 cm
    p.extend_from_slice(&0u16.to_be_bytes());   // 后超声波：无回波
    p.extend_from_slice(&11500u16.to_be_bytes());
    p.extend_from_slice(&168_000u32.to_be_bytes());
    p.extend_from_slice(&1234u16.to_be_bytes());
    let wl = (v as f64 - w as f64 * WHEEL_BASE / 2.0) as f32;
    let wr = (v as f64 + w as f64 * WHEEL_BASE / 2.0) as f32;
    let values = [
        x as f32, y as f32, yaw as f32, v, w, wl, wr,
        (yaw.to_degrees() as f32), 1.0, -2.0,
    ];
    for value in values {
        p.extend_from_slice(&value.to_be_bytes());
    }
    debug_assert_eq!(p.len(), 52);
    let _ = period_ms;
    p
}

fn diagnostic_payload(period_ms: u16) -> Vec<u8> {
    let mut p = Vec::with_capacity(20);
    p.extend_from_slice(&0x15u32.to_be_bytes()); // 硬件使能 + 软件使能 + 参数区有效
    p.extend_from_slice(&0u32.to_be_bytes());    // estop 次数
    p.extend_from_slice(&0u32.to_be_bytes());    // watchdog 次数
    p.extend_from_slice(&700u16.to_be_bytes());  // 默认阈值，v=1.0 时
    p.extend_from_slice(&0u16.to_be_bytes());
    p.extend_from_slice(&period_ms.to_be_bytes());
    p.extend_from_slice(&1500u16.to_be_bytes());
    p
}

fn send_frame(stream: &mut std::net::TcpStream, cmd: u8, func: u8, payload: &[u8]) -> std::io::Result<()> {
    let now = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .unwrap_or_default()
        .as_millis() as u64;
    let frame = build_frame(cmd, func, payload, now);
    stream.write_all(&frame)
}

fn main() -> std::io::Result<()> {
    let addr = env::args().nth(1).unwrap_or_else(|| "127.0.0.1:5000".to_string());
    let listener = TcpListener::bind(&addr)?;
    listener.set_nonblocking(true)?;
    println!("fake firmware listening on tcp://{}", addr);

    let mut decoder = HexStreamDecoder::new(64, true);
    let mut client: Option<std::net::TcpStream> = None;
    let mut period_ms: u16 = 50;
    let mut next_broadcast = Instant::now();
    let mut target = (0.0f32, 0.0f32);
    let mut measured = (0.0f32, 0.0f32);
    let (mut x, mut y, mut yaw) = (0.0f64, 0.0f64, 0.0f64);
    let mut last_step = Instant::now();

    loop {
        if client.is_none() {
            match listener.accept() {
                Ok((stream, peer)) => {
                    stream.set_read_timeout(Some(Duration::from_millis(10)))?;
                    println!("client connected: {}", peer);
                    decoder.reset();
                    client = Some(stream);
                }
                Err(e) if e.kind() == ErrorKind::WouldBlock => {}
                Err(e) => return Err(e),
            }
        }

        let mut drop_client = false;
        let Some(stream) = client.as_mut() else {
            thread::sleep(Duration::from_millis(2));
            continue;
        };

        let mut chunk = [0u8; 4096];
        match stream.read(&mut chunk) {
            Ok(0) => {
                println!("client disconnected");
                drop_client = true;
            }
            Ok(n) => {
                for frame in decoder.feed(&chunk[..n]) {
                    let cmd = frame.command_id;
                    match (cmd, frame.func_id) {
                        (CMD_SET_VELOCITY, _) if frame.payload.len() >= 8 => {
                            let v = f32::from_be_bytes(frame.payload[0..4].try_into().unwrap());
                            let w = f32::from_be_bytes(frame.payload[4..8].try_into().unwrap());
                            target = (v, w);
                            send_frame(stream, cmd, FUNC_OK, &[])?;
                        }
                        (CMD_SET_BROADCAST, _) if frame.payload.len() >= 2 => {
                            period_ms = u16::from_be_bytes([frame.payload[0], frame.payload[1]]);
                            if period_ms != 0 {
                                period_ms = period_ms.max(10);
                            }
                            next_broadcast = Instant::now();
                            send_frame(stream, cmd, FUNC_OK, &[])?;
                        }
                        (CMD_DIAGNOSTIC, _) => {
                            send_frame(stream, cmd, FUNC_DATA, &diagnostic_payload(period_ms))?;
                        }
                        (CMD_QUERY_STATE, _) | (CMD_STATE_AUTO, _) => {
                            send_frame(stream, cmd, FUNC_DATA,
                                       &state_payload(x, y, yaw, measured.0, measured.1, period_ms))?;
                        }
                        (CMD_ESTOP, _) => {
                            target = (0.0, 0.0);
                            measured = (0.0, 0.0);
                            send_frame(stream, cmd, FUNC_OK, &[])?;
                        }
                        (_, FUNC_OK) => {
                            send_frame(stream, cmd, FUNC_OK, &[])?;
                        }
                        (_, FUNC_ERROR) => {
                            send_frame(stream, cmd, FUNC_ERROR, &[0x05])?;
                        }
                        _ => {}
                    }
                }
            }
            Err(e) if e.kind() == ErrorKind::WouldBlock || e.kind() == ErrorKind::TimedOut => {}
            Err(_) => {
                drop_client = true;
            }
        }

        let now = Instant::now();
        let dt = now.duration_since(last_step).as_secs_f64();
        last_step = now;
        // 一阶跟随，让假车有一点惯性，odom 曲线看着像真的
        let k = (dt / 0.2).min(1.0);
        measured.0 += (target.0 - measured.0) * k as f32;
        measured.1 += (target.1 - measured.1) * k as f32;
        x += measured.0 as f64 * yaw.cos() * dt;
        y += measured.0 as f64 * yaw.sin() * dt;
        yaw += measured.1 as f64 * dt;
        yaw = (yaw + std::f64::consts::PI).rem_euclid(2.0 * std::f64::consts::PI)
            - std::f64::consts::PI;

        if period_ms != 0 && now >= next_broadcast {
            send_frame(stream, CMD_STATE_AUTO, FUNC_DATA,
                       &state_payload(x, y, yaw, measured.0, measured.1, period_ms))?;
            next_broadcast = now + Duration::from_millis(period_ms as u64);
        }
        if drop_client {
            client = None;
        }
        thread::sleep(Duration::from_millis(1));
    }
}
