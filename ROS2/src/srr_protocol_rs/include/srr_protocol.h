/* srr_protocol C ABI —— 由 src/lib.rs 导出，Python 侧通过 ctypes 调用。
 * 所有指针由调用方分配；结构体布局与 Rust #[repr(C)] 一致。
 */
#ifndef SRR_PROTOCOL_H
#define SRR_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#define SRR_ABI_VERSION 1
#define SRR_FRAME_PAYLOAD_CAP 64

/**
 * @brief C ABI 帧结构：命令号/funcId/CRC 标志/时间戳/数据区
 * @note  布局与 Rust 侧 #[repr(C)] 一致，数据区上限 SRR_FRAME_PAYLOAD_CAP。
 */
typedef struct {
    uint8_t command_id;
    uint8_t func_id;
    uint8_t crc_ok;
    uint8_t reserved;
    uint16_t payload_len;
    uint16_t reserved2;
    uint64_t timestamp_ms;
    uint8_t payload[SRR_FRAME_PAYLOAD_CAP];
} SrrFrame;

/**
 * @brief 状态帧解析结果：超声波/电池/里程/速度/姿态
 * @note  对应下位机 HEX 0x04 广播帧的 52 字节布局。
 */
typedef struct {
    uint32_t system_clock_khz;
    uint16_t ultrasound_front;
    uint16_t ultrasound_back;
    uint16_t battery_mv;
    uint16_t runtime_ms;
    uint32_t reserved;
    double odom_x;
    double odom_y;
    double odom_yaw;
    float linear_mps;
    float angular_rps;
    float wheel_left_mps;
    float wheel_right_mps;
    float imu_yaw_deg;
    float imu_roll_deg;
    float imu_pitch_deg;
} SrrState;

/**
 * @brief 诊断帧解析结果：安全/看门狗/广播周期等标志与计数
 */
typedef struct {
    uint32_t flags;
    uint32_t estop_count;
    uint32_t watchdog_count;
    uint16_t guard_ms;
    uint16_t silent_ms;
    uint16_t broadcast_ms;
    uint16_t estop_hold_ms;
} SrrDiagnostic;

/**
 * @brief  返回 ABI 版本号（用于调用方兼容性检查）
 * @retval ABI 版本号
 */
uint32_t srr_abi_version(void);
/**
 * @brief  计算 CRC32 校验值
 * @param  data: 数据首地址
 * @param  len: 字节数
 * @retval CRC32 值
 */
uint32_t srr_crc32(const uint8_t *data, size_t len);

/* 返回写入 out 的字节数；负数表示错误。 */
/**
 * @brief  按 HEX 协议把命令与数据组帧写入 out
 * @param  command_id: 命令号
 * @param  func_id: 功能号
 * @param  payload: 数据区首地址
 * @param  payload_len: 数据字节数
 * @param  timestamp_ms: 时间戳
 * @param  out: 输出缓冲
 * @param  out_cap: 输出容量
 * @retval 写入字节数；负数错误
 */
intptr_t srr_build_frame(uint8_t command_id, uint8_t func_id,
                         const uint8_t *payload, size_t payload_len,
                         uint64_t timestamp_ms, uint8_t *out, size_t out_cap);

/**
 * @brief  解析状态帧数据区为 SrrState
 * @param  payload: 数据区首地址
 * @param  len: 字节数
 * @param  out: 输出状态结构
 * @retval 0 成功；负数错误
 */
int32_t srr_decode_state(const uint8_t *payload, size_t len, SrrState *out);
/**
 * @brief  解析诊断帧数据区为 SrrDiagnostic
 * @param  payload: 数据区首地址
 * @param  len: 字节数
 * @param  out: 输出诊断结构
 * @retval 0 成功；负数错误
 */
int32_t srr_decode_diagnostic(const uint8_t *payload, size_t len, SrrDiagnostic *out);

/**
 * @brief  创建一个流式 HEX 解码器（跨多次 feed 维护缓冲状态）
 * @param  max_payload: 允许的最大数据区长度
 * @param  strict_crc: 是否严格校验 CRC
 * @retval 解码器句柄；NULL 失败
 */
void *srr_decoder_new(size_t max_payload, uint8_t strict_crc);
/**
 * @brief  释放流式解码器
 * @param  decoder: 解码器句柄
 * @retval 无
 */
void srr_decoder_free(void *decoder);

/* 返回 0 成功；out_len 返回本次解析出的帧数。 */
/**
 * @brief  向解码器喂入一段字节流，解析出其中完整的帧
 * @param  decoder: 解码器句柄
 * @param  data: 数据首地址
 * @param  len: 字节数
 * @param  out: 输出帧数组
 * @param  out_cap: 输出数组容量
 * @param  out_len: 输出实际解析出的帧数
 * @retval 0 成功；负数错误
 */
int32_t srr_decoder_feed(void *decoder, const uint8_t *data, size_t len,
                         SrrFrame *out, size_t out_cap, size_t *out_len);

#endif /* SRR_PROTOCOL_H */
