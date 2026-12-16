# 上位机 ROS 2 工作空间（RDK X5）

下位机固件在 `../STM32F4_C30D/`，这里是与它并列的上位机侧。
桥接节点的**协议核心用 Rust 写**（`srr_protocol_rs`），ROS 话题层用 Python（rclpy），
其余 URDF / launch / SLAM / Nav2 与语言无关。

```
ROS2/src/
├── srr_protocol_rs/    Rust 协议核心（cdylib + rlib，纯 std，无第三方依赖）
├── srr_msgs/           ChassisState / ChassisDiagnostic 自定义消息
├── srr_serial_bridge/  rclpy 节点：串口 <-> ROS 话题
├── srr_description/    URDF + RViz
├── srr_bringup/        一键启动 + 可选 EKF
└── srr_navigation/     slam_toolbox / Nav2 参数基线
```

## 依赖

RDK X5 上（ROS 2 Humble）：

```bash
sudo apt install ros-humble-robot-state-publisher ros-humble-joint-state-publisher \
                 ros-humble-robot-localization ros-humble-slam-toolbox \
                 ros-humble-navigation2 ros-humble-nav2-bringup \
                 ros-humble-rviz2 python3-serial
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh   # 若尚未装 Rust
```

## 编译

```bash
cd ROS2
# 1) Rust 协议核心：先跑单测，再产动态库
cd src/srr_protocol_rs
cargo test
cargo build --release
# Linux 得到 target/release/libsrr_protocol.so，Windows 得到 srr_protocol.dll
cd ../..

# 2) ROS 工作空间
source /opt/ros/humble/setup.bash
colcon build --symlink-install
source install/setup.bash
```

Python 节点启动时会依次查找 `SRR_PROTOCOL_LIB` 环境变量、包目录、以及
`src/srr_protocol_rs/target/release|debug`。找不到动态库时自动回退到纯 Python 协议实现，
并在日志里写明实际后端。部署到 RDK X5 时可以把 `.so` 拷进
`src/srr_serial_bridge/srr_serial_bridge/`，或设置 `SRR_PROTOCOL_LIB` 指向它。

## 运行

```bash
# 一键：URDF + 串口桥接（+ 可选 EKF / RViz）
ros2 launch srr_bringup robot.launch.py port:=/dev/ttyUSB0 use_ekf:=true use_rviz:=true

# 只跑桥接节点
ros2 launch srr_serial_bridge bridge.launch.py port:=/dev/ttyUSB0

# 建图 / 导航（先启动 robot.launch.py，雷达直连 RDK X5）
ros2 launch srr_navigation slam.launch.py
ros2 launch srr_navigation nav.launch.py map:=/path/to/map.yaml
```

启动前确认 PD3 使能开关在 ON，否则下位机会拒绝 `0x05`（错误码 `0x04`）。
桥接节点启动时发送 `0x02` 对齐时间基准、`0x0E` 打开 50 ms 广播；
退出时关广播、发 `0x05` 零速和 `0x0F` 急停并切回 LOCAL，手柄可接管。

## 话题与命令

| 方向 | ROS | HEX |
|---|---|---|
| 速度 | `/cmd_vel` (Twist) | `0x05` `>ff` lineMps + angularRps |
| 里程 | `/odom` (Odometry) | `0x03/0x04/0x06` 52B 状态帧 |
| 状态 | `/srr/chassis_state` | 同上，含轮速 / 电池 / 超声波 / IMU 角 |
| IMU | `/imu/data` | 同上，只有姿态角，角速度/加速度协方差置 -1 |
| 电池 | `/battery_voltage` (V) | 状态帧 offset 4..5 (mV) |
| 诊断 | `/srr/chassis_diagnostic` | `0x0C` 20B 诊断帧 |
| 清零 | `/reset_odometry` (Trigger) | `0x0B` |

`cmd_vel` 超时（默认 0.5 s）后桥接节点归零并发送 `0x0F`，让下位机切回 LOCAL。
20 Hz 的周期重发远快于下位机「0.7 m / v」的距离式看门狗窗口，不会误触发。

机械臂、夹爪、灯光、急停状态都可以通过同一套 `protocol.build_frame()` 发 HEX 命令，
但当前节点只暴露了底盘相关话题；需要时再加 service，不要直接把机械臂接到 `/cmd_vel`。

## 无硬件自测

```bash
# Rust 核心单测（CRC 标准向量、逐字节流、噪声重同步、状态帧解析）
cd src/srr_protocol_rs && cargo test

# Python 双后端一致性测试（Rust 与纯 Python 输出逐字节比对）
cd src/srr_serial_bridge && python -m unittest discover -s test -v

# 端到端：拉起 Rust 假固件，用 pyserial socket:// 跑完整 0x01~0x0F 流程
cd src/srr_serial_bridge && python -m srr_serial_bridge.protocol_check
```

假固件监听 TCP（默认自动选端口），周期广播 52B 状态帧并积分出一条会增长的里程曲线，
因此上面三条命令不需要 ROS、不需要 STM32 板卡就能全绿。
已在 Windows（Rust 1.98）与 VMware Ubuntu（Rust 1.75，生成 `libsrr_protocol.so`）两侧编译验证。
要手动连假固件：先 `cargo run --release --bin srr_fake_firmware -- 127.0.0.1:5000`，
再 `ros2 launch srr_serial_bridge bridge.launch.py port:=socket://127.0.0.1:5000`。

## 已知边界

- `nav2_params.yaml` / `slam_toolbox.yaml` 是可运行基线，DWB 权重、AMCL 噪声、恢复行为
  仍需实车标定；里程计刻度的最终判据是**建图闭合误差**，不是卷尺量 2 m。
- URDF 的机械臂关节没有位置回读，`joint_state_publisher` 补零，TF 中臂保持静态。
- `/imu/data` 只有姿态角；EKF 只融合 yaw，且下位机 9 轴 yaw 的动态精度未实车验收。
- 上位机 ROS 节点尚未在 RDK X5 上跑过；当前验证止于宿主机的 Rust 单测与假固件端到端自检。
