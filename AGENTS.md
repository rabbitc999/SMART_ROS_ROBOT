# AGENTS.md — SMART_ROS_ROBOT 工作区交接

> 本文件写给接手本工作区的下一个 AI：只保留**结论、约束、下一步**。
> 硬件接线细节在 `doc/01-stm32-hardware.md`，BSP 架构与模块接口在 `doc/02-bsp-architecture.md`。
>
> 最后更新：**2026-12-16 晚 —— 上位机 ROS2 工作空间已落地（见 `ROS2/README.md`）**：
> 顶层 `ROS2/` 新增 Rust 协议核心 `srr_protocol_rs`（C ABI，Rust 8/8 单测）、
> Python 桥接节点（Rust 优先 / 纯 Python 回退，双后端 12/12）、自定义消息、URDF、
> `srr_bringup`（含可选 EKF）与 `srr_navigation`（slam_toolbox / Nav2 参数）。
> 假固件端到端 9/9 通过（不需要板卡）。**尚未在 RDK X5 上跑过**。
> 以下为 2026-11-30 的记录：
> **脚本引擎扩展，已上机验证**（见约束 41）：
> 用户自定义函数 `func f($x){...}` 可用（**只支持一层嵌套，递归不可用**，RAM 限制）；
> 变量遮蔽、`global` 关键字；`drop("x")`/`drop("funcs")`/`gc`/`gc stat`/`gc reset` 手动释放；
> `FL_ALLOW_USER_FUNC` 宏可整体禁用 `func`。实机压力测试 3000 条命令（纯 echo / 函数调用 /
> 混合各 1000 次）无崩溃，**池 live 前后都是 2976 B，无泄漏**。
> 期间修掉两个致命 bug：`bc` 数组越界写 25 KB 导致段错误、`FL_Check` 泄漏编译器槽。
> `gc reset` 新增 `FL_SetResetCallback()`——重置会作废池内所有对象，长期持有这些指针的
> 模块（`script_bind` 的三个硬件 dict）必须在该回调里重建。
> 以下为 2026-11-30 上午的记录（手柄加了机械臂与灯光遥控：`LT`/`LB` 管 x、`RT`/`RB` 管 z、
> `A` 松动 / `Y` 夹取、方向键左右转爪、上下调前照灯；底盘改成 `X` 刹车 / `B` 油门，
> `LT`/`RT` 不再管刹车油门；**后照灯不接入**，仍由 `bsp_rearlight` 的 `auto` 模式自己刷。
> **代码就绪、尚未上机**）
> 以下为 2026-11-29 晚的收尾记录：
> HEX 命令集补到 0x01~0x0E 并**已烧录实测**：
> 23/23 回归用例通过，机械臂/夹爪/里程清零/安全诊断/外设/广播周期逐条验过；
> 同日更早完成电池 VREFINT 校准、主界面电量 %、底盘/安全/手柄三块补缺；
> WS2812 早期诊断（0 码高 1.15 us 超 T1H 上限）的主因**不是延时算错**，而是
> `WS2812_Init()` 用了 `BSP_GPIO_Init()`——它固定配 `GPIO_SPEED_FREQ_LOW`(2 MHz)，
> 800 kHz 方波的边沿被拉圆，示波器按 50% 阈值量出来自然偏宽。现已改为
> `FastModeInit` + CYCCNT 绝对时刻对齐，**默认走 PC7，不改线就有输出**。
> 改线到 PB14 后可置 `WS2812_USE_TIM12=1` 换硬件 PWM（更准，代价是 60 us 临界区），
> 详见第 13 项。
> **仍未实机验证**：底盘速度环与里程（车没真跑）、ROS 下位机接口（HEX 0x05/0x06 控制源
> 双模式 + 距离式通信看门狗）、换用 TLSF 后的命令内存池（只有宿主机随机测试与编译验证，尚未上车）。
> 安全输入（PD3 使能 + PE0 急停）与手柄（BT10 + RC500）**已于 2026-11-29 上机验证通过**，
> 验收清单见 §7 第 12 项 A~E 组（A、C 两组转为回归基线）。
> 当前固件全量编译 **140 个编译单元 0 失败**（CMake `-O1`，比 Keil 多 `User/app_pad.c` 与
> `Middleware/Command/cmd_io.c`，见 §7 末尾），RO **126.51 kB**、
> ROM **126.64 kB**（含 RW 132 B）/ RAM **90.48 kB**（含 64 KiB 命令池、1.5 KiB TLSF 池句柄
> 与 4.03 kB 的 stdout/stderr 双缓冲），`obj/firmware.bin` **129688** 字节。
> Keil 侧最近一次编译是 2026-11-29 晚（`Code=102452`，比 CMake 多 80 B，差在 `-std=c99` 与
> `-std=c11` 的 inline 语义）。加完遥控机械臂后**还没有重编** —— 按约束 37 不代跑 Keil，
> 下次在 IDE 里编一次再把这两组数对齐。
> `Middleware/Allocator/pool.c` 已从 header-only 改成独立编译单元并换成 TLSF：每块开销从
> 56 字节降到 8 字节，代价是句柄多 1.5 KiB 空闲表——RAM 涨的这一截就是它。
> 串口命令回归 **23/23** 通过（2026-11-29 晚实测，含 11 条新增用例），
> `calibrate speed` 与低速跟随已实机验证，底盘节拍抖动 **2 µs**。
> 姿态：Mahony 6 轴/9 轴双模式（默认 6 轴），静止精度约 0.1 度，9 轴 yaw 13 秒漂移 0.09 度。
> 磁力计 AK09916 已打通并支持 `att magcal` 最小/最大值法标定（硬磁 + 水平软磁），
> 标定值存参数区（PARAM_VERSION=**5**，100 字节，比 v4 多一个 `float batteryRevise`），
> **尚未在实车上完成一次合格标定**。

---

## 0. 先读哪份

| 想知道什么 | 读哪里 |
|---|---|
| **文档总索引** | **`doc/README.md`** |
| STM32 侧引脚、极性、电气特性、接线核对 | **`doc/01-stm32-hardware.md`** |
| 目录分层、外设资源分配、构建/烧录、任务调度、串口、命令中间件 | **`doc/02-bsp-architecture.md`** |
| 某个 `bsp_xxx` 硬件模块的接口与坑 | **`doc/03-peripheral-api.md`** |
| 调试排错、回归测试、扩展接口 | **`doc/04-debug-and-regression.md`** |
| 机械臂逆解公式、可达性判据、工作空间数值（平台无关） | **`doc/05-arm-kinematics.md`** |
| OLED 界面栅格、字号、反白规则、组件尺寸、各页布局 | **`doc/06-oled-ui.md`** |
| 手柄怎么开车：按键总表、解锁流程、安全边界、故障排查 | **`doc/07-gamepad-control.md`** |
| Felis 脚本：命令表、变量、表达式、函数、`drop`/`gc` | **`doc/08-felis-scripting.md`**（已实现，上机验证） |
| Felis 未实现部分与扩展设想 | **`doc/09-felis-roadmap.md`** |
| 交接结论、不可回退的约束、完成度、下一步 | 本文件 |
| 上位机 ROS2 工作空间的构建、节点、话题与无硬件自测 | `ROS2/README.md` |

---

## 1. 一句话目标

把 **WHEELTEC L150Pro_C30D(2.0) 小车的 BSP** 用 **STM32F4 + HAL** 重写：
**引脚照搬 F4 参考工程**，**代码风格与组织架构照搬 H743 工程**（`STM32_SLAM_CAR/STM32H743XIH6`），
产物放在本工作区 `STM32F4_C30D/`。`User/` 就是 **APP 层**（用户亲口确认）。

**项目整体定位**：最终形态是 **STM32F407（下位机）+ RDK X5（上位机）的 ROS 机器人框架**。
目前只完成下位机 —— 本仓库的全部内容都是它。
**RDK X5 侧代码已经在顶层 `ROS2/` 落地**（2026-12-16）：工作空间、功能包、节点、`urdf`、
`launch`、话题/服务定义与导航配置都有，协议核心用 Rust、ROS 层用 rclpy。
但**尚未在 RDK X5 上跑过**，当前验证止于宿主机单测与假固件端到端。
下位机对外只有串口协议（见 §7 第 7.5 节、`doc/02` §8.5），
不要把「代码写好了」理解成「ROS 部分已在实车上跑通」。

---

## 2. 已确认的关键事实（不要推翻）

| 项 | 结论 |
|---|---|
| 芯片 | **STM32F407VET6**（LQFP100 / 512 KB Flash / 192 KB SRAM / 168 MHz） |
| 库 | **STM32F4 HAL v1.8.6**（不是标准外设库）；旧 v1.8.1 备份在 `Libraries/STM32F4xx_HAL_Driver_v181_backup/` |
| 引脚金标准 | L150Pro_C30D(2.0) F4 参考工程 + C30D 主板资源分配说明，**不能猜** |
| 风格金标准 | H743 工程 `Board/Hardware`、`Board/System` 分层 + `bsp_xxx.c/.h` |
| 代码落地位置 | 本工作区，**不要写回** `D:\Desktop\Workspace\Project\STM32_SLAM_CAR\STM32H743XIH6`（已逐字节还原，别再动） |
| 电机 | **二轮差速，只用 A/B**（用户已确认），C/D 用 `MOTOR_CD_ENABLE = 0` 编译期屏蔽，**不要为了「四驱更完整」去恢复 C/D** |
| CAN | `BSP_CAN_ENABLE = 0`，`Board_Init()` 不调用 `CAN_Init()` |
| 雷达 | **直连上位机，STM32 不管**（用户已确认）。`COM3`（UART5，460800）空置是设计意图，不要给它写读取/转发业务 |
| 轮径 | **85 mm**（实测外径），每米计数理论值 5841.9。旧文档写的 65 mm 是错的，实车标定值由用户自己做，会比理论值略大 |
| odom 航向 | 目前只靠轮速差积分；用户计划**后续用卡尔曼融合 IMU 航向**，在那之前不必急着把 9 轴 yaw 硬塞进 `odomYaw` |
| 构建 | armclang 命令行（`Project/CMake/build_check.sh`）+ Keil 工程（`Project/MDK-ARM/`） |

---

## 3. 工作区布局

```text
SMART_ROS_ROBOT/
├── AGENTS.md                      交接文档（本文件）
├── README.md                      项目说明与快速开始
├── doc/
│   ├── README.md                  文档总索引（先看这个）
│   ├── 01-stm32-hardware.md       硬件连接（引脚/极性/核对要点）
│   ├── 02-bsp-architecture.md     结构/外设分配/构建/调度/串口/命令中间件
│   ├── 03-peripheral-api.md      15 个 bsp_xxx 模块接口
│   ├── 04-debug-and-regression.md 调试排错/回归测试/扩展接口
│   ├── 05-arm-kinematics.md       机械臂逆运动学
│   ├── 06-oled-ui.md              OLED 界面样式规范
│   ├── 07-gamepad-control.md      手柄遥控操作手册（按键/解锁/排查）
│   ├── 08-felis-scripting.md      Felis 脚本语言参考（已实现）
│   ├── 09-felis-roadmap.md       Felis 未实现部分与扩展设想
│   ├── Hardware/                  原理图 PDF
│   └── Image/                     板卡照片与文档配图
└── STM32F4_C30D/                  ✅ 交付工程
    ├── Libraries/                 ST HAL + CMSIS
    ├── Board/System/              基础设施（periph/timer/dwt/fifo/key_sm/it/hal_conf）
    ├── Board/Hardware/            外设驱动（bsp_xxx）
    ├── Middleware/                Command（HEX+字符串命令、stdout/stderr 双缓冲）、Allocator（TLSF 池）
    ├── User/                      **APP 层**：main 入口、run_tasks/simple_task 调度、
    │                              app_pad（手柄控制逻辑）、gui/gui_page（界面）、net_link
    └── Project/
        ├── CMake/                 命令行构建/烧录/回归脚本 + scatter + obj/
        ├── Simulation/            PC 模拟：gcc 编译 cmd_io.c / Felis，宿主机回归
        ├── MDK-ARM/               Keil 工程（Project.uvprojx），与 CMake 互不覆盖
        └── Startup/               启动汇编，两套构建共用，别搬走
```

---

## 4. 不可回退的约束

1. **源码编码**：`Board/` `Middleware/` `User/` 与 `build_check.sh` 是 **GBK/GB2312**；
   `Project/CMake/*.py` 与 `doc/*.md` 是 **UTF-8**；`Libraries/` 保持 ST 原样。
   改 GBK 文件必须 gbk 解码 → 改 → `.encode("gbk")` 写回，按 UTF-8 写会双重损坏。
   编译侧靠 `-Wno-invalid-source-encoding` 屏蔽字面量告警。
   **PowerShell 里不要用 `GetEncoding(936)` 的 `GetString` / `GetBytes` 往返改文件**：
   遇到无法映射的字节序列会替换成 `?`，实测把 `felis_engine.c` 从 109543 字节截成
   107133 字节、中文注释大面积损坏，而 `git diff` 只表现为"整个文件被重写"，
   很容易误判成改动本身有问题。安全做法是用 `GetEncoding(28591)`（Latin-1）做纯字节
   映射（改完验证往返长度一致），或者 `git checkout` 后用 `WriteAllBytes` 直接拼字节。
   顺带：判断行尾别用 `git show > file` 之类的重定向（PowerShell 会转码），要用
   `git cat-file -p` 拿原始 blob 再数。
2. **`armlink` 没有 `--cpp`**（armcc 时代才有），加了报 `L3900U`。
3. **命令解析必须在前台**（`CMD_Task()` / `CMD_PortProcess()`）。
   在 DMA/IDLE 中断里解析并打印会让整机死锁在中断里（详见 02 第 8.2 节）。
4. **`Key_Is*()` 读后自动清零**，`App_KeyPoll()` 是全工程唯一事件消费点；
   判断顺序固定 **长按 → 双击 → 连击 → 单击**。
5. **串口/CAN 的 RX 引脚必须 `OUT_AF_PP` + `Alternate`**，用 `IN_F` 时 HAL 不写 AFR。
6. **FIFO 存储区要比逻辑容量多 1 字节**（`[容量 + 1U]`），少一个会越界改写相邻成员。
7. **软件 I2C 的 7 位地址必须左移**：`(devAddr << 1) | dir`。
8. **`Motor_SetPWM(i, 0)` ≠ 停转**：双输入模式两路满占空 = 短路刹车，要停用 `Motor_Stop()`。
9. **`Encoder_GetCounter()` 读后清零**，返回的是增量，做里程计要自己累加。
10. **`Beep_Tick()` 与 `Beep_Enable()` 必须有调用点**，否则蜂鸣器永远不响。
11. **构建目录分工**：`Project/CMake/` 放命令行构建与脚本，`Project/MDK-ARM/` 放 Keil 工程
    （**该目录只读，见第 37 条**），`Libraries/CMSIS/Startup/` 两套共用。
12. **PD3 是高电平使能**：拨到 3V3 一侧（丝印 ON）读 1 = 使能，拨到 GND 一侧读 0 = 失能，
    换挡悬空与断线都读 0，落在安全侧。该脚配内部下拉（`IN_D`），不要改成上拉。
    早期按低电平使能实现，导致开关打到 ON 反被判为失能，`calibrate speed` 一律被安全闸拒绝。
13. **所有电机输出必须经过 `Motor_SetPWM()` 的统一闸门**：闸门条件为
    `g_MotorEnableFlag && Safety_IsMotorEnabled()`。新增任何驱动路径（UI、上位机、遥控）
    不要绕过该函数直接写 CCR。
14. **急停只锁电机，不断舵机**：`Servo_StopAll()` 发 `#255PDST!` 会让舵机掉力，
    机械臂自由下落，比保持不动更危险。
15. **参数扇区不与代码重叠**：`stm32f407vet6.sct` 把代码区限制为 `0x00060000`（384 KB），
    Sector 7（`0x08060000`，128 KB）留给参数。不要为了"多 128 KB 空间"把链接区域改回 512 KB，
    否则代码一旦长到那里会静默覆盖参数。
16. **`Param_Save()` 会停车并卡约 1 秒**：擦除期间 CPU 取指挂起，`HAL_GetTick()` 几乎不前进。
    只能在前台空闲时调用，不要在中断或周期任务里调。
17. **`motor` 是底盘速度指令，不是占空比**：`motor <v m/s> <w rad/s>`。`mdir` 已删除，
    电机方向与编码器极性都改在参数区（`motorDir[]` / `encoderSign[]`），改完 `param save`。
18. **电机极性与编码器极性必须分开标**：`motorDir` 管输出，`encoderSign` 管计数。
    默认 `encoderSign = -motorDir` 只是起点，出现「轮子转对了但速度符号相反」时改这一项。
19. **速度换算靠实际 Δt**：`Chassis_Step()` 用 `Timer_GetUsTicks()` 的真实间隔，
    不要改成标称 20 ms，否则节拍抖动会变成系统性速度误差。
20. **`Timer_GetUsTicks()` 的单位是微秒，底层 CYCCNT 是 CPU 周期数**：168 MHz 下差 168 倍。
    忘了换算的表现极具欺骗性——`distance += v·dt` 里 `dt` 约掉，里程仍然准，只有轮速被压小，
    于是速度环积分顶满、电机飞转。看到「里程正常但轮速几乎为零」先查这一条。
    `CYCCNT` 是 32 位、约 25.6 s 回绕，`Timer_GetDiffUs()` 内用 32 位无符号减法处理回绕。
21. **串口 ISP 只能走板载 USB1（COM7）**：USB1 用 DTR→NRST、RTS→BOOT0 自动进 bootloader；
    USB3（COM8）没有下载电路，且本板 USART3 重映射到 PD8/PD9，不在 bootloader 支持之列。
    板上没有 BOOT0 跳线，插错口无法补救，只能换线。
22. **控制类逻辑跑在 TIM7 中断里**：`Safety_Step()`（5 ms）与 `Chassis_Step()`（20 ms）
    是硬实时任务，由 `Task_Tick()` 在 TIM7 更新中断中就地执行。这两个函数及其下游
    **不得阻塞、不得串口输出**；需要打印的结果先写内部缓冲，由主循环的
    `Chassis_PollReport()` 发出。校准时只看到「停住不动但没输出」通常就是踩了这条。
23. **TIM7 是调度节拍，不可再分配**：TIM6 归超声波 1 MHz 自由运行，TIM7 归 `simple_task`
    的 1 ms 节拍。需要低频定时请向 TIM1 或通用定时器申请，不要动 TIM6 / TIM7。
24. **新增周期逻辑走任务表，不塞回 `while(1)`**：在 `run_tasks.c` 里用 `Task_Add` 注册，
    硬实时任务用 `Task_AddHardRealTime`（上限 2 个，`TASK_HARD_REAL_TIME_MAX_COUNT`）。
    硬实时回调返回 `Task_Delay(0)` 表示周期不变。毫秒级耗时操作（软件 I2C 读 IMU 等）
    只能放普通任务，进硬实时会挤掉 1 ms 节拍本身的裕量。
25. **手柄走 COM2 + BT10 的手柄连接模式，不是 BLE HID**：模块插板载 4P 蓝牙座
    （USART2，PD5/PD6，9600 8N1），单击模块按键配对 RC500 手柄，之后模块以
    14 字节帧（`AA 55 0A` + 6 路模拟量 + 16 位按键 + BCC）连续输出。
    手册第 4 页那个「Xbox Wireless Controller」蓝牙模式是给手机/PC 游戏用的 BLE HID，
    模块连不了，不要往那个方向试。
26. **遥控默认不生效**：必须「单击 SELECT（菜单键）→ 3 秒内把左摇杆前推」才接管，
    退出按 SELECT（生效后再按一次）或 START；连续 100 ms 无有效帧判掉线并停车。
    这是防止开机瞬间摇杆漂移把车带走的唯一保护，不要为了「方便」把默认值改成直接生效。
27. **`Gamepad_Poll()` 每拍要读走 COM2 的 RX FIFO**：该口没有别的消费者，FIFO 写满后
    底层 `UART_PublishRx()` 会直接 return，连串口回调都不再触发，表现为「手柄突然不再响应」。
    用 `UART_ReadRx()` 按消费者身份读走，不要换成 `UART_ClearRxFIFO()`（与中断写入有竞态）。
    这个「消费者」动作在 `Gamepad_Poll()` 里，由 `AppPad_Step()` 每拍无条件调一次 ——
    哪怕没解锁、没动臂也要调，否则 FIFO 迟早堵死。
28. **磁力计旁路只能在 Bank0 打开**：`USER_CTRL(0x03)` 与 `INT_PIN_CFG(0x0F)` 只在 Bank0
    是这两个寄存器，Bank2 下同样地址是陀螺零偏寄存器。写错 Bank 的后果是旁路静默失效，
    `i2c` 扫不到 `0x0C`、`att 9` 报 `rc=-1`，没有任何别的线索。`Imu_MagBypass()` 已保证
    先切 Bank0 再写，写完回读 `INT_PIN_CFG` 的 bit1 确认。
29. **不要「修正」Mahony 磁力计那段的 `wy` 符号**：`wy = bx*(q1q2 − q0q3) + bz*(q2q3 + q0q1)`
    看着和直觉相反，但它与本文件里 `vx/vy/vz` 那套四元数约定是配套的（与 x-io MahonyAHRS 一致）。
    改反之后实测 roll/pitch 会单调发散（13 秒内从 6 度爬到 13 度）。
30. **切 9 轴必须给 yaw 播种**：6 轴积分出的 yaw 与真实航向可能差上百度和，地磁有垂直分量，
    叉积误差会把这个大误差串成俯仰/横滚误差（实测切换瞬间 pitch 被顶偏 12 度，几秒后才收回）。
    `Attitude_SeedYaw()` 在切换那一刻直接用磁力计对齐，平衡条件是
    `psi = atan2(-hy, hx)`，**负号不能少**，写成 `atan2(hy, hx)` 会差 180 度反向。
    另外待办标志必须等 `mag->valid` 真的为 1 才清，磁力计是降频读的，第一拍还没数据。
31. **`Attitude_Step()` 只能挂普通任务**：内部软件 I2C 读 14 字节约 2~3 ms，进硬实时会挤掉
    1 ms 节拍裕量。另外冷启动时 `bsp_system` 那次 `Imu_Init()` 的第一笔 I2C 事务偶发 NACK
    （ICM20948 上电时序比 MCU 长），`Attitude_Init()` 内重试 3 次、`NO_IMU` 状态下每 2 秒再试，
    不要把这层重试当冗余删掉。
32. **安装角 `ATTITUDE_MOUNT_YAW_DEG` 是整车参数**：它描述车头方向相对 IMU `+x` 轴的角度，
    在输出欧拉角时按 `q_out = q_est ⊗ q_mount` 合成，三个角一起换到车体坐标系。
    本车实测 IMU 的 `+x` 指向车尾，取 180 度。判据是静止时加速度 Z 轴为 **+1023 mg**
    （机体 z 轴朝上，故 yaw 逆时针为正）＋「车头朝西北时原始 yaw 读 −140.7 度而车体航向
    应为 +45 度」。换板或重装后这个值必须重新标定。
33. **AK09916 必须读 ST2（0x18），否则读数永远停在第一帧**：`ST2` 在 **0x18**，
    而 **0x17 是 TMPS 温度**。原来从 `ST1(0x10)` 读 8 字节只覆盖到 0x17，ST2 从没被读走，
    传感器就不释放本次测量、DRDY 不再置位。现象极具欺骗性：上电后**只有第一帧**是好的，
    之后 `磁场` 一行一直显示同一个值，看着「很稳」，其实完全没在更新；`att magcal`
    会一直停在 `采集 0 帧`。现在 `Imu_UpdateMag()` 读 **9 字节**（ST1 + 6 数据 + TMPS + ST2），
    并检查 ST2 的 bit3 `HOFL` 溢出位。改长度时不要退回 8。
34. **磁力计标定只认「水平两轴都转过身」的结果**：min/max 法要求 X/Y 各扫过一整圈，
    跨度接近 2 倍水平场（50~80 µT）。阈值 `IMU_MAGCAL_MIN_SPAN_UT = 30 µT`、
    `IMU_MAGCAL_MIN_RADIUS_UT = 15 µT`，任一不满足就判无效并**保留上一次标定**。
    这两个门槛不能调低：实测**静止不动**时噪声跨度就有 3~5 µT，门槛放 12 µT 时
    一次静止采集（跨度 13.5 / 24.45 µT）被误判为有效，套上去后磁场模长从 52 µT 塌到
    12 µT、姿态被拽偏十几度。Z 轴永远不该合格（车翻不过来），它只是可选加分项。

35. **改 `Param_ResetDefaults()` 的默认值 ≠ 改生效值**：Flash 里只要有一份 CRC 与版本都
    合法的参数，`Param_Init()` 就整份读出来用，默认值只在你显式 `param default` 时才生效。
    改机械常数（如轮径）后必须：烧录 → `param default` → `param save`，否则旧的
    `countsPerMeter` 会继续起作用，表现为「代码明明改了，跑起来还是老数」。
    判断依据：`param` 的 `Flash 有效 / 无有效数据` 那一行。
36. **WS2812 想上 TIM+DMA，F407 上已经没有现成资源**：TIM12 没有 DMA 请求
   （RM0090 的 DMA 请求表不含 TIM9~TIM14），而 PB14 上只有 TIM12_CH1 一个定时器通道，
   所以「不换引脚就上 DMA」这条路不存在。换有 DMA 请求的定时器必须同时换引脚，
   而本工程的组合已经被占满：

   - **DMA 流**：串口把 DMA1 的 Stream0/1/3/5/6/7 与 DMA2 的 Stream2/7 全占了
     （都是 Ch4），只剩 DMA1 Stream2/Stream4 与 DMA2 Stream0/1/3/4/5/6。
   - **定时器引脚**：TIM2/TIM3 = 编码器 A/B；TIM4 = 编码器 C（PB6/PB7）；
     TIM5 = 编码器 D（PA0/PA1）；TIM8 = 前照灯（PC8/PC9，1 kHz，ARR 无法与 800 kHz 共享）；
     TIM1 = 蜂鸣器 PA8 / USART1 / USB；TIM10/TIM11 = 电机方向（且无 DMA 请求）。
     PC7 虽然在 TIM3_CH2 上，但 TIM3 已做编码器，CH1/CH2 被占、CNT 自由计数，不能输出比较。
     **注意 `MOTOR_CD_ENABLE=0` 只是不驱动 C/D 电机，`Encoder_Init()` 仍会初始化
     TIM4/TIM5**，所以 PA0/PA1/PB6/PB7 不是"空的"。

   要上 DMA 只能先让出资源，两条路：① 把前照灯从 TIM8 挪走，腾出
   PC7 + TIM8_CH2 + DMA2_Stream3(Ch7)；② 让 `Encoder_Init()` 在 `MOTOR_CD_ENABLE=0`
   时跳过 C/D，腾出 PB7 + TIM4_CH2 + DMA1_Stream2(Ch2)。
   两条都要动已验证的模块或改线，收益只是省掉 48 bit 的 60 µs 临界区 ——
   所以默认方案用 PC7 + CYCCNT 就够，别为了 DMA 去动这些。
   真要上，照 baud-dance 的 WS2812 例程骨架写：每位的 CCR 值（0 码/1 码）预算成数组、
   前面塞够复位低电平，然后一次 `HAL_TIM_PWM_Start_DMA()` 丢出去。
37. **`Project/MDK-ARM/` 下的文件一律只读，AI 不得修改**（用户 2026-11-29 明确）：
   `Project.uvprojx`、`Project.uvoptx`、`JLinkSettings.ini`、`LoadSymbol.ini`、
   `EventRecorderStub.scvd`，以及 `Objects/`、`Listings/`、`build.log` 全算在内。
   Keil 里的任何设置 —— 优化级别、器件型号、宏定义、调试器、文件分组 —— 都由用户
   在本机 IDE 里改；AI 只能在文档里写「应该改成什么」，不许代改。命令行构建统一走
   `Project/CMake/build_check.sh`。

   **推论**：不要用 `UV4 -b Project.uvprojx` 做验证编译 —— 它会重写 `Objects/*.o`、
   `Project.axf`、`Project_Target.dep` 与 `build.log`，等于改了 Keil 目录。要确认
   Keil 侧配置，**读**已有产物就够：`Objects/Project_Target.dep` 里 `F (file)(...)`
   那行是上次编译的完整命令行，`build.log` 末尾是上次的 `Program Size`。

   唯一一次例外：2026-11-29 把四处 `<Optim>1</Optim>` 改成 `<Optim>2</Optim>`
   （MDK 该字段 1 基，写 1 是 -O0），经用户同意保留；此后不得再擅动。
38. **遥控除了底盘还管机械臂与灯光，唯独不碰后照灯**（用户 2026-11-30 定）：
   `LT`/`LB` 管末端 x 减/增、`RT`/`RB` 管末端 z 降/升（每 100 ms 1 mm，即 10 mm/s），
   `A` 松动（夹爪置 0 %）、`Y` 夹取（置 75 %，一步到位，不做步进），
   方向键左右转爪（3 度/100 ms，-90~90），方向键上下调前照灯（10 %/150 ms，0 % 即灭）。
   底盘是 `X` 刹车、`B` 油门，优先级 **刹车 > 油门 > 摇杆**；`LT`/`RT` 不再管刹车油门。
   **后照灯（WS2812）刻意不接**：它由 `bsp_rearlight` 的 `auto` 模式按车速与转向自己刷，
   遥控再插一脚会和刹车灯、转向灯抢同一个像素。
   机械臂目标只在 `Arm_MoveTo()` 成功后才推进（解不出来就停在原地，不要把失败目标写入记录），
    退出遥控时机械臂保持姿势、不回 Home，下次解锁按当时的实际位姿重新起步。
39. **命令输出分离 stdout / stderr**（2026-11-30）：`Middleware/Command/cmd_io.c/.h` 为 4 个串口
    各维护一组固定缓冲（stdout 512 B、stderr 256 B）。`CMD_Printf()` 写 stdout，
    `CMD_PrintErr()` 写 stderr；`CMD_StrProcess()` 执行前后成对调用 `CMD_IO_Begin()` /
    `CMD_IO_Flush()`，由 sink 一次性交给串口。错误码回显、参数错误、拒绝与失败提示走 stderr，
    正常结果与帮助文本走 stdout。新增输出路径不得绕过 `cmd_io` 直接调
    `UART_VaListPrintf()`：那样 PC 模拟看不见输出，还会把两条流重新混在一起。
    改输出逻辑后先跑 `bash Project/Simulation/build.sh && python Project/Simulation/test_sim.py`
    （gcc 编译同一份 `cmd_io.c`，无硬件依赖），再跑交叉编译。
40. **脚本与硬件的绑定层**（2026-11-30）：`User/script_bind.c` 把 BSP 能力注册成
    Felis 脚本函数，`ScriptBind_Init()` 在 `Board_Init()` 的 `CMD_Init()` 之后调用
    （`FL_Init` 已在其中完成）。函数表分读取类（`us`/`bat`/`speed`/`odom`/`att`/
    `safe`/`armpose`/`ver`）与动作类（`motor`/`stop`/`arm`/`armhome`/`grip`/
    `led`/`beep`），用法见 `Project/Simulation/bindstub/README.md`。
    **三个坑**：① `echo {expr}` 只做变量插值不做表达式运算；② 单行里的
    `$x := ...` 过不了静态检查，多行 if 块要逐行发等 `...>` 收完；③ `motor()` 走
    LOCAL 源、不触发上位机看门狗，急停只锁底盘不影响 `arm`/`led`。
    **硬件状态 dict（`$sensor` / `$chassis` / `$status`）**：脚本用下标读，例如
    `echo {$sensor["us0"]}`、`echo {$chassis["v"]}`。字段：`$sensor` = us0/us1/bat/yaw/roll/pitch，
    `$chassis` = v/w/x/y/yaw/dist/vl/vr，`$status` = safe/estop/motorok/armx/armz/armr。
    `ScriptBind_Tick()` 在 `Cmd_Task` 里每 10 ms 调一次，内部按 20 ms / 100 ms 分频原地刷新
    （`FLVal_DictSet` 对已存在的键不分配内存）。

    **必须记住的初始化顺序**（2026-11-30 实机踩坑）：三个 dict **必须在 `ScriptBind_Init()`
    里创建**，即紧跟 `CMD_Init()` → `FL_Init()` 之后；**不要改成在 Tick 里惰性创建**，
    那样会 BusFault，`BFAR=0x41000000`。原因是 Tick 跑在任务上下文，取不到与初始化阶段
    相同的内存池状态，`FLVal_MakeDict()` 返回坏指针，随后 `FLVal_DictSet` 写穿堆。
    另外 `FLVal_MakeDict()` 在池不足时会把 kind 退化成 `FELISV_INT`，所以建完必须校验
    `kind == FELISV_DICT` 再用。

    **`$ns.field` 点号写法不支持**（试过三条路都不行，别再试）：改 `SYSVAR` 正则加 `\.`
    会让方法调用 `$s.upper()` 被整串吞掉（78 个回归挂 16 个）；HareParse 的 DFA 不支持
    `(?!...)` 前瞻，会被当字面量展开成巨型 DFA；`VarReader` 执行期解析拿不到点号，
    因为词法层已经截断。唯一可靠写法是 **dict + 下标** `$sensor["us0"]`。

    **行首 `$` 赋值已可用**（2026-11-30 修）：`cmd_runtime.cpp` 的 `textStart()` 原来只接受
    `[a-zA-Z_]`，行首 `$` 被当成非文本字节丢弃，`$x := 5` 到达引擎就变成 `x := 5`，
    报 `unknown command: x`（看不到任何关于 `$` 消失的线索）。现在 `textStart()` 接受 `'$'`，
    直接写即可，**不需要任何前缀**：

    ```
    $x := 5                 → 赋值成功
    echo {$x}               → 5
    $d := $sensor["us0"]    → 把超声波距离取到 $d
    $b := $d * 2            → 21.6552
    ```

    排查记录：曾试过用反引号前缀绕过，**失败**——反引号不在 `[a-zA-Z_]` 里，同样被丢弃；
    又试过在引擎 `FL_Input()` 里剥 `x ` 前缀，能工作但不必要。正确的位置是协议层的
    `textStart()`，改一行就够。**不要再去加前缀**，那是绕路。

    新增能力走五步：写 ``Script_Xxx`` → 加进 ``s_ScriptFuncs[]`` → 补 ``bindstub`` 桩头 →
    补 `test_bind.c` 断言 → `bash Project/Simulation/build_bind.sh`。

41. **脚本语言扩展：函数、遮蔽、`global`、`drop`/`gc`**（2026-11-30，**全部已上机验证**）

    **用户自定义函数已可用**，但只支持**一层嵌套**：

    ```
    func f($x){ return $x * 2 }; $r := f(5); echo {$r}    → 10
    func g($n){ return $n + 100 }; $q := g(1); echo {$q}  → 101
    ```

    **递归不可用**（已知限制，不是 bug）：`CallHandler` 执行函数体时要再 `Compile`
    一次，需要第 3 个编译器槽，而 192 KB RAM 只放得下 2 个（每槽约 30 KB：
    `Inst_T[96]` 3.3 + `CFrame_T[6]` 5.4 + 文本池 4 + `ExprCode_T[32]` 12.8 + 句柄）。
    实测 `func h($n){ if($n<=1){return 1}else{return $n*h($n-1)} }; $r := h(5)` 返回 0。
    **不要把返回 0 当成逻辑错误去调**——是槽位不够，加槽就要动别处的 RAM。

    **`FL_ALLOW_USER_FUNC`（`felis_config.h`）**：置 0 时 `func` 声明在编译期被拒，
    报 `func is disabled in this build (FL_ALLOW_USER_FUNC=0)`。**只关语言特性、不省 RAM**
    （函数表和编译器槽照旧分配），内置 C 函数不受影响。两种取值都编译通过、行为已验证。

    **变量遮蔽**：函数体内 `$x := ...` 只活到函数返回，不污染调用者。靠
    `VarSnapshotTake`/`VarSnapshotRestore` 实现，快照在**堆**上（`VarSnapshot_T` 约
    400 B，放栈上叠加 8 层调用会爆 12 KB 栈）。

    **`global` 关键字**（照 Python 语义）：`func w(){ global $gg; $gg := 99 }` ——
    被声明的变量豁免返回时的回滚，赋值穿透到调用者。`ctx->globals[]` 记录本层声明，
    退出时按 `gsave` 恢复，所以不会泄漏到兄弟作用域。

    **`drop` / `gc` —— 手动释放**（`$sensor` 这类系统变量不受影响）：

    | 命令 | 作用 |
    |---|---|
    | `drop("x")` | 释放变量 `$x`，返回 1（存在）/ 0 |
    | `drop("f")` | 删除用户函数 `f`，返回 1 / 0 |
    | `drop("funcs")` | 清空所有用户函数，返回删除数 |
    | `gc` | 清本通道所有变量 + 所有用户函数 |
    | `gc stat` | 只读池统计，不清 |
    | `gc reset` | **把整个内存池重置到开机状态** |

    `drop()` 收的是**名字字符串**，不是值：`drop($x)` 会把 `$x` 求值后传进去，报错。
    只清当前通道——每个 COM 口有独立变量表。`$?` `$#` `$stdio` `$stderr` 和
    `ScriptBind_Init()` 注册的 C 函数**永远不被清**（它们是语言面，不是数据）。

    **`gc reset` 必须配 `FL_SetResetCallback()`**（2026-11-30 实机踩坑）：重置会作废
    池里所有对象，而 `script_bind.c` 用静态变量 `s_Sensor`/`s_Chassis`/`s_Status`
    **长期持有** `$sensor`/`$chassis`/`$status` 三个 dict。不重建的话 `ScriptBind_Tick()`
    每 20 ms 继续往悬垂指针写，堆被踩坏，症状是后续命令报
    `[CALL] name=[] nn=0` / `unknown function:`（函数名读成空串），池显示
    `live=9096 B in 5 blocks` 这种畸形状态。`ScriptBind_Init()` 里已注册
    `FL_SetResetCallback(Bind_CreateVars)`，**新增任何长期持有池内指针的模块都要照做**。

    **压力测试基线**（2026-11-30 实机，COM7，可作为回归判据）：纯 `echo` 1000 次、
    `$r := f(5)` 1000 次、混合 1000 次，各 13 秒左右，全程 `ping` 有响应，
    **池 `live` 前后都是 2976 B**（累计 2821 次分配、peak 10688 B 不变）——
    出现偏移就是新增了泄漏。测的时候每 100 条 `ping` 一次并丢弃回显，
    否则接收缓冲堆 `hi` 会被误判成"设备挂了"。

    **两个已修的致命 bug（别再引入）**：

    1. **`bc` 数组越界**：`ExprCode_T bc[]` 从 `FL_PROG_MAX`(96) 缩到 `FL_BC_MAX`(32)
       省内存后，`CompilerFree` 和预编译循环仍用 `c->codeCap`(96) 当上界，越界写
       64 × 400 B ≈ 25 KB，**直接段错误**（`0xC0000005`），表现为"只要含 `func` 加调用
       就整个程序无输出"。已加独立字段 `Compiler_T.bcCap`，三处循环全部改用它；
       超出 `bcCap` 的指令 `ins->bc` 保持 -1，自动回落动态求值，功能不丢。
       **凡是有容量上限的数组，容量字段必须独立，不能借用 `codeCap`。**
    2. **`FL_Check` 漏释放编译器槽**：编译失败路径原本直接 `return`，没调
       `CompilerFree`，每次失败泄漏一个静态槽。`FL_Check` 在每次 `FL_Execute` 之前都跑，
       两次失败就把槽耗光，之后所有调用报 `expression error`。现在成功和失败两条路径
       都调 `CompilerFree`，且 `funcSnap`（`FL_FUNC_MAX × 480 B` ≈ 7.7 KB）放在**堆**上
       ——它曾经是栈数组，占了 12 KB 栈的一大半。

    **编译器存储已全部静态化**：`CompilerStore_T` 里有 `code`/`frames`/文本池/`bc`/
    `Compiler_T` 本体，`CompilerAcquire()` 借、`CompilerRelease()` 还，顶层命令不再碰池。
    这是为了消除 TLSF 池碎片化——`Inst_T[96]` 那种 13.8 KB 的大块反复申请释放，和 dict/
    字符串小块交错后 `CompilerInit()` 会返回 NULL。**槽用尽时现在会打印
    `no compiler slot free`，不再静默失败。**

    `gc reset` 在 `s_CallDepth != 0` 时**拒绝执行**——函数正在跑时它持有编译器和变量快照，
    重置会把它们抽走。

42. **字符串命令的执行已与收包解耦（2026-12-01，实机验证）**

    **原来是一个任务干两件事**：`Cmd_Task` → `CMD_Task()` → `CMD_PortProcess()`
    里内联调 `CMD_StrProcess()` → `FL_Input()`。脚本不返回，`Cmd_Task` 就出不来，
    于是 UI、按键、IMU 跟着一起停。

    **现在拆成两个任务**：

    | 任务 | 职责 | 周期 |
    |---|---|---|
    | `Cmd_Task` | 收串口、广播、清理统计 | 10 ms |
    | `Felis_Task` | 从队列取一条命令行交给 `CMD_StrProcess()` 执行 | 队列空 20 ms，有货 0 |

    队列在 `cmd.c`，8 槽 × 256 B = 2 KiB。`CMD_RuntimeStringLine()` 只入队不执行，
    满了回 `busy` 并**立刻 flush**。

    **实测**：脚本跑 900 次 while 期间，底盘节拍仍是 20001 µs（基线 20000），
    UI / 按键 / IMU 全部正常；期间连发 10 条 `ping` 全部回 `pong`。

    **三个踩出来的坑（别再犯）**：

    1. **`busy` 必须紧跟 `CMD_IO_Flush()`**。`CMD_PrintErr` 只写缓冲，而
       `CMD_StrProcess()` 每次开头都调 `CMD_IO_Begin()` 清空缓冲，
       不立刻送出去的话这条错误会被下一条命令抹掉。
       症状极具欺骗性：连发 12 条丢了 9 条，**却一条 busy 都没有**。
    2. **入队必须深拷贝**。`CMD_RuntimeStringLine()` 的 `line` 指向运行时临时缓冲，
       只存指针，等 `Felis_Task` 取出来时内容早被下一行覆盖了。
    3. **命令行长上限是 `CMD_STR_BUFFER_SIZE = 256`**（`StringParser` 的 capacity）。
       实测 **249 B 正常、349 B 静默丢弃**。超长时走 `StringParser` 的 `overflow` 回调，
       原来只把 `stats.stringOverflows` 加一，用户侧完全看不到 —— 现象是「长脚本发过去没反应」，
       极易误判成语法错。现已改为回 `line too long (max 255 bytes)`。
       **写长脚本时注意分行**，不要指望一行塞下几千字节。

    **指令预算 `FL_SetExecLimit()`**（`felis_engine.c`）：

    ```c
    FL_SetExecLimit(CMD_SCRIPT_EXEC_LIMIT);   /* CMD_StrProcess 里，默认 200000 */
    FL_Input(comX, str);
    FL_SetExecLimit(0U);                      /* 执行完清零 */
    ```

    全局共用一份预算，嵌套帧（`CallHandler` 再进 `RunCode`）**不重置**，
    耗完即中止整条命令。`0` = 不限制，与旧版本行为一致。
    **它不是 `FL_LOOP_ITER_MAX` 的替代**：后者数的是向后跳转次数（1000 次），
    每个 `RunCode` 帧各一份，嵌套调用能绕过。两者并存，前者兜总时长，后者兜单帧循环。
    实测 `while($k >= 0){...}` 这类死循环被 `FL_LOOP_ITER_MAX` 在 **0.06 秒**内掐掉。

    **没有做的**：钩子**不**驱动 `Task_Loop()`。拆分之后调度器本身就保证其它任务在跑，
    手动跑任务循环只会引入 `Cmd_Task` 重入和 `isIdleFlag` 被改写的风险，收益为零。

43. **看门狗（IWDG）—— 已上机验证会咬（2026-12-01）**

    超时 **3 秒**（`WATCHDOG_TIMEOUT_MS`），预分频 32、重装 2999。
    `HAL_IWDG_MODULE_ENABLED` 已开启，`stm32f4xx_hal_iwdg.c` 已加入编译。

    **喂狗点只有一个**：调度器的 IDLE 钩子。

    ```c
    /* run_tasks.c 的 RunTasks_Init() 末尾 */
    Task_SetIdleCallback(Watchdog_Feed);
    ```

    `Task_Loop()` 里 `isRunning == 0` 时触发（`simple_task.c` 唯一置位 `isIdleFlag` 的地方）。
    任一任务卡死出不来，`isRunning` 恒为 1，钩子不被调用，狗必然咬。

    **`Watchdog_Init()` 放在 `main()` 的 `Timer_TickInit()` 之后、`while(1)` 之前**，
    不能放 `Board_Init()`：那时任务表还没建，钩子无从注册，一启狗就会因为没人喂而复位。

    **必须记住的四点**：

    1. **不要在其它任务里调 `Watchdog_Feed()`**。那样任一个任务卡死都发现不了，
       看门狗退化成"只会数数的哑巴"。唯一合法例外是 `Param_Save()`。
    2. **`Param_Save()` 擦 Sector 7 前、后各喂一次**。擦除期间 CPU 取指挂起约 1 秒，
       IDLE 钩子不会被调用；3 秒窗口被吃掉三分之一，不补喂的话 `param save` 会让板子重启（约束 16）。
       **不要**在擦除过程中反复喂，那会把这段变成保护盲区。
    3. **调试必须能暂停**：`Watchdog_Init()` 内置 `__HAL_DBGMCU_FREEZE_IWDG()`，
       不冻结的话打断点板子就复位，完全没法调。
    4. **`Watchdog_Init()` 里必须尽早抓 `RCC->CSR`**。复位标志读后清零（RMVF），
       晚读就被别处清掉了，再也判不出"是不是狗咬的"。

    **F4 的 IWDG 没有 Window 字段**（那是 F7/H7 的），`IWDG_InitTypeDef` 只有
    `Prescaler` / `Reload`。F4 的窗口功能做在 WWDG 上，本工程用不到。

    **实测记录（2026-12-01，COM7）**：

    | 场景 | 结果 |
    |---|---|
    | 正常跑 10 秒 | 不复位，`wdt` 的喂狗计数从 489535 涨到 2884138 |
    | `wdthang` 卡死主循环 | **约 3 秒后自动复位**，`wdt` 报 `本次复位: IWDG` |
    | `param save`（擦 Flash 1 秒） | 不复位 |
    | 脚本跑 900 次 while | 不复位 |

    **两个诊断命令**：

    ```
    wdt      看门狗状态、喂狗次数、本次复位原因
    reboot   软件复位（NVIC_SystemReset），`wdt` 随后报 "本次复位: SOFT"
    ```

    **`reboot` 的前身是 `wdthang`**：那个命令靠 `for(;;)__NOP();` 卡死主循环，
    等 3 秒让看门狗咬。看门狗"该咬会咬"已经验证过（上面实测表第 2 行），
    所以这个命令改成了一般的重启工具，用途是"把板子重启一下"，不再绕道看门狗。

    ⚠️ **复位前要发提示，必须用 `UART_SendStringImm()` 而不是 `CMD_Printf` + `CMD_IO_Flush()`**。
    `Flush` 只是把缓冲交给 `UART_SendArray()` 排进 TxFIFO，由 `UART_ProcessTx()`
    在后续主循环里推进；而复位后主循环再也不转，队列里的字节一个都发不出去。
    实测：`CMD_Printf + Flush + DWT_DelayMs(10)` 时 PC 端**收不到任何提示**；
    换成阻塞式的 `UART_SendStringImm()` 后 13 字节正常送达。
    **凡是"发完就要复位/停机"的地方都适用这条。**

44. **仓库只收源码、文档和必要脚本，中间产物与可执行文件一律不入库**（2026-12-01）

    **已清理的历史问题**：`Project/Sim` 改名为 `Simulation` 时，`.gitignore` 里
    对应的几条 `Sim/*.exe` 规则失效了，导致 **5 个 exe（约 920 KB）被提交进仓库**，
    连同 `oled_capture/_shot_tmp/` 下 26 个临时 BMP（约 620 KB）。
    已用 `git rm --cached` 从索引移除（**磁盘文件保留**），并修正 `.gitignore`。

    **现在的规则**：

    | 类型 | 规则 |
    |---|---|
    | 所有可执行文件 | `*.exe`（全局） |
    | 模拟器产物 | `Project/Simulation/**/*.exe`、`Project/Simulation/*.exe` |
    | 旧路径兜底 | `Project/Sim/*.exe`（防旧 clone 残留被重新提交） |
    | 抓屏中间产物 | `oled_capture/out/`、`oled_capture/out[0-9]*/`、`oled_capture/_shot_tmp/` |
    | 编译中间件 | `*.o *.d *.elf *.bin *.hex *.axf *.map *.lst *.crf *.dep *.lnp` |

    ⚠️ **改目录名时必须同步改 `.gitignore`**。这次的根因就是改名后没回头检查规则，
    而 git 对"规则失效"没有任何提示 —— 文件会被静默提交，等仓库变大才会发现。
    改名后跑一次 `git status --porcelain` 看有没有意外的二进制类文件冒出来。

    ⚠️ **工具产出的中间目录要用固定名字并写进 `.gitignore`**。
    `oled_capture/_shot_tmp/` 一开始没被忽略，每次抓屏都往里塞 26 个 BMP。
    新增任何"导出/缓存/临时"目录时，同一次改动里就把忽略规则加上。

    **验证忽略规则是否真的生效**（新建一个文件，看 git 认不认）：

    ```bash
    git check-ignore -v path/to/file    # 有输出=被忽略，无输出=会被提交
    ```
---

## 5. 代码规范（照搬 H743 工程）

1. 静态全局 `s_` + 大驼峰；外部全局 `g_` + 大驼峰。
2. 结构体/枚举/联合体：大驼峰 + `_T`，typedef 保留 `__` 前缀（`typedef struct __Xxx_T {...} Xxx_T;`），
   枚举值全大写下划线。
3. 函数 `模块名_动宾短语`，**下划线不超过 2 个**（`Motor_SetPWM`、`UART_SendArray`）。
4. 宏全大写 + 下划线；文件名小写下划线；文件夹首字母大驼峰；缩写可全大写（`BSP_GPIO_ClkEnable`）。
5. 形参/局部变量小驼峰；函数指针以 `Callback` 结尾。
6. **函数文档注释只写在 .c 里**：
   ```c
   /**
     * @brief  作用...
     * @param  参数...
     * @retval 返回值...
     * @note   说明...
     */
   ```
7. 头文件顺序：引用 → `extern "C"` + `__cplusplus` → 宏 → 枚举/结构体 → 函数声明 → 外部变量。
8. **注释写在代码段内**，每个代码组有说明，组间空行。GBK 里没有 `⚠`，不要用 emoji。
9. **指针判空写 `if (ptr != NULL)`**，不写 `if (ptr)`。

硬件层统一写法：

```c
BSP_GPIO_Init(port, pin, OUT_PP);
BSP_GPIO_InitEx(port, pin, OUT_AF_PP, GPIO_AF7_USART1);
BSP_GPIO_WritePin / ReadPin / TogglePin
BSP_GPIO_ClkEnable(GPIOx);  BSP_TIM_ClkEnable(TIMx);
BSP_USART_ClkEnable(USARTx); BSP_DMA_ClkEnable(DMAx);
BSP_NVIC_Init(IRQn, preemption, sub);
Assert_Failed(__FILE__, __LINE__);
```

`GPIO_MODE_T`：`IN_U / IN_D / IN_F / OUT_PP / OUT_OD_* / OUT_AF_PP / OUT_AF_OD_* / ANALOG / IT_F / IT_R / IT_F_R`

风格样本：`Board/Hardware/bsp_led.c`、`bsp_beep.c`、`Board/System/bsp_dwt.c`、`bsp_fifo.c`。

---

## 6. 构建 / 烧录 / 回归速查

```bash
# 全量编译 + 链接 → Project/CMake/obj/firmware.elf
#    优化级别：build_check.sh 用 -O1，Keil 侧 <Optim>2</Optim> 对应 -O1
#    （MDK 的 <Optim> 是 1 基：1 = -O0，2 = -O1，别想当然）。
#    两侧保持一致只是为了方便比对尺寸与行为；-O0 下功能同样实测正常，
#    不存在"必须 -O1 才能跑对"的依赖。
bash Project/CMake/build_check.sh

# SWD 烧录（CMSIS-DAP）
/d/OpenOCD/xpack-openocd-0.12.0-7/bin/openocd.exe \
  -s /d/OpenOCD/xpack-openocd-0.12.0-7/openocd/scripts \
  -f Project/CMake/openocd_daplink.cfg \
  -c "program Project/CMake/obj/firmware.elf verify reset exit"

# 探针掉线兜底：COM7 串口 ISP（8E1，AN3155）
# ⚠️ build_check.sh 只产 elf，isp_flash.py 烧的是 bin，必须先转换，
#    否则烧进去的是上一版固件且没有任何报错
/c/Keil_v5/ARM/ARMCLANG/bin/fromelf.exe --bin -o Project/CMake/obj/firmware.bin Project/CMake/obj/firmware.elf
python Project/CMake/isp_flash.py COM7 115200

# 回归
bash Project/Simulation/build.sh && python Project/Simulation/test_sim.py  # PC 模拟：输出分离 6/6
python Project/CMake/cmd_verify.py COM7       # 命令 23/23
python Project/CMake/uart_dma_verify.py COM8  # 串口 DMA 6/6
python Project/CMake/imu_verify.py COM8
python Project/CMake/att_probe.py COM7        # 姿态/磁力计：模式、磁场、总线扫描
python Project/CMake/att_probe.py COM7 9 10   # 切 9 轴并采样 10 帧
python Project/CMake/magcal_probe.py COM7      # 磁力计标定全流程（需真的把车转两圈）
python Project/CMake/magcal_probe.py COM7 check # 只查参数区与磁力计状态，不标定
python Project/CMake/speed_verify.py COM7 read       # 只读：ping/ver/param/motor
python Project/CMake/speed_verify.py COM7 flash      # 参数区 save→default→load 往返
python Project/CMake/speed_verify.py COM7 calibrate  # 死区扫描 + 增益标定（车轮架空）
python Project/CMake/speed_verify.py COM7 drive      # 低速跟随与转向验证
python Project/CMake/verify_enable.py COM7     # 拨 PD3，量电平翻转延迟与「切换」计数增量
```

编译判据：`Total: 137, Failed: 0`。烧录后先跑 `read`，`motor` 的「间隔」字段应稳定在
20000 µs（抖动 ≤ 10 µs）——这是 TIM7 硬实时节拍正常的标志，偏离说明有任务占用了节拍裕量。

手柄：BT10 模块配对 RC500 后，在 COM7 控制台发 `pad`，应显示「已连接」且「有效帧」持续增长，
推动摇杆时 LX/LY/RX/RY 随之变化。若一直「无数据」，先查 TX/RX 是否插反。

姿态：`att` 应显示「运行」，静置时 roll/pitch 在 0 附近抖动不超过 0.5 度。
`att 9` 应打印「已切换到 9 轴模式」，随后 `att` 里磁力计为「可用」并多出一行磁场，
yaw 应立即稳定在新值而不是慢慢爬过去。`i2c` 扫描应同时看到 `0x0C` 与 `0x68`——
只有 `0x68` 说明磁力计旁路没打开（见约束 28）。

- 串口映射：**`COM8` = 代码 `COM4` (USART3/USB3)**，**`COM7` = 代码 `COM1` (USART1/USB1)**。
  板载 CH9102F 在设备管理器里是 `USB\VID_1A86&PID_55D4`；`ATK_20210914` 是 DAPLink 的虚拟串口，
  **不是板载串口**，别和代码里的口混淆。
- ⚠️ COM7 带一键下载电路（`DTR→NRST`、`RTS→BOOT0`），脚本打开串口后必须立刻
  `rts=False; dtr=False`，否则芯片被送进系统 bootloader（PC 落在 `0x1FFFxxxx`）。
- 烧录环境：OpenOCD xPack v0.12.0-7 在 `D:\OpenOCD\`，探针 `ATK-HS-V3-CMSIS-DAP`。

---

## 7. 当前完成度

**已在实物上验证**（时钟 168 MHz、DMA+FIFO 串口零错位、超声波 25/10 cm、
电池 11499 mV / 万用表 11500 mV（见第 11 项）、
OLED 180° 旋转、4 路按键四类事件、蜂鸣器 3 声、舵机 ID 1~5 行程标定、WS2812/前照灯、A/B 电机与编码器、
ICM20948 @0x68 且 1 g 落在 Z 轴、**PD3 使能开关与 PE0 急停**、**BT10 + RC500 手柄**）
——逐项证据见 `doc/02-bsp-architecture.md`。

**已经在代码里但没有实机验证**（两块，验收清单见下面第 12 项）：
差速底盘闭环（`bsp_chassis.c`）、ROS 下位机接口（HEX 0x05/0x06 + 52 字节状态帧 + 距离式看门狗）。

安全输入（`bsp_safety.c`）与手柄（`bsp_gamepad.c`）**已实机验证通过（2026-11-29）**，
它们原本缺的正是"实物上拨一次、按一次"这一步：PD3 使能开关 100 ms 采样、PE0 急停 5 ms 采样、
三态锁存与长按 1.5 s 解除、电机输出总闸，以及 BT10 与 RC500 的配对链路和摇杆接管。

**参数存储（`bsp_param.c`）同样未实机验证**。上电先敲 `param` 看是否报"Flash 无有效数据"，
再 `param save` 看是否回读通过，断电重上电后 `param` 应报"Flash 有效"。
注意首次写会擦除 Sector 7，写入期间约卡 1 秒且电机被强制停下。

**差速底盘测速与速度环（`bsp_chassis.c`）已写未验**。上机后按这个顺序看：

1. `motor`（不带参数）先看静止时两轮速度是否接近 0，噪声有多大。
2. 架空轮子 `motor 0.1 0`，看实测速度正负是否与指令一致 → 不一致改 `encoderSign`。
3. 落地 `motor 0.1 0`，看稳态误差，再调参数区 `speedKp` / `speedKi`。
4. `motor 0 0.5` 看两侧轮速是否等值反向，验证轮距 0.170 m 是否合适。

**下一步（第 1~6 项按需，不要自作主张；第 7 项已明确要做，是下周 ROS 包的硬前置）**

> 2026-12-16 补充：第 7 项的 ROS 上位机侧已经编写完成，代码在顶层 `ROS2/`：
> Rust 协议核心 + Python 桥接节点 + URDF + bringup + slam/nav2 配置。
> 宿主机验证：Rust 8/8、Python 12/12、假固件端到端 9/9；**RDK X5 实机尚未联调**。
> 需要动上位机时先读 `ROS2/README.md`，不要再按「上位机尚未开始」处理。

1. ~~按键事件接业务~~ **已完成**（2026-11-29，只改了 `App_KeyPoll()`，见下面第 8 项）。
2. ~~底盘标定（跑 2 m 卷尺核对里程）~~ **已取消，移交给 SLAM 阶段（2026-11-30 用户决定）**。
   理由：里程计刻度的最终判据是**地图闭合误差**，不是卷尺量 2 m —— 激光 SLAM 建图跑一圈，
   偏差多少一目了然，比现在停一次车、量一次绳精确得多；而且那时才知道误差该算在轮径上，
   还是算在轮距或打滑上。**不要再去跑这个测试，也不要因为「B6 没做」就认为底盘不可用。**
   保留的既有结论：`deadZone` 不做（保持 0，前馈不启用）；`countsPerMeter = 5841.9`、
   `wheelBase = 0.170 m` 是标定值，**不是占位符，别去「重新标定」**（见第 12 项开头）。
   速度环 `speedKp` / `speedKi` 保持默认 100 / 400，跟不上再手工调。
   ⚠️ 改完机械常数仍必须 `param default` + `param save`，否则 Flash 旧值继续生效（约束 35）。
3. ~~IMU 周期采样 + 姿态解算~~ **已完成**（`Attitude` 普通任务 20 ms，6/9 轴双模式，见 02 §9.15）。
   剩下：① `ATTITUDE_MOUNT_YAW_DEG` 精标到 0.1 度（现在 180 度整数，余下约 5.7 度是磁北/真北差）；
   ② 磁力计标定**已实现但未跑出合格结果**（`att magcal`，需人把车水平转满两整圈）。
   注意：用户计划 odom 航向走**卡尔曼融合**，所以 9 轴动态精度不阻塞主线。
4. ~~恢复 C/D 四轮~~ **不做**：用户已确认就是二轮差速（见 §2）。
5. CAN：暂不做，`BSP_CAN_ENABLE = 0` 保持。
6. RTOS：暂不做。裸机调度节拍抖动已做到 2 µs，没有明确需求不必换。

7. **ROS 下位机接口 —— 代码已实现（2026-11-29），未上机**（ROADMAP 里的硬前置，已落地）
   合计不到 300 行，接口面全部现成（`Chassis_SetVelocity` / `Chassis_GetState` /
   HEX 的帧+CRC+64 位时间戳 / `CMD_OutputData` 广播机制），不需要新设计结构。
   实际改动：`bsp_chassis.c/.h`（控制源 + 看门狗 + `Chassis_ApplyTarget` 抽取）、
   `cmd_user_hex.c`（0x05 设速度、0x06 查询、广播帧 12→52 字节）、`cmd_config.h`（两个新错误码）、
   `cmd_user_string.c`（`motor` 回显控制源/看门狗）、`Project/CMake/cmd_verify.py`（断言改 52 + 两条新用例）。
   编译通过（137 单元 0 失败），**验收清单见第 12 项 E 组**，四条一条都没跑过。

   **7.5 命令集第二轮：0x07~0x0E（2026-11-29 晚补齐，已烧录逐条实测通过）**
   第一轮只做到"能控底盘 + 能读状态"，机构（机械臂/爪）和外设还只有字符串命令，
   ROS 侧够不着。这一轮把 BSP 已有的能力整体搬到 HEX 上，**没有新增任何硬件依赖**：

   | 命令 | 功能 | payload | 说明 |
   |---|---|---|---|
   | `0x07` | 机械臂移到 (x,z) | 8B `>f` xMm + `>f` zMm | 软限位由 `Arm_MoveTo()` 判，不重复写一遍 |
   | `0x08` | 机械臂回零 | 空 | 大幅度动作，调用前清场 |
   | `0x09` | 夹爪开合 | 1B 0~75 % | 超 75 **拒绝**而不是夹到 75，避免硬顶机械限位 |
   | `0x0A` | 夹爪旋转 | 4B `>f` 度 | 等价 `arm spin`，爪尖沿弧线动 |
   | `0x0B` | 里程/航向清零 | 空 | 等价 `motor clear`，**不停车**，可在行驶中重设原点 |
   | `0x0C` | 安全与底盘诊断 | 空 → 20B DATA | 见下方布局 |
   | `0x0D` | 外设控制 | 5B `[dev][p1][p2][p3][p4]` | 蜂鸣/前照灯/尾灯颜色/尾灯模式 |
   | `0x0E` | 设置广播周期 | 2B `>H` ms | 0 = 关；非 0 夹到 ≥10 ms；与字符串 `bcast` 共用状态 |
   | `0x0F` | **紧急停车** | 空 | 底盘速度清零、切回 LOCAL 源、中止校准；**不吃安全闸** |

   **0x0C 的 20 字节**（现场判"车为什么不动"的第一站）：
   `0..3` uint32 标志位（bit0 硬件使能 / bit1 急停锁存 / bit2 软件使能 / bit3 控制源 HOST /
   bit4 参数区有效）；`4..7` 急停次数；`8..11` 看门狗次数；`12..13` 看门狗阈值 ms；
   `14..15` 静默 ms；`16..17` 广播间隔 ms；`18..19` 急停长按门限 ms（常量 1500）。

   **新增错误码 `CMD_HEX_ERROR_ARM_BASE = 0x10`**：机械臂失败时回 `0x10 + ArmStatus_T`
   （0x10~0x18），上位机能区分「x 太小会撞车体」「超出可达半径」「大臂/肘/腕超限」，
   不用去解析字符串日志。这是这一轮唯一"值得单独设计"的地方 —— 统一回 0x05 参数错
   会让上位机没法做自动重试。

   两个刻意的取舍：
   - **机械臂四条不吃电机安全闸**，与字符串 `arm` 一致。急停设计上只锁底盘电机、不断舵机
     （`Servo_StopAll()` 会让臂自由下落，比保持更危险，见约束 14）。要让臂停用 `0x08` 或断电。
   - **没有做"远程解除急停"**。有人按下急停说明现场有危险，一键远程解除会让车和臂
     同时动起来。急停只能靠长按 1.5 s 解除，这个物理动作本身就是二次确认。

   尾灯走 `RearLight_SetColor()` 而**不是** `WS2812_SetAll()`：后者会被 20 ms 的自动模式
   任务立刻覆盖，现象是"设了颜色一秒就没了"。这类"两个消费者抢同一个外设"的问题
   在加命令时最容易踩。

   **实测记录（2026-11-29 晚，COM7 烧录后）**：
   - `cmd_verify.py` **23/23 通过**（0x0C 的 flags 读出 `0x15` = 硬件使能+软件使能+参数有效，
     位定义与字节序都对；0x0E 开 50 ms 后 1.2 s 收到 19 帧 0x04，发 0 后归零）
   - `0x09` 爪 0/75/50 % 全通，发 200 回 `0x05`
   - `0x0A` 腕 +30 / -45 / 回 0 全通，发 120 回 `0x17`（= 0x10 + `ARM_ERR_WRIST`）
   - `0x0D` 四类设备全通，非法 dev 回 `0x05`
   - `0x07` 移动 (160,200) 成功，`arm` 回读 `X=160 Z=200 姿态15° 肩30.9 肘63.3 腕-42.7`；
     `0x08` 回零后回到 `X=0 Z=360`。逆解→下发→位姿记录整条链无误

   **7.1 控制源双模式（硬要求）**
   用户可能根本不用上位机（手敲 `motor`、手柄遥控、跑标定），所以看门狗不能无条件开。
   新增控制源枚举，挂在 `bsp_chassis.c` 内部：
   ```c
   typedef enum { CHASSIS_SRC_LOCAL = 0, CHASSIS_SRC_HOST = 1 } ChassisSource_T;
   ```
   - 字符串 `motor` / 手柄 / 标定 → 走原 `Chassis_SetVelocity()`，置 `LOCAL`，**不启用看门狗**
   - HEX 0x05 → 新增 `Chassis_SetHostVelocity()`，置 `HOST` 并刷新本地时间戳
   - **看门狗触发后必须切回 `LOCAL`**，不能停在 `HOST`；否则上位机恢复发帧的瞬间车会猛地
     按最后一帧速度冲出去，比不刹车更危险

   **7.2 距离式通信看门狗（硬要求：不看时间，看还能跑多远）**
   用户明确要求「留足 1 m 的前进余量」，所以超时阈值按速度反算，不是固定时间：
   ```c
   #define CHASSIS_HOST_GUARD_DISTANCE_M  0.7f   /* 超时窗口内允许的位移，留 0.3 m 给滑行 */
   #define CHASSIS_HOST_GUARD_MAX_MS      2000U  /* 低速兜底上限 */
   #define CHASSIS_HOST_GUARD_MIN_MS      150U   /* 下限，给上位机留出发送周期 */
   timeout_ms = GUARD_DISTANCE_M * 1000 / v   /* v 取 max(|目标线速|, |实测线速|) */
   ```
   数值感：v=1.0 → 700 ms；v=0.5 → 1400 ms；v→0 → 撞上限 2000 ms。
   （设计时想的是 1.0 m，落地时按下面这条警告保守取了 0.7 m —— 代码里是 0.7，别照 1.0 去对。）
   ⚠️ **时基必须用本地 `Timer_GetUsTicks()`**，不要用 `packet->timestampMs`——那是上位机
     填的，上位机时钟一跳就会误判。
   ⚠️ `Chassis_Stop()` 是断输出高阻滑行，车还会走一段。所以「1 m」只约束超时窗口内的位移，
     真实总位移还要叠加滑行距离；保守做法是按 0.7 m 设计窗口，留 0.3 m 给滑行。
   触发次数要累计，`motor` 命令能读出来，否则现场出问题没法判断是通信问题还是控制问题。

   **7.3 HEX 0x05 设置速度**
   `funcId = 0`，data 8 字节：`offset 0..3` = `float lineMps`，`offset 4..7` = `float angularRps`。
   内部顺序：限幅（`CHASSIS_MAX_LINEAR_MPS` / `CHASSIS_MAX_ANGULAR_RPS`）→ 检查
   `g_MotorEnableFlag && Safety_IsMotorEnabled()` → `Chassis_SetHostVelocity()`。
   安全闸没开就回错误码，不要静默忽略。

   **7.4 状态帧布局：0x04 广播帧扩展，与 0x06 查询共用一套**

   用户要求把 odom 直接**并入 HEX 广播消息内部**，不单独开一条命令。所以：

   - **0x04 周期广播帧**：从 12 字节扩到 **52 字节**，前 12 字节原样不动（超声波/电池/
     时钟/运行时间，旧解析代码继续有效），后面追加 40 字节 odom + 姿态
   - **0x06 查询**：`funcId = 0` 时回**同一份 52 字节**，布局与广播帧完全一致
   - 好处：ROS 侧只写一套解析；上位机 `bcast 50` 就是 20 Hz 的 odom 流，不必轮询

   | 偏移 | 字段 | 单位 |
   |---|---|---|
   | 0..11 | 原有状态（前超声波 / 后超声波 / 电池 / 时钟 / 运行时间） | 不动 |
   | 12 | `odomX` | m |
   | 16 | `odomY` | m |
   | 20 | `odomYaw` | rad，逆时针为正 |
   | 24 | `linearMps` 实测 | m/s |
   | 28 | `angularRps` 实测 | rad/s |
   | 32 | 左轮速 | m/s |
   | 36 | 右轮速 | m/s |
   | 40 | IMU `yaw` | 度 |
   | 44 | IMU `roll` | 度 |
   | 48 | IMU `pitch` | 度 |

   改动集中在 `cmd_user_hex.c` 三处：`s_HexSendArray[16]` 扩到 **64**、
   `CMD_HEX_STATE_LENGTH` 由 12 改 52、`CMD_HexShow()` 里追加那 40 字节。
   ✅ `CMD_HexShow()` 同时服务 0x03 与 0x04（命令表里两者都指向它），改一处两边同时生效。
   ✅ `CMD_OutputData()` **不用动**：它发的是 `dataLength = 0` 的触发帧，真正组帧在 handler 里。
   ⚠️ `Project/CMake/cmd_verify.py:128` 有 `length == 12` 的**硬断言**，扩帧后回归会直接失败，
      要同步改成 52。这条最容易漏，改完看起来像"改坏了"，其实是断言没跟上。
   带宽账：52 字节数据成帧约 66 字节 ≈ 5.7 ms @115200。20 Hz（50 ms）占 11%，很宽松；
   50 Hz 会到 29%，不宜上报过密。

   **验收判据（接 ROS 之前必须逐条过，截至 2026-11-29 四条都未跑）**
   1. 手敲 `motor 0.2 0` 车能走，**且不触发看门狗**（双模式生效）
   2. 上位机发 0x05 后停止发送，车在 `1 m / v` 内停下
   3. **直接拔掉 USB**，车必须停（真实断线，比"不发帧"更狠）
   4. `motor` 能看到当前控制源与看门狗触发次数

   其中 1 与 4 已有自动化半程：`cmd_verify.py` 新增了「HOST 生效」与「超时回落 LOCAL」两条用例
   （`motor` 里 grep `控制源` 那行）。但**上位机不再发帧 ≠ 拔 USB**，第 3 条只能手工做。

---

8. **OLED 中文菜单系统 —— 已实现，未上实机**（2026-11-29）

   源码在 `User/`：`gui.c/.h` 框架 + `gui_page.c/.h` 业务；字库 `Board/Hardware/bsp_oled_cn.c/.h`
   （16x16 中文字模 283 字，由 `Project/CMake/gen_cn_font.py` **从源码字面量自动生成**，
扫 `User/*.c/.h` + `Board/Hardware/bsp_arm.c`）。
   驱动侧 `bsp_oled.c` 已并入中文混排 `OLED_ShowStringEx` 与
   `OLED_DrawTriangle/Ellipse/Arc`；旧的五个接口（`OLED_Clear`/`OLED_ShowString`/`OLED_Update` 等）
   签名未动，其它模块不受影响。

   **交互**：UP/DOWN 移动选择或加减数值，ENTER 进入/写入，MODE 单击返回、长按直接回主界面。
   64 像素只放得下三行列表，超过三行自动滚动，标题栏右侧显示「选中项/总数」。
   顶层流转：**开机画面 → 主界面 → 主菜单 → 各功能页**。

   **界面样式规范集中在 `doc/06-oled-ui.md`** —— 栅格、字号、反白做法、组件尺寸、
   首页逐行坐标、宽度账、改 UI 的检查清单都在那里。这里只留几条最容易踩的：

   - 标题带（`y=0..15`）**整条反白**，画在那里的图标会跟着翻转 —— 想要黑框黑填充，
     代码里就得画白框白填充。首页电池图标正是这么用的，改之前先读 `PageHome_Draw()` 的顺序。
   - **6x8 没有中文字模**，首页正文（IP、距离、速度、姿态）只能用英文和数字。
   - 中文字模共 **283 字**，由 `gen_cn_font.py` 扫 `User/*.c|*.h` 的双引号字面量生成
     （外加 `EXTRA_SCAN` 里的 `bsp_arm.c`）。**改了任何上屏文案都要重跑脚本**，
     否则新汉字上电变空心方框 —— 不报错、不崩溃，只是难看。
   - 首页底部 `!!  急停锁定  !!` 正好 128 px 铺满全宽，再加一个字符就溢出。
   - 版本号只有 `Board/System/bsp_version.h` 一份，`ver` 命令与关于页都引用它。

   **IP 与 WiFi 强度只在 RAM**（`User/net_link.c/.h`），掉电回默认 `127.0.0.1` / 无读数。
   由命令注入：

   ```bash
   net                      # IP 192.168.1.50  WiFi -65 dBm (62%)
   net ip <a.b.c.d>         # 逐字符校验四段 0~255，格式错原值不动
   net rssi <-120~-1>       # 负数才算有效读数，>=0 表示"清除读数"
   ```

   RSSI 到百分比是线性映射：-90 dBm → 0%，-50 dBm → 100%（4 格满），
   换模块只需改 `net_link.h` 里的 `NET_LINK_RSSI_FULL/NONE`。

   | 层级 | 内容 |
   |---|---|
   | 主菜单 | 状态监视 / 参数设置 / 标定 / 机械臂 / 系统信息 / 恢复默认 |
   | 状态监视 | 姿态（R/P/Y，标题栏带急停与 6 轴/9 轴标记）、测距、底盘速度与里程；UP/DOWN 三页横切 |
   | 参数设置 | 死区、速度与里程、输出与方向三组共 14 项可编辑参数，共用一个编辑页 |
   | 标定 | 陀螺零偏、底盘速度环、磁力计（只读状态，完整标定仍走 `att magcal`） |
   | 机械臂 | X 坐标、Z 坐标、爪子开合、爪子旋转、全部回中、全部卸力（二次确认）；坐标页 UP/DOWN 一次 10 mm，旋转页一次 5 度，都是 ENTER 才下发 |
   | 系统信息 | 版本与电池、参数存储（ENTER 立即写 Flash）、遥控状态 |

   **上机先验这四条**

   1. 上电出开机画面，1.5 秒进主菜单。屏幕上一旦出现**空心方框**就是字库缺字，
      重跑 `python Project/CMake/gen_cn_font.py` 再编译即可（它会自己扫 `User/*.c` 的字面量）。
   2. MODE 单击返回是否即时。`ProgramTask_Init()` 里已关掉 MODE 的双击使能，
      否则单击要等双击窗口超时才上报，返回手感发钝。
   3. 参数存储页 ENTER 后卡约 1 秒是正常的（擦 Sector 7），之后 `param` 应报「Flash 有效」。
   4. 底盘标定页进页时会先 `AppPad_Disable()`。遥控接管状态下 `Chassis_CalibStart()`
      直接返回 1，界面上只显示「车还在运行」，很容易误判成标定逻辑坏了。
   5. 首页电池、WiFi 两个图标是 `GUI_DrawBatteryIcon()` / `GUI_DrawWifiIcon()` 现画的，
      不占字库。电池百分比按 **3S 锂电**折算（满 12.6 V / 空 9.9 V，
      `gui_page.c` 的 `GUI_BATT_FULL_MV/EMPTY_MV`），换 4S 或铅酸必须改这两个常量。
      电池图标画在反白的标题带里，所以看起来是"黑框黑填充"—— 那是翻转后的效果。
   6. 首页底部那行 `确定=>菜单`（急停时变 `!!  急停锁定  !!`）是唯一入口，
      MODE 长按从任何页面都能回到首页。

---

9. **灯光：前照灯 PWM + 尾灯两种模式 —— 已实现，实机验证过**（2026-11-29）

   **默认全灭**：前照灯 `headlightDefault = 0`，尾灯 `rearLightBright = 0`，
   参数区里两者出厂默认都是 0%，上电不亮，要亮必须显式抬亮度。

   | 灯 | 硬件 | 驱动 | 控制 |
   |---|---|---|---|
   | 前照灯 | PC8/PC9，NMOS 低边 | TIM8_CH3/CH4，1kHz PWM，CCR = percent×10 | `light front <0~100>` / `bright <n>` / 菜单「前照灯亮度」 |
   | 尾灯 | **PC7（默认）/ PB14（改线后可选）**，两颗级联 WS2812 | PC7 走 CYCCNT 绝对时刻；PB14 走 TIM12_CH1 硬件 PWM。GRB 顺序 | `light rear ...` / 菜单「后灯亮度」 |

   **尾灯两种模式**（`Board/Hardware/bsp_rearlight.c`，模式本身存参数区）：

   - `auto`：照搬 H743 工程 `Car_LightStateMachine()`。取**目标速度**（不是实测）判断：
     `|w| > 0.45 rad/s`（≈25°/s）打转向灯、`v <= -0.09 m/s` 亮刹车灯；
     20ms 一拍、20 拍（400ms）亮/400ms 灭交替；转向侧黄、倒车两侧红、
     同时出现时转向侧黄另一侧红。另加一条：**急停锁存时两颗常红不闪**，兼作危险警示灯。
   - `custom`：串口给的颜色常亮，适合氛围灯或固定标识。

   亮度是独立的一层，乘在颜色上，两种模式都吃这个百分比；
   颜色给的是「最亮时的值」，所以亮度 0 时设了颜色也看不见（命令会提醒）。

   ```bash
   light                              # 前照灯比例 + 尾灯模式/亮度/颜色 + 参数区副本
   light <0|1>                        # 前照灯全灭/全亮，只改运行时，不动参数区
   light front <0~100>                # 前照灯 PWM，写参数区 RAM
   light rear mode off|auto|custom    # 尾灯模式
   light rear bright <0~100>          # 尾灯亮度
   light rear rgb <r> <g> <b>         # 自定义色 0~255，顺带切 custom
   ```

   写 RAM 的项要断电保持还得 `param save`；菜单里改「前照灯亮度/后灯亮度」走的是同一条路
   （`Param_Apply()` 统一下发，命令、菜单、参数区不会各说各话）。

   **两个必须知道的实现细节**

   1. `WS2812_WriteAll()` 是 DWT 忙等逐位翻转，发送期间 `__set_PRIMASK(1)` 关全局中断约
      **220 µs**，而 TIM7 节拍只有 1 ms。所以 `RearLight_Emit()` 做了颜色去重：
      算出来的颜色和上次发的一样就直接返回，稳态下不重发。闪烁时每秒最多 2~3 次，
      实测底盘「周期」字段仍稳定在 20000~20002 µs、串口零丢包。
      **不要图省事每 20 ms 无条件 `WriteAll()`**，那会周期性打掉控制节拍。
   2. 尾灯闪烁按「拍」计数，所以单独占一个 20 ms 任务 `Light_Task`，
      不要把它并进 100 ms 的显示任务，否则闪灯频率会跟着变成 5 拍/周期。

---

10. **机械臂：末端 x/z 坐标驱动 —— 已实现，IK 数值已验证，实机目视未确认**（2026-11-29）

    原来「逐个关节给角度」的入口（`GUI_PAGE_ARM_JOINT`、`arm joint ...`）**已全部删除**，
    只保留末端坐标。要动单个关节请直接用 `pulse <ID> <脉宽us>`，别再往 GUI 里加回去。

    **坐标约定（改过一次，务必看清）**：z 以**底座 1 号舵机轴**为 0，**不是地面**。
    地面在 z = -220（=L0），所以 z=0 与肩同高、z>0 才是抬手。
    曾经以地面为 0（范围 0~580），已废弃；`bsp_arm.h`、`bsp_arm.c`、
    `arm_kinematics.py` 三处同步改过，`CMD_StrHome()` 里写死的 "Z=580" 也一起清了。

    **模型常数**（`Project/CMake/arm_kinematics.py` 的实测值，改硬件必须同步这个脚本和 `bsp_arm.h`）：

    ```
    L0=220  L1=105  L2=75  L3=180 mm      L0 现在只用来定位地面（z = -L0）
    theta5∈[0,180]  theta4∈[0,135]  theta3∈[-90,90]
    s2=theta5-90  s3=theta4  s4=theta3    alpha = s4+theta5-theta4
    X_MIN=65 (再往前爪尖撞底座)   X∈[65,350]  Z∈[-220,360]
    ```

    IK/FK 里的 L0 **不再参与坐标平移**：`zw = z - L3·sin(alpha)`，
    `z = zw + L3·sin(alpha)`。把 L0 加回去就等于回到"离地高度"，会整体差 220 mm。

    夹爪姿态 `alpha` **不开放给用户**：`Arm_Plan()` 按 9 档候选
    `{-45,-60,-30,-75,-15,-90,0,15,30}` 依次试，第一个解得出来的就用。
    所以同一坐标可能返回不同的「夹爪 X 度」，那是正常现象，不是抖动。

    ```bash
    arm                 # 当前位姿 + 三关节角 + 爪子开合/旋转
    arm 200 0           # 水平前伸 200mm、与肩同高（上电回中位是 X=0 Z=360）
    arm 200 -220        # 爪尖贴地（地面就是 -220）
    arm grip 60         # 爪子开合 0~75%，只动 5 号舵机
    arm spin 30         # 爪子旋转 -90~90 度，只动 4 号舵机（腕），肩肘不动
    ```

    **夹爪两个自由度单独控制**（2026-11-29 加）：`arm grip <0~75>` 走
    `Arm_SetGripper()`，`arm spin <-90~90>` 走 `Arm_SetWrist()`。
    两个都**只改自己那一路**：`spin` 只写 `s_S4`，肩/肘的 PWM 一帧都不发，
    所以爪尖是在画圆弧（`arm spin 30` 后爪尖从 (0,360) 挪到 (-90,336)），
    这是正常的，不是坐标算错。`spin` 的限幅沿用 `ARM_TH3_MIN/MAX`（θ3∈[-90,90]），
    和 IK 里腕部补偿角是同一个物理舵机，别再单独定义一套范围。

    **单轴范围不等于可达域**，两种翻车方式都实测过：

    - **太高/太远**：`arm 200 500` 的 z 超上限，腕点伸出 L1+L2=180 之外 → 「太远了」
    - **太近**：`arm 80 0` 两个数都在范围内，但 x=80 贴着底座轴又要跟肩同高，
      腕补偿角突破 -90 下限 → 「腕部超限」。同样的 x=80 改成贴地（z=-220）就能到

    实际可达域大约 **x∈[65,350]、z∈[-200,240]**，四个角都是空的。
    `arm` 失败时会明说到底哪里不行（太远了 / x 太小 / 大臂超限 / 肘部超限 /
    腕部超限），别只看范围提示。

    IK 正确性（新坐标系实测）：`arm 200 0`→关节 (-0.6, 72.1, -62.3)，代进 `fk()`
    反算回 (199.99, 0.02)；5 组用例最大位置误差 **0.09 mm**，alpha 完全一致。
    `Arm_MoveTo()` 成功后连发肩/肘/腕三条 `Servo_SetAngle(..., ARM_MOVE_MS)`，
    三条间隔 < 1 ms，肉眼看是同时动；**失败时一颗舵机都不碰**。

    **位姿不做缓存**（2026-11-29 改）：`s_X / s_Z / s_Alpha` 三个静态变量已删除，
    `Arm_GetPose()` 每次用 `s_S2/s_S3/s_S4` 现算正解。起因是 `arm spin` 之后
    `arm` 查询会报 `X=0 Z=0`（两个变量在 `.bss` 里、`uwTick` 紧邻却毫发无伤，
    只被精准清掉 8 字节，反汇编查遍所有写点都推不出这条路径）。
    与其留一份可能被谁踩掉的影子状态，不如只留关节角一份真值 —— **不要再加回来**。

    `Arm_GetPose()` 里做了 `<0.05 mm` 归零：竖直时 `cosf(90°)` 是 -6e-8，
    乘 180 mm 再按 `%.0f` 打就成了 `X=-0 mm`，这种负零没有物理意义。

    **尚未验证**：舵机是否真的把手臂带到了目标位置。串口没有关节角回读命令，
    `arm` 查询回的是软件记录（`s_S2/s_S3/s_S4` 在 `Servo_SetAngle` 之前就赋值了，
    位姿再由这三个角算出来），**串口对得上不能证明舵机动了**，必须上电目视确认一次。

---

11. **电池电压：ADC 自校准 + VREFINT 实测 VDDA —— 实机已校准到 0.1%**（2026-11-29）

    **结论先行**：实测电池 11.500 V，固件读数 **11.499 V**（连读 8 次极差 14 mV），
    误差 **1 mV / 0.01%**。以前的 11607 mV 偏高是两件事叠出来的：
    `Vref` 写死 3.3 V（本板实际 **3.24 V**）+ 出厂系数 0.99。

    **UI 那边同时修了一个恒 0% 的 bug**：`PageHome_Draw()` 把
    `Battery_GetVoltage()`（**伏**）直接喂给 `GUI_BatteryPercent()`（吃**毫伏**，
    比 12600/9900），`11.51 <= 9900` 恒成立 → 百分比永远 0%、电池图标永远空框，
    偏偏左边的电压数字是对的。**这类"同一个量两种单位"的接口，改完一定要顺着调用点
    看一圈**（`gui_page.c` 里只剩两处调用，另一处是系统信息页的纯文本）。

    平均次数 `BATTERY_ADC_AVG_TIMES` 从 4 提到 **16**：1 LSB 折到电池端是 8.7 mV，
    而百分比 1% = 27 mV，4 次平均的噪声正好跨过一个百分点，数字会跳。
    16 次后极差 14 mV，百分比最多在边界上跳 1 格。代价 0.42 ms/次。

    **换算链**（`Battery_GetVoltage()`）：

    ```
    Vbat = raw/4096 × VDDA/1000 × 11.0 × revise
    VDDA = 3300mV × VREFINT_CAL / raw(IN17)      VREFINT_CAL 在 0x1FFF7A2A
    ```

    VDDA 由**内部基准 VREFINT 反算**，不再假设 3.3 V。写法与 LL 库
    `__LL_ADC_CALC_VREFANALOG_VOLTAGE` 一致，连芯片间 VREFINT 的散布一起消掉。
    本板实测：VREFINT raw 1525，出厂校准 1499 @3300mV → **VDDA 3241 mV**。
    开机 `Battery_Init()` 末尾算一次缓存进 `s_VddaMv`，不在刷新循环里多做转换。

    **系数 0.99 已改 1.00**：Vref 变成实测后，raw 1323 反推就是 11506 mV，
    和万用表只差 6 mV，0.99 反而是多余的下偏 1%。`BATTERY_VOLTAGE_REVISE` 现在是
    `1.00f`，只在真有偏差时才用 `bat cal` 动它。

    **ADC 配置复核结论**（`bsp_battery.c`，逐项对过 RM0090）：

    | 项 | 值 | 是否合理 |
    |---|---|---|
    | 时钟 | PCLK2 84 MHz / 4 = **21 MHz** | ✅ 上限 36 MHz |
    | 分辨率 / 对齐 | 12 bit / 右对齐 | ✅ |
    | 扫描 / 连续 / 触发 | 全关 / 软件触发 / 单次 | ✅ 单通道用不上扫描 |
    | 采样时间 | 480 周期 = 22.9 µs，转换 **23.42 µs** | ✅ 对 11:1 高阻分压很宽裕 |
    | EOC | 单次（EOCS=1） | ✅ `HAL_ADC_Start` 会先清 EOC，读不到上一次的残值 |
    | 校准 | 手写 CR2.RSTCAL/CAL 轮询 | ✅ 本工程 HAL 没有 `HAL_ADCEx_Calibration_Start()` |

    ⚠️ 本版 HAL 的 `HAL_ADC_Init()` **并不碰 `CR2.ADON`**（`static ADC_Init` 只写
    CCR/CR1/CR2 的其他位），"此刻 ADC 是关着的"靠的是复位默认值。所以校准前
    显式补了一句 `__HAL_ADC_DISABLE()`，否则以后谁在 `Battery_Init()` 之前 Start 过
    ADC，校准就会被静默跳过（CAL 位写不进去，硬件直接忽略）。

    ```bash
    bat                  # 业务视图：mV + ADC + VDDA + 分压比 + 系数 + 3S 百分比
    bat cal 11500        # 拿万用表读数反算系数（现在应该几乎不动，因为已经是 1.00）
    adc                  # 寄存器体检 + VREFINT/VDDA + 电池通道统计
    adc scan             # 6 个通道全扫（IN8/9/14/4/5 + IN17）
    adc 9                # 单通道原始值 min/max/avg
    adc ratio 11500      # 用实测值反算真实分压比，验证 11:1 这个常数
    ```

    `adc` 输出里 `SMPR2 0x07000000 -> IN8 采样 480 周期`、`SQR3 0x8 SQ1=IN8`、
    `ADCPRE=div4(21MHz)` 这三行就是"配置有没有被谁改掉"的现场证据。
    IN14/IN4/IN5 现在悬空（没接电磁/CCD），raw 会乱跳（900~1080），**不是故障**。

    参数区 `PARAM_VERSION 5`（100 字节），新增 `float batteryRevise`。
    ⚠️ 串口 ISP 是**全片擦除**，每次烧完 Sector 7 都空，必须重新 `param save`，
    否则下次上电电压系数回到默认 1.00（值恰好一样，现象看不出来，别被这点骗了）。
    3S 百分比在 `gui_page.c` 的 `GUI_BATT_FULL_MV / EMPTY_MV`（12.6 V / 9.9 V），
    换 4S 或铅酸必须改这两个常量 —— 串口和主界面是同一个折算。

---

12. **底盘 / 安全 / 手柄：补齐后的状态与验收清单**（2026-11-29，
    **安全与手柄（底盘部分）已上机验证；机械臂与灯光的遥控、底盘、ROS 接口未上机**）

    **两个机械常数是标定值，不是占位符**（用户 2026-11-29 明确）：
    `countsPerMeter = 5841.9` 由 `4 x 13 x 30 / (pi x 0.085) = 1560 / 0.26704` 推出来，
    `wheelBase = 0.170 m` 是实测（原来是估的 177 mm）。**不要再去"标定"这两个数**，
    它们在实车上的真实偏差**留给 SLAM 建图阶段用闭合误差校准**（2026-11-30 取消卷尺测试，见 §7 第 2 项）。

    **本轮修掉的七个真问题**（都在"没上过机"的模块里，靠读代码发现）：

    | 问题 | 后果 | 修法 |
    |---|---|---|
    | 使能开关拨 OFF 后 `g_MotorEnableFlag` 被清 0，而 `Motor_Enable()` **全工程没有调用点**、也没有命令 | 拨一次 OFF 就把电机永久锁死，只能复位，现场会当成板子故障 | OFF→ON 时自动恢复（物理开关拨回本身就是授权）；新增 `motor enable/disable` |
    | 急停解锁后底盘仍留着急停前的目标速度 | 松手长按那一拍车按原方向冲出去 —— **最危险的一条** | `Chassis_Step()` 检测安全闸 0→1 边沿，`Chassis_Stop()` 清目标 |
    | 死区前馈用 `target >= 0` 判方向，`target == 0` 时也加正向前馈 | 原地转向的内轮目标就是 0，会被推着往前爬 | 只在 `target > 0` / `< 0` 时加前馈 |
    | 速度环只做积分限幅，没有抗饱和 | Kp=100/Ki=400 时 0.5 的积分上限能产生 200% 输出，堵转后松开猛冲 | 输出饱和且误差同向时冻结积分（clamping anti-windup） |
    | 参数区 `countsPerMeter[4]` 只用 `[0]` 给两轮共用 | 左右轮径/磨损不同就无法分别标定，直线跑偏被速度环吸收进 odom | 左右轮各用一份，0 的退回理论值 |
    | 校准失败时把 15% 的猜测死区写进参数区 | 前馈按 15% 硬顶，低速顿挫、停车后还往前挪 | 失败写 0（= 未标定），与"`deadZone > 0` 才加前馈"的语义一致 |
| 使能开关 100 ms 周期用 `HAL_GetTick()` 判时，且两个方向共用 2 次去抖 | 擦 Flash 那 1 秒里使能检测停摆（拨开关无反应）；拨 OFF 要 200 ms 才停；拨 ON 时换挡抖动可能被误判成一次"重新授权" | 改成 5 ms 节拍**分频**出 100 ms（不读 tick），去抖**非对称**：失能 1 次（≤100 ms）、使能 2 次（约 200 ms）；切换次数可回显供诊断 |

    另外：死亡区标定整块**用户决定不做**（`deadZone` 保持 0 即可，代码路径保留但不启用），
    所以不要主动去跑 `calibrate speed`；`odomYaw` 加了 ±pi 归一；`Chassis_SetVelocity/Stop`
    的共享变量更新加了临界区（`Chassis_Step` 在定时器中断里跑）。

    **手柄改了语义**：解锁后要求摇杆先回中一次才接管。原因是解锁动作本身就是"前推左摇杆"，
    不拦一下的话解锁瞬间速度直接按当前推杆量给出来。`pad` 会提示"要求摇杆回中"。
    遥控中安全闸关闭会**退回 IDLE**（不是只停一下），恢复后要重新 SELECT —— 多一道确认。

    **离线验证**（`verify_control_offline.py`，把 `Chassis_SpeedLoop` 原样搬到 Python）：
    0.1/0.5 m/s 阶跃稳态无静差、输出不振荡；堵转时积分只涨到 0.174（恰好是产生 100%
    输出所需的量），anti-windup 生效；`target=0` 在死区 0/8/15% 下输出恒为 0。
    顺带看出 `CHASSIS_MAX_LINEAR_MPS = 1.0` 可能超出电机能力（一阶模型里 100% 占空
    只到 0.5 m/s），**实测最大速度后再决定要不要下调**。

    ### 明天烧录后的验收清单（按 A→B→C→E→D 顺序，**车轮先架空**，D 是最后的 `param save`）

    **A. 安全 —— 已实测通过（2026-11-29）**
    以下五条作为回归基线保留，改动 `bsp_safety.c` 或 PD3/PE0 的引脚配置后要重跑：

    1. 拨 PD3 到 OFF：**100 ms 内** `motor` 应显示 `使能=OFF`、`使能开关 切换` 计数 +1，
       `motor 0.3 0` 轮子不转。
       （失能方向不做二次确认，采到那一拍就切；`采样周期 100 ms` 那行就是判据来源）
    2. 拨回 ON：**约 200 ms** 后 `motor` 显示 `使能=ON`，计数再 +1，且**车不会自己动**
       （恢复边沿已清目标）。使能方向要连续 2 拍确认，是为了躲开换挡瞬间两触点同时
       断开的抖动——拨一次开关只应让计数 +2，**如果 +4 或更多，说明开关接触不良**。
    3. 按下急停：蜂鸣 3 声，`motor` 显示 `急停=已锁定`、`触发` +1；松手后仍是锁定。
    4. 长按 1.5 s 解除：`motor` 显示 `急停=正常`，**车不会按急停前的速度冲出去**。
    5. 急停锁存时发 `motor enable` 再 `motor 0.3 0`：轮子仍不转（硬件闸优先）。

    **B. 底盘**

    1. `motor`：静止时左右轮速接近 0，`周期` 字段 20000±10 µs。
    2. 架空 `motor 0.1 0`：两轮同向，实测轮速都接近 +0.100。方向反了改参数区
       `encoderSign`（`mdir` 已删，`param` 能看到）。
    3. 落地 `motor 0.1 0` 看稳态误差；`motor 0 0` 应立刻停（高阻滑行）。
    4. `motor 0 0.5`：两侧轮速等值反向。
    5. `motor clear` 后 `motor` 的 `里程`/`航向` 归零。
    6. ~~跑 2 m 用卷尺量~~ **已取消（2026-11-30 用户决定）**，改由 SLAM 建图闭合误差校准里程刻度。
       B 组剩下 1~5 条照旧。

    **C. 手柄 —— 底盘七条已实测通过（2026-11-29）；机械臂与灯光四条待验（2026-11-30 新增）**
    以下十一条作为回归基线保留，改动 `bsp_gamepad.c`（接收）、`app_pad.c`（控制）
    或遥控器通道映射后要重跑：

    1. BT10 配对 RC500 后 `pad`：`链路=已连接`、`有效帧` 持续增长、推摇杆数值随之变。
    2. 单击 SELECT → `状态=已预备`（3 秒窗口）；前推左摇杆 → `遥控中`。
    3. **解锁后先松手回中**（`pad` 会提示"要求摇杆回中"），回中后再推才动。
    4. 左摇杆前后 = 前进后退；右摇杆左右 = 原地转。
    5. 按住 `X`：`pad` 的 `目标 v=0.00 w=0.00` 且车停；按住 `B`：`目标 v=` 顶到上限前进。
       两个一起按，`X` 赢（优先级 刹车 > 油门 > 摇杆）。
    6. 按 `START`（或 ACTIVE 时再按一次 `SELECT`）：退出遥控并停车，`状态=待解锁`。
    7. 遥控中拨 PD3 到 OFF：立刻停且 `状态=待解锁`；拨回 ON 不会自动恢复遥控。
    8. 拔掉 BT10：100 ms 内 `pad` 报 `链路=无数据`，车停。
    9. **机械臂四键**：`LT`/`LB`/`RT`/`RB` 按住时 `pad` 的 `机械臂 x` / `z` 每步变 1 mm
       （100 ms 一步，按住 1 秒约 10 mm）；
       顶到 65/350（x）与 -220/+270 左右（z）后不再变，既不报错也不抖动。
    10. **夹爪与爪旋转**：`Y` 一步到 75 %、`A` 一步到 0 %（`pad` 的 `夹爪=` 立刻变，
        舵机走 `ARM_MOVE_MS` 300 ms 平滑）；方向键左右每步改 `腕` 角 3 度，到 ±90 停住。
        夹到东西时看爪尖，别只看数字。
    11. **前照灯**：方向键上/下每步 ±10 %，到 0 % 灭、到 100 % 满；同时确认**尾灯不变**
        （亮度、颜色、模式都不动），这是「后照灯不接入手柄」的现场证据。

    **E. ROS 下位机接口**（对应第 7 项，**先跑完 A/B 再做**——这一组车会自己动）

    1. `motor 0.2 0` 车能走，且 `motor` 那行的 `控制源` 一直是 `LOCAL(本地)`、`看门狗` 计数不涨。
       **这条不通过说明双模式没分对，后面的都别做。**
    2. 跑 `python STM32F4_C30D/Project/CMake/cmd_verify.py COM7`：0x03/0x04 帧长断言已改 52、
       10 个 float 逐个解；0x05 生效后 `控制源` 应变为 `HOST(上位机)`。
       **2026-11-29 晚已跑通 23/23**，可作为后续改动的基线。
       ⚠️ 跑之前 PD3 必须拨在 ON，否则 0x05 被安全闸拒（回错误码 0x04），这一节整段红，
       而红的原因跟 HEX 协议无关。脚本已把错误码翻成人话，看到 0x04 就是闸没开。
    3. 上位机停发后按 `0.7 / v` 秒兜底（v=1.0 → 700 ms，v→0 → 2000 ms 上限）回落 `LOCAL`，
       `看门狗` 计数 **+1**。回落后车不许按最后一帧速度继续跑。
    4. **直接拔 USB**：车必须停。这条比"不发帧"狠——USB 拔掉时串口可能报错而不是沉默，
       要看真实表现；若发现拔线后反而跑得更远，说明看门狗没走本地时基。
    5. 0x06 查询回的 52 字节要和 0x04 广播帧逐字节一致（同一份 `CMD_HexShow()`，理论上必然一致，
       验的是"命令表有没有指错"）。
    6. ~~0x07~0x0E 逐条过~~ **已全部实测通过（2026-11-29 晚）**，详见 §7 第 7.5 节末尾的实测记录。
       唯一还没做的两条，留给下次上机时一并验证（都要动手拨开关，脚本代替不了）：
       - 拨 PD3 到 OFF 时 `0x0C` 的 flags bit0 应变 0，拨回变 1；按急停后 bit1 变 1 且计数 +1。
         这一条同时验位定义与字节序，比任何单车测试都快，**A 组做完就一并发一次 0x0C**。
       - `0x0E` 发 5 应被夹到 10（现在只验了 50 和 0）。

    **D. 收尾**：`param save`（串口 ISP 是全片擦除，每次烧完参数区都是空的）。

13. **WS2812：0 码高 1.15 us 的主因是 GPIO 速度配低了，不是延时算错**（2026-11-29）

    **现象**（示波器实测）：0 码高电平 1.15 us、位周期 2.8 us；1 码高 1.50 us、
    位周期 3.2 us。规格是 T0H 0.4 us / T1H 0.8 us、位周期恒定 1.25 us。
    0 码高 1.15 us 已超 T1H 上限，所有 bit 都被灯认成 1，颜色完全不受控。

    **根因（2026-11-29 晚复查修正的结论）**：
    `WS2812_Init()` 走的是 `BSP_GPIO_Init()`，而它**固定配 `GPIO_SPEED_FREQ_LOW`（2 MHz）**
    （想用高速得调 `BSP_GPIO_FastModeInit()`）。800 kHz 方波的边沿被拉圆，
    示波器按 50% 阈值量出来的高电平自然宽出几百 ns —— 这一条占了偏差的大头。
    居第二位的是 `base` 取在拉高**之前**，把循环体开销算进了高电平，且误差逐位累积。
    `BSP_GPIO_WritePin` 本身是写 `BSRR` 的宏，没有函数调用开销，
    早期归咎的"800~850 ns 固定开销"其实是上面两条叠加出来的表观值。

    **现在的默认方案（PC7，不用改线）**：CYCCNT 绝对时刻，三条约束都在代码注释里：
    ① 必须 `BSP_GPIO_FastModeInit()`；② 上升沿对齐到 `base`，不能"先拉高再等"；
    ③ 每位检查落后量，超过 4 个位周期就重同步。
    168 MHz 下 1 bit = 210 周期（1.25 us）、T0H 67 周期（399 ns）、T1H 134 周期（798 ns），
    落在 ±150 ns 容差内；位周期由 `base += 210` 递增保证，不受轮询超调影响。

    **改线后的可选方案**：PB14 + TIM12_CH1 硬件 PWM，置 `WS2812_USE_TIM12=1` 切换。
    APB1 定时器时钟 84 MHz，`ARR=104` → 105 tick = **1.25 us 精确**；
    `CCR_T0H=34`（404.8 ns）、`CCR_T1H=67`（797.6 ns），1 tick = 11.9 ns。

    **两个只在 TIM12 分支需要注意的问题**：

    - **TIM12 在 F407 上没有 DMA 请求**（RM0090 的 DMA 请求映射表里没有 TIM9~TIM14），
      所以做不成 ST 官方那种「PWM + DMA 全硬件刷屏」。只能时间基准靠硬件、
      CPU 负责"来得及写下一个值"。48 bit 共 60 us，其间关中断，对 5 ms/20 ms
      控制节拍无影响。想上 DMA 必须换定时器 + 换引脚（F407 上为什么没有现成组合见
      §4 第 36 条）。
    - **相位对齐必须靠 `EGR=UG`，不能靠"写 CNT=0 再写 CCR1"**。
      80 us 复位期间 `CNT` 一直在跑，相位是任意的；若直接写 `CCR1=CcrAt(0)` 时
      恰好接近 `ARR`，本周期马上溢出结束，bit0 高电平被截断成几十 ns，
      灯判成 0 码，整帧错位。反汇编量过「写 CNT=0 到写 CCR1」之间隔着
      `BL WS2812_CcrAt` 加几次地址装载，约 20 条指令（120~240 ns），
      bit0 若是 1 码（797 ns）会被削到 560 ns 左右，直接掉进 0 码区间。
      正确做法是使能 `OC1PE`（CCR1 预装载），然后
      `CCR1 := CcrAt(0); EGR := UG; SR := 0;` —— UG 在硬件上**同一时刻**
      完成"影子寄存器搬运 + CNT 归零"，零误差；之后每 bit 有完整 1.25 us
      写窗口，循环里"先写下一位、再等本周期 UIF"即可。

    **`BSP_ENABLE_INT()` 不能用在 `WS2812_WriteAll()` 里**：它是无条件
    `__set_PRIMASK(0)`，而 `WS2812_Init()` 会先走一次 `Clear()` → `WriteAll()`，
    那时全局中断本来还没开，用它会提前把中断放出来。改成保存/恢复 `PRIMASK`。

    **实测结果（2026-11-29 晚，示波器复测通过）**：PC7 默认版三条判据全部达标 ——
    **位周期恒定 1.25 us、0 码高 0.40 us、1 码高 0.80 us**。不需要改线到 PB14，
    `WS2812_USE_TIM12` 保持默认 0（TIM12 分支只作备用保留，未在硬件上验过）。
    目视侧同步确认：纯红两颗皆红、纯白两颗皆白，无偏色 —— GRB 字节顺序、
    两级级联、亮度百分比三项同时成立。

    **这三条判据是在 `-O1` 下量的**，`-O0` 下同样实测正常。
    注意 Keil 侧同理：`uvprojx` 里必须是 `<Optim>2</Optim>`，写成 1 就是 -O0。

---

### 待用户手动做的一步：把新增源文件登记进 Keil 工程

2026-11-30 把遥控控制逻辑从 `Board/Hardware/bsp_gamepad.c` 挪到了 `User/app_pad.c`
（驱动只留接收，APP 管车辆行为）。CMake 侧按目录通配会自动编到（139 个单元），
但 **Keil 的 `.uvprojx` 是显式文件列表**，需要用户自己在 IDE 里做一次：

1. 打开 `Project/MDK-ARM/Project.uvprojx`；
2. `User` 组右键 → Add Existing Files to Group，选 `Userpp_pad.c`；
3. 重编，确认 0 Error 0 Warning。
4. 同理把 `Middleware/Command/cmd_io.c` 加进 `[Middleware\Command]` 组；`cmd_io.h` 是头文件，不必登记。

按约束 37，AI 不改 Keil 工程，所以这一步只能由用户完成；没登记时 Keil 链接会报
`L6218E: Undefined symbol AppPad_Step`（referred from `run_tasks.o`）等一串未定义。

---

## 8. 已排查问题清单（结论已进 02 第 10 节，这里只列影响最大的）

| 问题 | 一句话结论 |
|---|---|
| 串口 RX 用 `IN_F` | HAL 不写 AFR，引脚没接到外设 → 一律 `OUT_AF_PP` |
| FIFO 少 1 字节 | 长帧「长度对但内容错位」→ 数组声明 `[容量 + 1U]` |
| 中断里解析命令 | `help` 超 512 B 就死锁整机，SWD 都连不上 → 解析搬到前台 |
| 软 I2C 地址没左移 | `0x68` 实际寻址 `0x34`，IMU 永远 NACK、扫描 0 器件 |
| 负角度舵机不动 | `(uint16_t)(负数浮点)` 饱和为 0 → 先方向/限幅，最后一次性转无符号 |
| 舵机 ID 按「序号−1」发 | 底座实为 ID1，用 `pulse <ID> <us>` 反查，别改代码试 |
| 电机「0% 停转」发烫 | 双输入两路满占空 = 短路刹车 → `Motor_Stop()` 高阻滑行 |
| 源文件被写成 0 字节 | `open(path, "w")` 会**先截断**再写，随后编码（GBK）抛异常就把文件清空了 → 一律先 `encode()` 成功再 `open(..., "wb").write()` |
| GBK 源码里的换行转义被写成真实换行 | 用脚本改 GBK + CRLF 的 C 文件时，字符串里的反斜杠 r 反斜杠 n 转义可能被工具层解释掉，落盘变成 `0D 0D 0A`，字符串被劈成两行、编译报 `missing terminating "` → 改完按字节扫一遍 `0D 0D 0A`，有就把三字节换回 `5C 72 5C 6E`；更稳的是整行替换，别在字符串里拼转义 |
| 中文菜单出现空心方框 | 字库词表原来是手写的，界面文案一改就整屏方框，且**编译零告警**，只有上电才看得见 -> `gen_cn_font.py` 已改为自动扫 `User/*.c` 的双引号字面量，改完文案重跑一次脚本 |
| **用 Edit/Write 工具改 GBK 源文件** | 这两个工具按 UTF-8 解码，GBK 中文全变成 U+FFFD，落盘时再按 UTF-8 写回 → **注释整片乱码且不可逆**（`gui_page.c` 就这样毁过一次，编译照样通过所以发现不了）。改 `.c/.h` 一律走 python 脚本：`gbk 读 → replace("\r\n","\n") → 改 → replace("\n","\r\n") → gbk 写`，改完 `b.decode("gbk")` 自检一遍 |
| 命令函数用 `CMD_ERROR_PARAMENER_FORMAT` 报告物理失败 | `CMD_StrProcess()` 对任何非 `CMD_NO_ERROR` 都补一行「错误: 参数格式错误」，于是 `arm 200 500` 明明已经打出「太远了」，下面又跟一句格式错误 → **语法没错就返回 `CMD_NO_ERROR`**，错误信息自己 `CMD_Printf` 打 |
| 参数解析器把认不出的词当 0 | `CMD_StrParseArgument()` 解析失败会退回 `CMD_STR_VAR_STRING` 并把 `floatNumber` 留成 0，于是 `arm abc 1` 被当成 `arm 0 1` 真去求解 → 取数值前先查 `varList[i].type != CMD_STR_VAR_NUMBER` |
| 只在驱动层出现的文案漏进字库 | `gen_cn_font.py` 原本只扫 `User/`，而 `Arm_StatusText()` 在 `Board/Hardware/bsp_arm.c`，GUI 把返回值原样上屏 → 漏字就是几个空心框，编译零告警。已加 `EXTRA_SCAN`；**新增驱动层上屏文案时要往这个列表里加文件** |
| GBK 源码被工具改坏后的救法 | `~/.workbuddy/file-history/<sessionId>/` 里存着每次编辑前的快照（按 `@vN` 递增，原样字节），从最近一个能 `decode("gbk")` 且不含 `\xef\xbf\xbd` 的快照 `cp` 回去即可，别急着重写整个文件 |
| **F4 的 SMPR1/SMPR2 是反的** | `SMPR2` 管 **IN0~IN9**、`SMPR1` 管 **IN10~IN18**（和 F1 相反）。我第一版 `adc` 命令按 F1 的直觉去 SMPR1 取 IN8，现场把配好的 480 周期显示成「3 周期」→ 排查 ADC 时**先确认采样时间寄存器映射**，别被自己的诊断命令误导。判据：IN8 的 480 周期在 `SMPR2` 的 bit27:29 |
| 本工程 HAL 缺 `HAL_ADCEx_Calibration_Start()` | `adc_ex` 模块只有注入组/多模式，CMSIS 的 `stm32f407xx.h` 也**没定义** `ADC_CR2_CAL`(bit2)/`ADC_CR2_RSTCAL`(bit3) → 自己补宏、手写轮询，两处等待都要加计数上限（ADC 时钟没开时否则死等） |
| `HAL_ADC_Init()` 不关 ADC | 本版 HAL 的 `static ADC_Init` 只写 CCR/CR1/CR2 的其他位，**完全不碰 ADON**。所以"Init 之后 ADC 是关着的"靠的是复位默认值 → 做校准前显式 `__HAL_ADC_DISABLE()`，别把能不能校准押在复位状态上 |
| 电压读数偏高几百 mV | 三个独立误差源，必须分开量：①`Vref` 写死 3.3 V（本板实际 3.24）②分压比不是 11:1 ③系数 0.99 是历史补偿。用 `adc` 看 VDDA、用 `adc ratio <实测mV>` 看分压比、用 `bat cal` 只调系数 —— **先量再改，不要直接动常数** |
| 串口 ISP 烧完参数全丢 | 系统 bootloader 只有 MassErase，Sector 7 每次清空 → 烧完必须重新 `param save`。系数默认值恰好和标定值一样时现象看不出来，容易以为"参数还在" |
| 浮点负零上屏 | `cosf(90°)` = -6e-8，×180 mm 后按 `%.0f` 打成 `X=-0 mm` → 位姿输出前把 `|x| < 0.05` 归到 0 |
| **同一个量两种单位** | `Battery_GetVoltage()` 返回**伏**，`GUI_BatteryPercent()` 要**毫伏**，直接串起来 → `11.51 <= 9900` 恒成立，主界面百分比永远 0%、电池图标永远空框，而电压数字正常，看上去像"电量显示坏了"。**接口带单位时在函数名或注释里写死单位，改完顺着调用点看一圈** |
| 安全闸恢复时复活旧指令 | 急停/失能只 `Motor_Stop()`，底盘的 `s_Active` 和 `s_TargetWheelMps` 还留着 → 松手解除的那一拍车按急停前方向冲出去。**"能停下来"和"停下来之后不自己再走"是两件事**，恢复边沿必须清目标 |
| 清了使能标志却没有恢复路径 | `Safety_OnEnableLost()` 把 `g_MotorEnableFlag` 清 0，而 `Motor_Enable()` 全工程没有调用点、也没有命令 → 拨一次 OFF 就永久锁死。**加"能关"的开关时，先确认"能开"的路存在** |
| 前馈在 `target == 0` 时也要加 | 死区前馈按 `target >= 0` 选正向值，原地转向的内轮目标正是 0 → 内轮被推着往前爬。**符号判断要用 `>` / `<`，别用 `>=`** |
| 命令表里把可变参数命令注册成 0 参数 | `("bat", CMD_StrBattery, 0U, ...)` 写死 0 个参数后，`bat cal 11500` 被当成**未知命令**，而 `bat` 本身正常，看起来像"这条子命令没实现" → 带子命令的一律 `CMD_STR_VARIABLE_PARAMS`，自己判 `packet->count` |
| 通信看门狗用上位机填的时间戳 | `packet->timestampMs` 是上位机时钟，跳一下或格式填错就误判超时（或永远不超时） → 时基必须用本地 `Timer_GetDiffUs()` |
| **新增源文件只加进 CMake、忘了登记 Keil 工程** | `Middleware/Command/` 的 C++17 运行时（`cmd_runtime.cpp` / `cmd_hex_parser.cpp` / `cmd_string_parser.cpp`）在 `build_check.sh` 里能编过 137 个单元，Keil 一链接就报 5 条 `L6218E: Undefined symbol CMD_Runtime*`（referred from `cmd.o` / `cmd_hex.o`）——`.uvprojx` 的 `[Middleware\Command]` 组里只有 6 个 `.c`，`.cpp` 一个都没进。**两套构建共用源码但不共用文件列表**，新增文件必须两边都加；`<FileType>` 填 `1`=C、`8`=C++。根因是这份工程从 H7 模板改名继承而来（组名还留着 `Library\STM32H7xx_HAL_Driver`），C++ 运行时是后加的。2026-11-30 的 `User/app_pad.c` 是同一个问题（见 §7 末尾的待办）。Keil 侧编没编过看 `build.log` 末尾的 `- 0 Error(s)` 与 `Program Size` 两行（**别自己跑 `UV4.exe -b` 去生成它**，见约束 37） |
| **C 模块被 C++ 调用点 include，头里没写 `extern "C"`** | `pool.h` 少了这个包装时，`cmd_runtime.cpp` 按 C++ 规则修饰符号名，链接报 `L6218E: Undefined symbol memoryPoolInit(MemoryPool*, void*, unsigned int)` —— 带参数列表的那种错误消息就是「名字被修饰了」的标志，不带参数列表才是真没实现。header-only 时代看不出来（定义直接内联进调用点，压根不需要外部符号），改成独立 `.c` 才暴露 |
| **`build_check.sh` 的目录通配漏了新目录** | 它的 Middleware 循环只写死 `Command/*.c`，`Allocator/pool.c` 从来没被编译过——因为以前实现全在头里，不编也过得去。换成独立编译单元后链接立刻报未定义。**新增 `Middleware/xxx/` 目录要同时改 CMake 的通配和 `.uvprojx` 的组** |
| 帧长改了但回归脚本的硬断言没改 | `cmd_verify.py` 里 `assert length == 12` 是写死的，0x04 扩到 52 之后回归直接红，现象像"我把广播帧改坏了" → **改帧长的同时 grep 一遍 `== 12` 这类字面量**，别只改固件 |
| **机械臂标称范围 ≠ 实际可达域** | `ARM_Z_MAX_MM = L1+L2+L3 = 360` 只在**竖直姿态**（alpha=90）成立，而 `s_AlphaPrefer` 候选最大只到 **+30°**，所以按候选姿态算，实际可达 z 上限约 **270**。表现：发 `(100, 300)` 明明在标称 X 65~350 / Z -220~360 之内，却回 `0x13`(TOO_FAR)。**判可达性要按 `xw = x − L3·cos α`、`zw = z − L3·sin α` 算腕点距离 d，要求 30 ≤ d ≤ 180**，不是拿标称范围当矩形用。上位机规划轨迹前必须按这个公式筛点，否则会一半的 waypoint 被拒 |
| 广播开着时按固定偏移取回帧 | `0x0E` 关广播那条断言原本读 `out[2]`，结果前面还挂着上一帧 0x04 的尾巴（`10 d3 8b ea 26 9f ff fe` 之后才是帧头），误判成失败。功能其实是对的 → **混合流里一律 `b"\x55\xAA"+cmd+func in out` 搜帧头**，别假设回帧在偏移 0 |
| 周期采样用 `HAL_GetTick()` 判时 | 使能开关的 100 ms 原来靠 tick 差判断，而 `Param_Save()` 擦 Flash 期间 CPU 取指挂起、tick 几乎不前进（约束 16）→ 那 1 秒里使能检测等于停摆，拨开关无反应。**硬实时节拍里的周期一律用「本拍调用次数分频」**（`s_EnDiv >= 100/5`），不要读 tick。改完 `Safety_Step()` 里再没有一处 `HAL_GetTick()`，这条也顺带消掉了 |
| 使能开关两个方向用同一个去抖次数 | 拨动开关换挡瞬间两触点同时断开、被内部下拉读成 0。若「使能」方向也只确认 1 次，这个 0 会被当成一次 0→1 的重新授权，等于**拨 ON 反而误触发一次失能停车**。方向性要做非对称：失能 1 次（宁快勿慢），使能 2 次（宁慢勿错） |
| **把 WS2812 的软件时序问题误判成"必须上硬件 PWM"** | 早期实测 0 码高 1.15 us / 周期 2.8 us（应 0.4 / 1.25，0 码高已超 T1H 上限），当时归因于 `DWT_DelayNs()` 每次调用带 **800~850 ns** 固定开销，结论写成"≥800 kHz 的单线时序别用软件延时，上硬件定时器 PWM"。**这个结论是错的**，实测下来真正的缺陷有三处：①`BSP_GPIO_Init()` 固定配 `GPIO_SPEED_FREQ_LOW`(2 MHz)，800 kHz 方波的边沿被拉圆；②按"延时 N ns 再拉低"写，起点没对齐到上升沿，误差逐位累积；③脉宽在拉高**之后**才算，几十 ns 被吃进高电平。改成「进循环前先算好 `high` 并把 `byte` 左移、`while((int32_t)(CYCCNT-base) < 0)` 卡上升沿、直接写 `BSRR`、落后超 4 个位周期就重同步 `base`」之后，PC7 上纯红/纯白都正常，一根线都不用改。**软件刷 WS2812 完全可行，前提是别走 `DWT_DelayNs` 这类带固定开销的函数**，并且 GPIO 必须用 `BSP_GPIO_FastModeInit()`（HIGH）。顺带：F407 的 **TIM12/13/14 没有 DMA 请求**（RM0090 请求表里查不到），想抄 ST 官方"PWM+DMA"方案得换 TIM2/3/4/5 那类有 DMA 的通道 |
| **改了 PWM 的 CCR 却不管 CNT 相位** | 想让"某一个周期从此刻开始用新脉宽"，光写 `CCR` 不够——若此刻 `CNT` 已接近 `ARR`，本周期马上就溢出结束，这个脉宽被截成几十 ns。先在软件里"写 `CNT=0` 再写 `CCR`"也没用：反汇编量过，两者之间隔着一次 `BL` 加几次地址装载，约 **120~240 ns**，够把 1 码（797 ns）削进 0 码区间。正解是给通道使能**预装载**（`OC1PE`），然后 `CCR:=新值; EGR:=UG;` —— UG 在硬件上**同一时刻**完成"影子寄存器搬运 + `CNT` 归零"，零误差；之后每个周期都有完整写窗口，不必跟 `CNT` 抢时间 |
| **MDK 的 `<Optim>` 是 1 基计数，写 1 其实编译 -O0** | `Project.uvprojx` 里 `<Optim>1</Optim>` 看着像"优化级别 1"，实际对应 armclang 的 **`-O0`**，`-O1` 要写 `<Optim>2</Optim>`。两套构建的优化级别应对齐，方便比对尺寸与行为：`-O0` 与 `-O1` 下功能均实测正常（早前曾把某次偏紫归因到 -O0，**该归因不成立**，已作废）。**验证方法**（别靠肉眼看 XML）：`grep -o "\-O[0-9a-z]*" Project/MDK-ARM/Objects/Project_Target.dep \| sort \| uniq -c`。**"两套构建行为一致"不只是源码文件列表一致，编译选项也得对齐**，改 `uvprojx` 后一定要重查这个 dep 文件 |
| **两套构建的命令行还有三处没对齐** | 从 `Objects/Project_Target.dep` 里能捞到 Keil 的完整命令行，除已对齐的 `-O1` 外还有三处差异：①`-std=c99`（CMake 是 `c11`），最后镜像差的那 80 字节就出在这里；②**`-funsigned-char`**——Keil 显式打开、CMake 默认 signed，plain `char` 的符号性两边相反，凡是拿 `char` 直接判 `> 0x7F` 的代码行为会不同（现有字库路径都先 `(uint8_t)` 转换，所以尚未出事，新代码别依赖这个）；③宏清单：Keil 多 `USE_FULL_LL_DRIVER`、`STM32H743xx`、`ARM_MATH_CM7`（后两个是 H7 模板遗留，本身无害），所以 `stm32f4xx_ll_*.o` 在 CMake 下编出来是**空对象**，在 Keil 下合计约 9.5 kB，但 armlink 会剔除未引用段，最终镜像不受影响。**要新写依赖 LL 库或依赖 `char` 符号性的代码时，先把这三项对齐**。捞命令行的办法：`grep gui_page Objects/Project_Target.dep` 看 `F (file)(...)` 那行的完整参数 |

---

## 9. 参考资料

| 内容 | 路径 |
|---|---|
| 扩展模块原理图 | `doc/Hardware/SCH_SCH_WHELLTEC_MODEL_2026-11-26.pdf`（智能小车扩展模块，V1.0，单页） |
| C30D 主板原理图与资源分配 | 厂商光盘里的「原理图和资源分配表_D版」，**未纳入本仓库** |
| F4 参考工程（引脚金标准） | `C:\Users\rabbitc\AppData\Local\Temp\l150pro_ref\L150Pro_C30D(2.0)_小车STM32源码_霍尔编码器_2025.11.14` |
| H743 工程（风格金标准） | `D:\Desktop\Workspace\Project\STM32_SLAM_CAR\STM32H743XIH6`（**只读**） |
| H743 命名规范 | 上述工程根目录 `命名规范.txt` |
| STM32CubeF4（HAL 来源） | `https://github.com/STMicroelectronics/STM32CubeF4` |
| 其余 WHEELTEC 资料 | **未纳入本仓库**，按需自取；板卡照片见 `doc/Image/` |

---

## 10. 一句话给下一个 AI

> BSP 在 `STM32F4_C30D/` 落地并全量编译通过，细节看 `doc/01-stm32-hardware.md` 与 `doc/02-bsp-architecture.md`；
> 上位机在顶层 `ROS2/`，先读 `ROS2/README.md`，尚未在 RDK X5 上机；
> **不要改** `STM32H743XIH6`，**不要**把命令解析搬回中断，**更不要动** `Project/MDK-ARM/`
> （Keil 工程与编译产物一律只读，见约束 37；命令行构建只走 `build_check.sh`）。

---

## 11. Git 交付

> 本节沿用 Lepus 工程的提交要求，按本项目的双编码、双构建做了适配。

1. **提交标题与正文用中文**，不加 `feat:`、`fix:` 等前缀。
2. **不提交运行日志、验证快照、临时验收证据**。`obj/`、`Objects/`、`Listings/`、`*.log`、
   `*.bak`、`*.uvguix.*` 由 `.gitignore` 排除；仓库只留可复现的测试脚本
   （`Project/CMake/*.py`）、必要命令、结论与限制。不为了「看起来干净」去删文件或藏起未提交改动。
3. **作者与提交者**为 `小兔糖糖_OvO <rabbitc999@outlook.com>`，下划线保留。提交前分别核对
   author 与 committer，不覆盖其他贡献者身份。
4. **完成授权改动后提交并推送 `origin/master`**。远端为
   `https://github.com/rabbitc999/SMART_ROS_ROBOT.git`。
5. **改写历史要单独授权**，重写前留备份与提交映射；必须强推时用带旧对象号的
   `--force-with-lease`。
6. **不把未执行的检查写成通过**：提交正文里的验证结论只写真的跑过的，实车项没跑就明说
   「未上车验证」。
7. **行尾不做转换**：`.gitattributes` 的 `* -text` 是硬要求。源码以 GBK + CRLF 为主、
   `build_check.sh` 是 LF，而本机 `core.autocrlf=true` 会把两者都搅坏——GBK 源码整文件
   diff、shell 脚本混进回车符（CR）直接跑不起来。比较差异用 `git diff --ignore-cr-at-eol`。
   有五个历史文件是 LF 行尾：`bsp_key.c/.h`、`bsp_servo.c/.h`、`bsp_soft_i2c.c`。
   保持原样即可，不做批量转换（改了是整文件 diff，只会盖掉真正的改动）；
   新增 `.c/.h` 仍按 CRLF 写。

## 文档与提交规范

- **文档描述**：README 与文档的段落、介绍类文字不要用「标签：说明」式写法（`LABEL：XXX`），直接写成自然完整的句子；项目符号条目（`- **功能**：说明`）不在此限。
- **提交信息**：用简短的中文直接说清改了什么，例如 `更新README.md`、`补充 AGENTS.md 文档规范`；不加 emoji，不写无意义的前缀（如 `feat:` / `chore:`）。
