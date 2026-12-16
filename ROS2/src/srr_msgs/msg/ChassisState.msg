# HEX 0x03 / 0x04 / 0x06 共用的 52 字节状态帧，字段与 doc/02 §8.5 一一对应
std_msgs/Header header

float64 odom_x              # m
float64 odom_y              # m
float64 odom_yaw            # rad，逆时针为正，下位机已归一到 (-pi, pi]
float32 linear_mps          # m/s，实测
float32 angular_rps         # rad/s，实测
float32 wheel_left_mps      # m/s
float32 wheel_right_mps     # m/s

float32 imu_yaw_deg         # 度
float32 imu_roll_deg        # 度
float32 imu_pitch_deg       # 度

uint16 ultrasound_front     # 0.1 cm，0 = 无回波
uint16 ultrasound_back      # 0.1 cm
uint16 battery_mv           # mV
uint32 system_clock_khz     # kHz
uint16 runtime_ms           # ms，低 16 位
