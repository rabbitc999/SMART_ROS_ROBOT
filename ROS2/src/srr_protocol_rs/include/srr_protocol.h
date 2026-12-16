/* srr_protocol C ABI —— 由 src/lib.rs 导出，Python 侧通过 ctypes 调用。
 * 所有指针由调用方分配；结构体布局与 Rust #[repr(C)] 一致。
 */
#ifndef SRR_PROTOCOL_H
#define SRR_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#define SRR_ABI_VERSION 1
#define SRR_FRAME_PAYLOAD_CAP 64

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

typedef struct {
    uint32_t flags;
    uint32_t estop_count;
    uint32_t watchdog_count;
    uint16_t guard_ms;
    uint16_t silent_ms;
    uint16_t broadcast_ms;
    uint16_t estop_hold_ms;
} SrrDiagnostic;

uint32_t srr_abi_version(void);
uint32_t srr_crc32(const uint8_t *data, size_t len);

/* 返回写入 out 的字节数；负数表示错误。 */
intptr_t srr_build_frame(uint8_t command_id, uint8_t func_id,
                         const uint8_t *payload, size_t payload_len,
                         uint64_t timestamp_ms, uint8_t *out, size_t out_cap);

int32_t srr_decode_state(const uint8_t *payload, size_t len, SrrState *out);
int32_t srr_decode_diagnostic(const uint8_t *payload, size_t len, SrrDiagnostic *out);

void *srr_decoder_new(size_t max_payload, uint8_t strict_crc);
void srr_decoder_free(void *decoder);

/* 返回 0 成功；out_len 返回本次解析出的帧数。 */
int32_t srr_decoder_feed(void *decoder, const uint8_t *data, size_t len,
                         SrrFrame *out, size_t out_cap, size_t *out_len);

#endif /* SRR_PROTOCOL_H */
