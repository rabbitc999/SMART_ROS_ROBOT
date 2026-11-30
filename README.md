# ROS2智能轮式机器人（SMART_ROS_ROBOT）

**STM32F407 + RDK X5 的 ROS 机器人框架。**

| 层 | 硬件 / 软件 | 状态 |
|---|---|---|
| 下位机 | STM32F407VET6 + 自研 BSP | ✅ 已完成，本仓库主体 |
| 上位机 | RDK X5 + ROS | ❌ **尚未开始** |

下位机侧覆盖底盘闭环、机械臂逆解、传感器采集与 OLED 菜单，
对上提供 HEX 二进制帧与字符串命令两套协议，接口按 ROS 节点调用设计。

`SMART_ROS_ROBOT` 是**产品名**，本仓库是它的主仓库。下位机固件已落地在 `STM32F4_C30D/`，
上位机（RDK X5 + ROS2）将来与它并列在仓库顶层，不另开仓库。所以现在克隆下来只有下位机
这一侧，是**预期状态**，不是内容缺失。

## 实物

|  |  |
|:---:|:---:|
| ![](doc/Image/robot-side-view.jpg) | ![](doc/Image/robot-top-view.jpg) |
| **整机侧视**：机械臂展开、末端夹爪；双轮差速 + 万向轮 | **俯视**：主控板、扩展模块与机械臂底座 |
| ![](doc/Image/robot-front-view.jpg) | ![](doc/Image/robot-oled.jpg) |
| **正视图**：摄像头云台、前部补光与传感器 | **近景**：OLED 中文菜单、电平转换与扩展接口 |

---

## 硬件（下位机）

| 项 | 配置 |
|---|---|
| 主控 | STM32F407VET6（LQFP100，512 KB Flash / 192 KB SRAM），168 MHz |
| 板卡 | WHEELTEC L150Pro_C30D (2.0) |
| 上位机 | RDK X5（规划中，代码尚未编写） |
| 驱动 | 双路直流减速电机 + 霍尔编码器（TIM2/3/4/5 四路编码器模式） |
| 执行器 | 5 自由度总线舵机机械臂（底座 / 肩 / 肘 / 腕 / 爪）、双路前照灯、WS2812 尾灯 |
| 传感 | ICM20948 九轴 IMU、前后两路超声波、电池电压与电位器 ADC、四路按键 |
| 显示 | SSD1306 OLED 128×64（软件 SPI），16×16 中文字库 |
| 通信 | USART1 调试口 115200 8N1、USART6 舵机总线、BT10 手柄、CAN（默认关闭） |

## 功能（下位机）

- **底盘闭环**：编码器测速 + PI 速度环 + 死区前馈，`calibrate speed` 自动标定极性与增益
- **运动学**：`motor <v> <w>` 给线速度 / 角速度，里程计与航向积分
- **机械臂**：末端 (x, z) 坐标逆解，9 档夹爪姿态择优；夹爪开合与腕部旋转独立控制
- **安全**：PD3 使能开关（100 ms 采样）+ PE0 急停（5 ms 采样），三态锁存，长按 1.5 s 解除
- **感知**：Mahony 6/9 轴姿态解算、超声波 3 点中值、VREFINT 校准电池电压
- **双协议**：字符串命令（人机调试）+ HEX 二进制帧（ROS 上位机），`0x01`~`0x0E`
- **参数持久化**：Flash Sector 7，`param save` / `load` / `default`

## 快速开始

### 编译

```bash
bash STM32F4_C30D/Project/CMake/build_check.sh
```

输出 `Project/CMake/obj/firmware.elf`，判据 `Total: 140, Failed: 0`（与 Keil 工程的
140 个编译单元一致）。工具链为 armclang（Keil MDK 自带），路径见 `build_check.sh` 头部。
也可以直接用 Keil 打开 `STM32F4_C30D/Project/MDK-ARM/Project.uvprojx`：
2026-11-30 实编 `Code=159828 RO=50512 RW=136 ZI=110896`，即 ROM 205.5 kB、
RAM 108.4 kB（192 kB 的一半略多）。

不需要硬件的回归：

```bash
python STM32F4_C30D/Project/Simulation/test_felis.py   # Felis 引擎 78/78
python STM32F4_C30D/Project/Simulation/test_sim.py     # cmd_io 输出分流 6/6
```

### 生成 bin 并烧录

`build_check.sh` 只产 elf，串口 ISP 烧的是 bin，**必须先转换**：

```bash
/c/Keil_v5/ARM/ARMCLANG/bin/fromelf.exe --bin \
    --output=STM32F4_C30D/Project/CMake/obj/firmware.bin \
    STM32F4_C30D/Project/CMake/obj/firmware.elf

python STM32F4_C30D/Project/CMake/isp_flash.py COM7 115200
```

### 串口连接

COM7 对应代码里的 COM1（USART1），115200 8N1。
打开端口后立刻拉低 RTS / DTR，否则会复位或进 bootloader。

### 常用命令

```
ping                     通信自检
ver                      版本与主频
help                     列出全部命令
param [save|load|default] 参数区操作
motor [v] [w]            底盘速度指令 / 无参回显状态
arm <x> <z>              机械臂末端坐标（z 以肩关节为 0，地面 -220）
arm grip <0~75>          爪子开合百分比
adc                       ADC 寄存器体检 + 电压反算
stat                     收发统计
```

## 回归测试

```bash
python STM32F4_C30D/Project/CMake/cmd_verify.py COM7
```

23 条用例覆盖字符串命令、HEX 帧、看门狗、安全诊断与广播。
另有 `uart_dma_verify.py`（串口 DMA 零错位）、`imu_verify.py`、
`speed_verify.py`（速度标定）、`verify_enable.py`（使能开关响应）等现场脚本。

## 文档

| 文档 | 内容 |
|---|---|
| [`doc/01-stm32-hardware.md`](doc/01-stm32-hardware.md) | STM32 侧引脚、极性、电气特性、接线核对 |
| [`doc/02-bsp-architecture.md`](doc/02-bsp-architecture.md) | STM32 侧 BSP 分层、外设接口、命令表、调试 |
| [`doc/05-arm-kinematics.md`](doc/05-arm-kinematics.md) | 机械臂逆解、可达性判据、工作空间（平台无关） |
| [`doc/06-oled-ui.md`](doc/06-oled-ui.md) | OLED 界面栅格、字号、反白规则、组件尺寸、各页布局 |
| [`doc/07-gamepad-control.md`](doc/07-gamepad-control.md) | 手柄遥控操作手册：按键总表、解锁流程、安全边界、故障排查 |

文档按平台分册：文件名里带 `stm32` 的只写下位机（STM32F407）这一层，
即 `01-stm32-hardware.md`（硬件连接）与 `02-bsp-architecture.md`（BSP 架构）。
`05-arm-kinematics.md` 是纯运动学推导、`06-oled-ui.md` 是界面样式规范，
这两份与平台无关（换主控也不用重写），改 UI 前先读 `04`。
上位机（RDK X5）的文档随该部分开发另外补，暂未编写。

配图在 `doc/Image/`，原理图在 `doc/Hardware/`。

## 目录

```text
SMART_ROS_ROBOT/
├── README.md                 本文件
├── LICENSE                   MIT 许可证
├── doc/                      技术文档 + Image/ Hardware/
└── STM32F4_C30D/
    ├── Libraries/            ST HAL + CMSIS（启动汇编在 CMSIS/Startup/）
    ├── Board/System/         基础设施（periph / timer / dwt / fifo / key_sm）
    ├── Board/Hardware/       外设驱动（bsp_xxx）
    ├── Middleware/           Command（HEX + 字符串）、Allocator（TLSF 池）
    ├── User/                 APP 层（main.c + run_tasks + simple_task）
    └── Project/
        ├── CMake/            构建 / 烧录 / 回归脚本 + scatter
        └── MDK-ARM/          Keil 工程（Project.uvprojx）
```

## 开发状态

### 下位机（STM32F407）—— 已完成

已在实物验证：时钟、串口 DMA、超声波、电池电压校准、OLED、按键、蜂鸣器、
舵机行程、电机与编码器、IMU、WS2812 尾灯、HEX `0x01`~`0x0E`（回归 23/23）、
PD3 使能开关与 PE0 急停、BT10 + RC500 手柄遥控（底盘 + 机械臂 + 前照灯，
后照灯仍由 `auto` 模式自己刷）。

尚未实机验证：底盘速度环与里程（车未真跑）、ROS 下位机接口（0x05/0x06 控制源双模式
与距离式通信看门狗）。这些项需要上实车逐条验收。

WS2812 走 PC7 + CYCCNT 软件时序，示波器实测位周期 1.25 µs、0 码高 0.40 µs、
1 码高 0.80 µs 三条判据全部达标；目视侧纯红/纯白两颗均正，无偏色。
这三条是在 `-O1` 下量的；`-O0` 下同样实测正常，优化级别不是正确性的前置条件。

还有一项因近期改动待复测：内存池已由定长块换成 TLSF
（`Middleware/Allocator/pool.c`），换池后的 23 条回归尚未重跑。

代码规模（不含 `Libraries/`）：`Board/` 66 个文件 1.7 万行、`User/` 13 个 6.1 千行、
`Middleware/` 44 个 1.7 万行。其中 `Middleware/Felis/` 占 23 个文件、约 39 万字节，
**已编进固件但还没接线**：`Board_Init()` 不调 `FL_Init()`，`sh_*` 兼容头也没被
`cmd_*` 包含，`parser_table.c` 的 12.7 kB 状态表原样躺在 Flash 里。按目标文件归类，
它加上 `cmd_user_string.o`（29 kB）就是 ROM 的两大块。

### 上位机（RDK X5）—— 尚未开始

下面这些**都还不存在**，属于后续工作，不要以为仓库里已经有：

- ROS 工作空间与功能包结构
- 串口桥接节点：把 `0x04` 状态帧解析成话题，把速度指令打包成 `0x05`
- `urdf` 模型、`robot_state_publisher`、TF 树
- `diff_drive_controller` 接入，里程计与 `odom` 话题对齐
- 建图与导航（`slam_toolbox` / `nav2`）、传感器外参标定
- 视觉管线（RDK X5 的 BPU 推理）

目前能直接被这些节点复用的，只有下位机侧的协议约定
（见 `doc/02-bsp-architecture.md` §8.5 的帧格式与 52 字节状态帧布局），
以及 `0x0C` 诊断帧、`0x0E` 周期广播这类现成的接口。

## 编码约定

`Board/` `Middleware/` `User/` 与 `build_check.sh` 为 **GBK/GB2312 + CRLF**（沿用原 Keil 工程的默认编码）；
`Project/CMake/*.py` 与 `doc/*.md` 为 **UTF-8**。
**改 `.c/.h` 不要用会自动转 UTF-8 的编辑器**，否则中文注释会整片损坏且编译不报错。

## 许可证

本项目采用 [MIT 许可证](LICENSE)，Copyright © 2026 SMART_ROS_ROBOT contributors。

简单说：可以自由使用、修改、商用、闭源分发，**唯一义务是保留版权声明与许可声明**。
软件按「原样」提供、不带任何担保。让机器人动起来之前，请自行确认安全边界与硬件限位
（尤其是机械臂和底盘的软限位常数，见 `doc/05-arm-kinematics.md` 与 `bsp_arm.h`）。

`Libraries/` 下的 STM32F4 HAL 与 CMSIS 是 ST 原版，遵循 ST 自己的许可，**不在本项目 MIT 范围内**。
