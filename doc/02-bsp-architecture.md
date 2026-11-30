# 02 STM32 BSP 架构

> **定位**：BSP 的软件组织方式——模块如何分层、外设资源怎么分配、怎么编译烧录、
> 任务怎么调度、串口与命令中间件如何协作。
> **读者**：要在这个工程里加功能的人。
> **关联**：硬件模块接口见 [03-peripheral-api.md](03-peripheral-api.md)；
> 调试与回归见 [04-debug-and-regression.md](04-debug-and-regression.md)；
> 引脚见 [01-stm32-hardware.md](01-stm32-hardware.md)。

## 总体信息

| 项 | 内容 |
|---|---|
| 目标硬件 | WHEELTEC L150Pro_C30D (2.0)，主控 STM32F407VET6 |
| 软件基础 | STM32F4 HAL v1.8.6 + armclang（C11 / C++17） |
| 相关文档 | 引脚 [01-stm32-hardware.md](01-stm32-hardware.md) · 模块接口 [03-peripheral-api.md](03-peripheral-api.md) · 调试回归 [04-debug-and-regression.md](04-debug-and-regression.md) · 机械臂 [05-arm-kinematics.md](05-arm-kinematics.md) · 界面 [06-oled-ui.md](06-oled-ui.md) |

---

## 1 工程结构

### 1.1 目录布局

```text
STM32F4_C30D/
├── Libraries/                 ST 官方 HAL v1.8.6 与 CMSIS
├── Board/
│   ├── System/                板级基础设施，与具体外设无关
│   │   ├── bsp_system.c/.h    时钟配置、Board_Init、断言、字符串工具
│   │   ├── bsp_periph.c/.h    GPIO / 时钟 / 定时器 / NVIC 统一封装
│   │   ├── bsp_timer.c/.h     毫秒时基与时间差计算
│   │   ├── bsp_dwt.c/.h       CYCCNT 微秒级延时
│   │   ├── bsp_fifo.c/.h      通用环形 FIFO
│   │   ├── bsp_key_sm.c/.h    按键状态机（纯逻辑）
│   │   ├── stm32f4xx_it.c     中断入口
│   │   └── stm32f4xx_hal_conf.h  工程自有的 HAL 配置
│   └── Hardware/              外设驱动，一个模块一对 .c/.h
├── Middleware/
│   ├── Command/               HEX 帧与字符串命令中间件（含 C++17 运行时）
│   └── Allocator/             内存池分配器（TLSF）
├── User/                      应用层
│   ├── main.c                 入口：初始化、启动节拍、把时间交给调度器
│   ├── run_tasks.c/.h         任务实现：硬实时任务与普通任务的具体内容
│   └── simple_task.c/.h       协作调度器，节拍源为 TIM7
└── Project/
    ├── CMake/                 命令行构建、烧录、回归脚本
    ├── Simulation/            宿主机模拟：输出分离回归 + OLED 像素导出
    │   └── oled_capture/      UI 渲染成 BMP，见 §1.2
    ├── MDK-ARM/               Keil 工程文件（.uvprojx）
    └── Startup/               启动汇编，两套构建共用
```

### 1.2 宿主机模拟与 OLED 截屏

固件有相当一部分代码不含板级依赖，能在 PC 上编译运行，用来做**零硬件回归**。
这比每次烧板子验证快得多，也是改 UI 时的主要手段。

| 工具 | 用途 | 命令 |
|---|---|---|
| `build.sh` / `test_sim.py` | 输出分离回归（6 项） | `bash build.sh && python test_sim.py` |
| `build_bind.sh` / `test_bind.c` | 脚本绑定层回归（11 项断言） | `bash build_bind.sh` |
| `test_felis.py` | Felis 语言回归（78 例） | `python test_felis.py` |
| `oled_capture/` | **离线把界面渲染成 BMP**，见 `Project/Simulation/oled_capture/README.md` | `cd oled_capture && bash build.sh run 6` |

**OLED 截屏有两条路**，都在 `Project/CMake/`，出图走同一个渲染器：

```bash
cd Project/CMake
bash shot.sh 6                  # ① 实机：发 oledb 取真实显存，6 倍放大
bash shot.sh --page 主菜单 6     # ② 离线：不接板子，直接渲染该页
bash shot.sh --list             #    列出离线可用的页面
```

`shot.sh` 是薄封装，真正干活的是同目录的 `oled_shot.py`。

**离线侧（`oled_capture/`）**：直接编译固件里真实的 `bsp_oled.c`、`gui.c`、
`gui_page.c`，调用各页的 `draw` 回调画进 `s_OledGram`，再逐像素导出 BMP。
渲染的是**固件自己的绘制代码**，所以看到的和实机一致——改完 UI 不烧板子就能
检查数字宽度、单位对齐、进度条位置、缺字方框。

实现上有个关键点：固件的 `bsp_oled.h` 会 `#include "bsp_system.h"`，后者一次拉进
**全部 BSP 模块 + STM32 HAL**，宿主机编不过。`oled_capture/` 下放了同名替代头
（`bsp_system.h` / `bsp_periph.h` / `bsp_dwt.h`），靠 `-I` 顺序覆盖，**固件源码一行不改**。
数据来自 `oled_data_stub.c` 的假值（电池 11.51 V、底盘 0.25 m/s 等），只用于看排版。

**实机侧（`oledb` 命令）**：固件只把 1024 字节显存原样发出来，**不做任何图片编码**，
BMP/PNG 都在 PC 端生成。协议：

```text
OLEDS <页> <段> <64 个 hex 字符>     # 8 页 x 4 段，每段 32 字节
OLEDS end
```

⚠️ **必须 32 字节/次、调 32 次**，这一点是实测撞出来的，别"优化"成整页或整帧：

| 粒度 | 结果 |
|---|---|
| 整帧 1024 字节（256 hex/行） | 第 3 页附近截断，且第 0 页丢 |
| 每页 128 字节（256 hex/行） | 撞 `CMD_IO_LINE_SIZE = 256`，整行被截成短行 |
| 每段 32 字节（64 hex/行） | ✅ 稳定 |

原因有两层：`CMD_Printf()` 内部 `vsnprintf` 到 **256 字节**的行缓冲，
超出就截断；`CMD_IO_STDOUT_SIZE` 只有 **512 字节**，满了 `CMD_IO_Append`
会**静默丢弃**后面所有内容。32 字节/行只有约 80 字符，离两个上限都远。

`CMD_IO_Flush()` 也不能随便在命令中间调——它是"先送后清"，
在一行中间调等于把半行单独发走，PC 端按行解析会整段丢弃。
现在的写法是每条命令只输出一行，由 `CMD_StrProcess()` 结束时统一 flush。

### 1.3 分层规则

依赖关系是单向的，上层可以调用下层，下层不得反向引用：

```text
User  →  Middleware/Command  →  Board/Hardware  →  Board/System  →  HAL / CMSIS
```

`Board/System` 只依赖 HAL，不引用任何外设驱动头文件；各外设驱动通过 `bsp_system.h`
统一引入公共接口。模块之间需要互相引用时，头文件只做类型前置声明以避免循环包含，
例如 `bsp_key.h` 对 `KeySM_T` 仅前置声明，调用方若需使用 `KEY_VOLATGE_PRESSED`
这类枚举值，应额外包含 `bsp_key_sm.h`。

`Middleware` 不直接操作寄存器，所有硬件访问都经由 `Board` 层接口。

---

## 2 外设与定时器分配

定时器资源已被逐一定义，新增功能前应先查下表，避免与现有模块冲突。

| 资源 | 用途 | 说明 |
|---|---|---|
| SysTick | HAL 1 ms 时基 | `HAL_GetTick()` 与 `bsp_timer` 的毫秒基准 |
| DWT CYCCNT | 周期级时间基准 | 超声波触发脉冲、`delay` 类命令；**WS2812 的位时序直接读它做绝对时刻对齐**（默认 PC7 方案） |
| TIM1 | 电机 C/D PWM | `MOTOR_CD_ENABLE = 0` 时不初始化，定时器空闲 |
| TIM2 / TIM3 / TIM4 / TIM5 | 编码器 A / B / C / D | TI12 双边沿，计数周期 65535 |
| TIM6 | 超声波微秒时基 | 自由运行 @1 MHz，不使能更新中断 |
| TIM7 | 调度节拍 | 1 ms 更新中断，驱动 `simple_task` |
| TIM8 | 前照灯 PWM（CH3 / CH4） | 1 kHz |
| TIM12 | 尾灯 WS2812 数据线（**仅改线到 PB14 并置 `WS2812_USE_TIM12=1` 时启用；默认走 PC7 软件时序，不占用 TIM12**） | CH1 → PB14，PWM 模式 1 + CCR1 预装载，800 kHz；该分支未在硬件上验过 |
| TIM9 | 电机 B PWM（CH1 / CH2） | 10 kHz |
| TIM10 / TIM11 | 电机 A（PWM / 方向） | 10 kHz |
| DMA1 Stream0/1/3/5/6/7、DMA2 Stream2/7 | 四路串口收发 | 统一由 `UART_DMA_IRQHandler()` 分发 |
| EXTI9_5 / EXTI15_10 | 超声波 ECHO | 转调 `Ultrasonic_EXTI_IRQHandler()` |

TIM1 在 `MOTOR_CD_ENABLE = 0` 时是唯一完全空闲的高级定时器，可作为后续扩展资源。
两个基本定时器已分别用于超声波时基（TIM6）与调度节拍（TIM7），没有剩余的基本定时器；
若还需低频定时，应向 TIM1 或通用定时器要资源，不要再占用 TIM6 / TIM7。

**TIM12 / TIM13 / TIM14 目前基本空闲**，可作为纯输出比较/PWM 的补充资源。其中
TIM12_CH1 留作尾灯 WS2812 的备用方案（仅改线到 PB14 并置 `WS2812_USE_TIM12=1` 时启用；
默认走 PC7 软件时序，**不占用 TIM12**）。这三个定时器在 F407 上**没有 DMA 请求**
（RM0090 的 DMA 请求映射表里查不到），所以它们只适合"时间基准由硬件给、CPU 负责写比较值"
的小数据量场景，做不了 DMA 批量搬运。需要 DMA 驱动的 PWM 时只能选 TIM2/3/4/5、TIM1、TIM8。

---

## 3 构建与烧录

### 3.1 命令行构建

```bash
bash Project/CMake/build_check.sh      # 在工程根目录执行
# 产物：Project/CMake/obj/firmware.elf
```

构建参数如下：

| 项 | 设置 |
|---|---|
| 工程根 | `ROOT` 由脚本位置退三级定位（脚本位于 `Project/CMake/`） |
| 公共编译 | `-mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard` |
| 优化 | `-O1`；Keil 侧对应 `<Optim>2</Optim>`（MDK 的 `<Optim>` 是 1 基：1 = -O0，2 = -O1）。两侧对齐只为便于比对尺寸，-O0 下功能同样正常 |
| C | `-std=c11`（Keil 侧用的是 `-std=c99`，最终镜像因此差 80 字节，功能等价） |
| C++ | `-std=c++17 -fno-exceptions -fno-rtti -fno-threadsafe-statics` |
| 编码 | `-Wno-invalid-source-encoding`，屏蔽 GBK 字面量告警，生成码不受影响 |
| 字符符号性 | CMake 默认 **signed char**，Keil 工程显式加了 **`-funsigned-char`**，plain `char` 的符号性两边相反。现有代码凡是要判 `> 0x7F` 的地方都先 `(uint8_t)` 转换，所以未出问题，但**新代码别拿 `char` 的符号做判断** |
| 链接 | `armlink --scatter=Project/CMake/stm32f407vet6.sct`，无需 `--cpp` |
| 地址划分 | 代码区 `0x08000000` 起 384 KB，参数扇区 `0x08060000` 起 128 KB，两者不重叠 |

HAL 源文件按 `Libraries/STM32F4xx_HAL_Driver/Src/*.c` 通配编译，因此升级 HAL 必须整库替换，
仅替换 UART 相关文件会导致依赖缺失。

`build_check.sh` **只产出 elf，不生成 bin**。串口 ISP 用的是
`Project/CMake/obj/firmware.bin`，忘记转换就会把上一版固件烧进去，而流程上不会有任何报错，
只有「烧完行为没变」这一个现象。烧录前先补这一步：

```bash
cd Project/CMake/obj
/c/Keil_v5/ARM/ARMCLANG/bin/fromelf.exe --bin -o firmware.bin firmware.elf
```

### 3.2 Keil 工程

`Project/MDK-ARM/` 用于放置 `.uvprojx` 等 Keil 工程文件，与 `Project/CMake/` 互不覆盖。
启动文件位于 `Libraries/CMSIS/Startup/`，两套构建共用；`build_check.sh` 与 `.uvprojx` 各引用一次，改路径要两处同时改。

**两套构建共用源码，但不共用文件列表。** `build_check.sh` 按目录通配收集 `.c` / `.cpp`，
`.uvprojx` 则是显式罗列（通配范围只有 `Middleware/Command/` 与 `Middleware/Allocator/`，
新增目录要同步加通配）。新增源文件只顾一边时，命令行编译照样全过，
Keil 一链接就报 `L6218E: Undefined symbol ...`，现象很像"函数忘了写"。
`Middleware/Command/` 的 C++17 运行时（`cmd_runtime.cpp`、`cmd_hex_parser.cpp`、
`cmd_string_parser.cpp`）就是这样漏掉的，补齐后链接即恢复。
加文件时 `<FileType>` 填 `1` 表示 C、`8` 表示 C++；头文件不用登记。

不打开 GUI 也能校验工程完整性（`-j0` 静默，退出码 0 = 无错无警），但**这条命令只能由用户在
本机执行**：它会重写 `Objects/`、`Project.axf`、`Project_Target.dep` 与 `build.log`，而
`Project/MDK-ARM/` 整个目录按 AGENTS.md 约束 37 属于只读区，AI 不得代跑。

```bash
cd Project/MDK-ARM
/c/Keil_v5/UV4/UV4.exe -b Project.uvprojx -j0 -o build.log
```

工程设置（器件型号、宏定义、文件分组、优化级别）同样由用户在 Keil GUI 里维护，
AI 只读不写。要确认这些设置当前是什么，**读**上次编译留下的产物即可：

| 想知道 | 看哪里 |
|---|---|
| 实际编译选项（`-O` 级别、`-std`、`-D` 宏、`-I` 路径） | `Objects/Project_Target.dep` 里 `F (file)(...)` 那一行的完整参数 |
| 上次编译结果与代码尺寸 | `build.log` 末尾的 `- 0 Error(s)` 与 `Program Size: Code=... RO-data=...` |
| 链接信息（各段大小、调用的库函数） | `Objects/Project.htm` |

**优化级别**：`build_check.sh` 用 `-O1`，`.uvprojx` 里对应 `<Optim>2</Optim>`（MDK 该字段从 1 开始计数，
`1` 就是 `-O0`）。

### 3.3 CMake 目录中的其它资产

| 文件 | 用途 |
|---|---|
| `build_check.sh` | 全量编译与链接，输出编译单元数、失败数与 ROM/RAM 占用 |
| `stm32f407vet6.sct` | 分散加载文件（512 KB Flash / 192 KB RAM） |
| `openocd_daplink.cfg` | CMSIS-DAP（ATK-HS-V3）SWD 配置 |
| `cmd_verify.py` | 串口命令回归测试 |
| `uart_dma_verify.py` | 串口 DMA 通路端到端比对 |
| `imu_verify.py` | IMU 读数抽查 |
| `att_probe.py` | 姿态角与磁力计诊断：看模式/磁场/扫描总线，可切 6 轴或 9 轴并连续采样 |
| `isp_flash.py` | 调试探针不可用时的串口 ISP 烧录 |
| `*.tcl` | OpenOCD 现场探针脚本 |
| `obj/` | 编译输出目录 |

### 3.4 HAL 库版本

工程使用 STM32CubeF4 HAL v1.8.6。选择该版本的原因是 UART 扩展接口
`HAL_UARTEx_GetRxEventType()` 与 `HAL_UART_RXEVENT_TC/HT/IDLE` 从 v1.8.6 起才提供，
串口接收的三事件架构依赖它们。旧版本 v1.8.1 保留在
`Libraries/STM32F4xx_HAL_Driver_v181_backup/`。

`stm32f4xx_hal_conf.h` 属于工程配置而非库文件，不随库替换；其中
`USE_HAL_UART_REGISTER_CALLBACKS = 0`，使用弱回调机制，与工程内重写的
`HAL_UARTEx_RxEventCallback()`、`HAL_UART_TxCpltCallback()` 对应。

### 3.5 烧录

正常路径使用 SWD：

```bash
/d/OpenOCD/xpack-openocd-0.12.0-7/bin/openocd.exe \
  -s /d/OpenOCD/xpack-openocd-0.12.0-7/openocd/scripts \
  -f Project/CMake/openocd_daplink.cfg \
  -c "program Project/CMake/obj/firmware.elf verify reset exit"
```

调试探针无法枚举时，可改用 COM7 + ST 系统 bootloader（AN3155）通过串口烧录：

```bash
python Project/CMake/isp_flash.py COM7 115200
```

串口 ISP 的实现要点：串口参数为 8 数据位、偶校验、1 停止位；进入 bootloader 需要
`RTS = 1` 拉高 BOOT0 后再用 `DTR` 产生复位脉冲；扩展擦除命令的载荷为 `FF FF 00`，
该命令只在擦除完成后返回一次 ACK；`GET` 命令返回 N+1 字节，需完整读空后再继续。
擦除为全片擦除，执行前应确认可用的 bin 文件已就绪。

---

## 4 启动流程与任务调度

### 4.1 初始化顺序

`Board_Init()` 位于 `Board/System/bsp_system.c`，按固定顺序完成时钟与全部板载外设初始化：

```c
HAL_Init();            /* SysTick 1 ms */
System_ClockConfig();  /* HSE 8 MHz → 168 MHz，HSE 未起振时回退 HSI */

Timer_Init();          /* 复位时间戳 */
DWT_Init();            /* 微秒延时能力，WS2812 复位（80us）与超声波依赖 */
UART_Init();           /* COM1~COM4，循环 DMA + FIFO */

#if BSP_CAN_ENABLE
    CAN_Init();
#endif

LED_Init();
Beep_Init();      Beep_Enable();
Key_Init();
Battery_Init();
WS2812_Init();
Headlight_Init();
Ultrasonic_Init();
SoftI2C_Init();
Imu_Init();            /* 依赖 SoftI2C */
OLED_Init();
PS2_Init();            /* 默认禁用 */
Encoder_Init();
Motor_Init();          /* 末尾 Motor_Stop()，四路保持高阻 */
Servo_Init();          /* 仅初始化串口，不发送运动命令 */

CMD_Init();            /* 命令运行时与业务命令表 */
CMD_PortInit();        /* 清空接收 FIFO，不注册中断回调 */
```

其中三条顺序约束不可调整：`Imu_Init()` 必须在 `SoftI2C_Init()` 之后；
`CMD_Init()` 与 `CMD_PortInit()` 必须在 `UART_Init()` 之后；
`Ultrasonic_Init()` 依赖 `DWT_Init()` 提供的微秒延时。

板级初始化只管「硬件可用」，业务怎么跑由 `ProgramTask_Init()` 决定：舵机回中、
前照灯默认亮度、以及全部任务的注册都放在这里。两层分开的好处是换业务时不必动
`Board_Init()`，而 `Board_Init()` 也永远不需要知道任务的存在。

### 4.2 调度模型

`User/main.c` 只做三件事：初始化、启动节拍、把剩余时间让给调度器。

```c
int main(void)
{
    Board_Init();          /* 时钟与全部板载外设 */
    ProgramTask_Init();    /* 注册任务，并初始化应用层外设 */
    Timer_TickInit();      /* TIM7 1 ms 更新中断，调度节拍起点 */
    while (1) { (void)Task_Loop(); }
}
```

`TIM7_IRQHandler()` 里只有一个动作 `Task_Tick()`：推进普通任务的计时，并就地执行到期的
硬实时任务。控制类逻辑因此不再与串口打印、OLED 刷屏争抢主循环时间。

任务按运行上下文分成两组：

| 类型 | 上下文 | 周期 | 任务 | 内容 |
|---|---|---|---|---|
| 硬实时 | TIM7 中断 | 5 ms | Safety | `Safety_Step()` 安全状态机 |
| 硬实时 | TIM7 中断 | 20 ms | Chassis | `Chassis_Step()` 里程、轮速、速度环 |
| 普通 | 主循环 | 10 ms | Cmd | `CMD_Task()`、`Ultrasonic_Process()`、`Chassis_PollReport()` |
| 普通 | 主循环 | 20 ms | Key | `Key_Tick()` + `App_KeyPoll()` |
| 普通 | 主循环 | 20 ms | Beep | `Beep_Tick()` |
| 普通 | 主循环 | 20 ms | Pad | `AppPad_Step()` 手柄遥控：解锁状态机 + 底盘/机械臂/灯光下发 |
| 普通 | 主循环 | 100 ms | Display | `US_RefreshDisplay()`、心跳 LED |

`Display` 内部再分频：3 次（约 300 ms）刷一次屏，5 次（约 500 ms）翻转一次 LED1，
出现新按键事件时立即刷新。硬实时任务数量上限固定为 2（`TASK_HARD_REAL_TIME_MAX_COUNT`），
回调返回 `Task_Delay(0)` 表示周期保持不变。

节拍抖动是这次重构的直接收益：改由 TIM7 驱动前，底盘节拍实测在 20~24 ms 之间跳动
并伴有 2.4 ms 尖峰；改由 TIM7 驱动后抖动收敛到 2 µs（19998~20002 µs），
速度环的积分步长因此稳定。

### 4.3 中断上下文的约束

`Safety_Step()` 与 `Chassis_Step()` 及其下游代码运行在 TIM7 中断里，因此：

- 不得阻塞等待，也不得直接调用串口输出。校准报告由状态机写进内部缓冲，
  主循环的 `Chassis_PollReport()` 负责真正发出。
- 安全状态机不再自计时，急停按住时长按固定 5 ms 累加，调用周期必须严格保持。
- 底盘节拍只保留下限保护：间隔不足半个周期（`CHASSIS_TICK_MIN_US`）时忽略，防止重复调用。
- 耗时可能超过周期一半的计算不要放进硬实时任务，否则会挤占 1 ms 节拍本身的裕量。

---

## 5 编码规范

1. 静态全局变量用 `s_` 前缀加大驼峰，外部全局变量用 `g_` 前缀。
2. 结构体、枚举、联合体使用大驼峰加 `_T` 后缀，typedef 保留 `__` 前缀，
   例如 `typedef struct __Xxx_T { ... } Xxx_T;`；枚举值全部大写。
3. 函数命名为「模块名_动宾短语」，下划线不超过两个，例如 `Motor_SetPWM`。
4. 宏全大写，文件名小写下划线，目录名首字母大驼峰，缩写可全大写。
5. 形参与局部变量使用小驼峰；函数指针类型以 `Callback` 结尾。
6. 函数文档注释写在 `.c` 文件中，按 `@brief`、`@param`、`@retval`、`@note` 四段描述。
7. 头文件顺序为：引用、`extern "C"` 判断、宏、类型定义、函数声明、外部变量声明。
8. 注释写在代码段内部，每组代码前说明用途，组间留空行。
9. 指针判空统一写作 `if (ptr != NULL)`。

源码编码方面，`Board/`、`Middleware/`、`User/` 与 `build_check.sh` 使用 GB2312/GBK，
与 Keil MDK 的默认 ANSI 编码一致；`Project/CMake/*.py` 与 `doc/*.md` 使用 UTF-8；
`Libraries/` 保持 ST 原始编码。

---

## 6 系统层

### 6.1 外设封装（`bsp_periph`）

对 HAL 的寄存器级操作做了统一封装，避免在各驱动里重复书写时钟使能与 NVIC 配置：

```c
BSP_GPIO_Init(port, pin, OUT_PP);                        /* 普通模式 */
BSP_GPIO_InitEx(port, pin, OUT_AF_PP, GPIO_AF7_USART1);  /* 复用模式 */
BSP_GPIO_WritePin / BSP_GPIO_ReadPin / BSP_GPIO_TogglePin
BSP_GPIO_ClkEnable(GPIOx);   BSP_TIM_ClkEnable(TIMx);
BSP_USART_ClkEnable(USARTx); BSP_DMA_ClkEnable(DMAx);
BSP_NVIC_Init(IRQn, preemption, sub);
BSP_TIM_Base_Init(TIMx, timeUs, preemption, sub);
```

GPIO 模式枚举 `GPIO_MODE_T` 覆盖输入（含浮空、上下拉、中断触发）、推挽与开漏输出、
复用功能与模拟模式。

### 6.2 时间基准（`bsp_timer` / `bsp_dwt`）

毫秒级计时使用 `HAL_GetTick()`，通过 `Timer_GetDiffMs()` 求差，该函数内部处理计数器回绕；
微秒级计时与延时使用 DWT 周期计数器：

```c
uint32_t Timer_GetDiffMs(uint32_t startTick);
uint32_t DWT_GetTick(void);
void     DWT_DelayUs(uint32_t us);
uint32_t DWT_GetDiffUs(uint32_t startTick);
```

微秒级等待应使用 `DWT_DelayUs()`，不用空循环估算，否则优化等级变化会导致时序失效。

### 6.3 环形 FIFO（`bsp_fifo`）

提供字节流与元素流的统一缓冲实现，串口收发、命令解析均基于它：

```c
void     FIFO_Init(FIFO_T *fifo, uint8_t *buffer, uint32_t elementSize, uint32_t elementCount);
uint32_t FIFO_WriteBuffer(FIFO_T *f, void *element, uint32_t count);
uint32_t FIFO_ReadBuffer (FIFO_T *f, void *element, uint32_t count);
uint32_t FIFO_GetBuffer  (FIFO_T *f, void *element, uint32_t index, uint32_t count);
uint32_t FIFO_MoveBuffer (FIFO_T *f, void *element, uint32_t count);
uint32_t FIFO_GetLength / FIFO_GetRemain / FIFO_IsEmpty / FIFO_IsFull / FIFO_GetCapacity;
void     FIFO_Clear(FIFO_T *f);
```

`FIFO_GetBuffer()` 按索引窥视数据而不出队，`FIFO_MoveBuffer()` 在确认帧完整后再推进读指针，
二者配合可实现「先判断、后消费」的解析流程。

### 6.4 按键状态机（`bsp_key_sm`）

状态机负责消抖与手势识别，不直接访问 GPIO：通过 `inputFunc` 回调读取电平，
因此可以脱离硬件进行逻辑测试。

状态迁移分为单击与双击两条路径：

```text
IDLE → CLICK_DELAY → CLICK → LONG_PRESS
IDLE → DOUBLE_CLICK_DELAY_DOWN → DOUBLE_CLICK_WAIT → DOUBLE_CLICK_DELAY_UP → DOUBLE_CLICK
```

时间参数定义在文件开头的宏中：消抖 20 ms、双击超时 500 ms、长按 1500 ms、连击间隔 50 ms。
按键任务以 20 ms 周期调用，与 20 ms 消抖窗口同一量级，不会漏掉单击；
更长的时间判断都由状态机内部累计时间差完成，与采样频率无关。

事件以位标志形式给出：`CLICK 0x01`、`DOUBLE_CLICK 0x02`、`LONG_PRESS 0x04`、
`REPEAT 0x08`、`PRESS 0x10`、`RELEASE 0x20`。

---

## 7 串口子系统

四路逻辑串口与物理外设的对应关系为：`COM1` = USART1（USB1）、`COM2` = USART2（蓝牙）、
`COM3` = UART5（雷达）、`COM4` = USART3（USB3）。引脚定义见 `01-stm32-hardware.md` 第 2 节。

### 7.1 接收通路

接收采用循环 DMA 加软件 FIFO，接收流启动后不再重启：

```text
UART 接收 → DMA_CIRCULAR(256 B) → HT / TC / IDLE 事件
         → HAL_UARTEx_RxEventCallback()
         → __HAL_DMA_GET_COUNTER() 计算当前写位置
         → 将「上次发布位置 → 当前写位置」的增量写入 RX FIFO(1024 B)
```

三类事件通过 `HAL_UARTEx_GetRxEventType()` 区分。由于只发布增量，FIFO 中不会重复出现旧数据。
接收统计包含 `RxBytes`、`RxErrors`、`RxIdleEvents`、`RxHalfEvents`、`RxFullEvents`、
`RxDroppedBytes` 与 `RxDmaPosition`。

### 7.2 发送通路

发送采用 FIFO 加 DMA，由传输完成中断续发：

1. `UART_SendArray()` 将数据写入 TX FIFO(512 B)，随后启动 256 B 的 DMA 传输；
2. DMA 传输完成中断清除忙标志，调用 `UART_ProcessTx()` 继续发送剩余数据；
3. 启动 DMA 后关闭半传输中断，避免无意义的中断开销。

`UART_SendArrayImm()` 与 `UART_PrintfImm()` 为阻塞版本，仅用于初始化早期 FIFO 尚未就绪的阶段。

### 7.3 接口

```c
void     UART_Init(void);
uint32_t UART_GetRxLength(UartPort_T comX);
uint32_t UART_ReadRx(UartPort_T comX, uint8_t *buffer, uint32_t maxLength);
void     UART_SendArray(UartPort_T comX, uint8_t *array, uint16_t size);
void     UART_SendString(UartPort_T comX, const char *string);
void     UART_Printf(UartPort_T comX, const char *format, ...);
void     UART_VaListPrintf(UartPort_T comX, const char *format, va_list arg);
void     UART_ClearRxFIFO / UART_ClearTxFIFO(UartPort_T comX);
void     UART_SetBaudRate / UART_SetParity / UART_SetStopBits(...);
uint8_t  UART_IsReceivedString(UartPort_T comX, const char *string);   /* 只判断，不出队 */
```

`UART_ProcessTx()`、`UART_ReadRx()` 与各回调内部使用 PRIMASK 关中断，
以保证 FIFO 的单消费者语义。

### 7.4 使用约束

发送接口在 FIFO 满时会先判断当前是否处于中断上下文（`__get_IPSR() != 0`）：
若在中断中则直接丢弃并计入 `TxDroppedBytes`，避免在中断里忙等造成整机卡死。
这一保护只用于规避死锁，中断中不应执行大段打印。

---

## 8 命令中间件

### 8.1 组成

| 文件 | 职责 |
|---|---|
| `cmd.c` | C 入口：`CMD_Init()`、`CMD_Task()`、`CMD_ProcessDFA()` |
| `cmd_runtime.cpp` | C++ 运行时：解析状态机、内存池封装、命令分发表 |
| `cmd_hex_parser.cpp` / `cmd_string_parser.cpp` | HEX 与字符串两种协议的解析器 |
| `cmd_hex.c` / `cmd_string.c` | 框架级公共实现（组包、分词、帮助信息） |
| `cmd_port.c` | 串口适配层：`CMD_IO_UartSink()` 把两条流回显到 UART；`CMD_SendArray()` 走 HEX 通道 |
| `cmd_io.c` / `cmd_io.h` | stdout/stderr 双缓冲：每口 stdout 512 B + stderr 256 B，sink 可替换，零硬件依赖 |
| `cmd_user_hex.c` | 业务 HEX 命令表（已实现 0x01~0x0E，见 §8.5） |
| `cmd_user_string.c` | 业务字符串命令表（28 条）；`CMD_StrBaseInit()` 再注册 `list`/`help`/`test`，**合计 31 条** |
| `cmd_config.h` | 串口数量、`CMD_STR_MAX_REG_COUNT = 40`、错误码（含 `CMD_HEX_ERROR_ARM_BASE`） |
| `Middleware/Allocator/pool.c/.h` | TLSF 内存池：固定缓冲区、O(1) 分配释放、块头 8 字节；独立编译单元 |
| `Middleware/Felis/` + `generated/` | Felis 脚本引擎与 HareParse 生成的 IELR(1) 解析器。**已编进固件**（7 个单元），但 `Board_Init()` 目前不调 `FL_Init()`，`sh_*` 兼容头也没被 `cmd_*` 包含，所以现在只占 Flash 不提供服务。代价见 §11 的尺寸说明 |

### 8.2 前台解析架构

命令的解析与执行都发生在主循环，而不在串口中断中。这一取舍来自实际约束：
F4 的接收完成回调运行在 DMA/IDLE 中断上下文，而命令回复走 `CMD_Printf()`；
当回复长度超过 TX FIFO（512 B，`help` 单次约 2 KB）时，发送接口需要在中断内等待 FIFO 腾空，
而 TX DMA 完成中断与串口中断同优先级、无法抢占，`HAL_GetTick()` 也随之停止，
最终导致整机停在中断中。

因此模块划分为三个入口：

```text
CMD_PortInit()    清空已开启命令解析的串口 RX FIFO，不注册中断回调
CMD_PortProcess() 主循环内取数：UART_ReadRx() → CMD_ProcessDFA()
CMD_Task()        CMD_PortProcess() + CMD_RuntimePoll() + 刷新统计
```

接收架构本身未变，仍是循环 DMA 加 HT/TC/IDLE 事件与软件 FIFO，区别只在于解析位置。

输出侧改为两条流：`CMD_Printf()` 写 stdout 缓冲、`CMD_PrintErr()` 写 stderr 缓冲，
`CMD_StrProcess()` 在命令执行前调 `CMD_IO_Begin()` 清空、执行后调 `CMD_IO_Flush()` 一次性交给 sink。
默认 sink（`CMD_IO_UartSink()`）把两条流都回显到同一个串口；错误码回显、参数错误、
拒绝与失败提示走 stderr，正常结果与帮助文本走 stdout。缓冲满时按字节截断并保留零结尾，
不做动态分配。因为 `cmd_io.c` 不含板级头文件，`Project/Simulation/` 能用 gcc 编译同一份代码，
把 sink 换成 `fwrite` 即可在 PC 上回归输出分离（`bash build.sh && python test_sim.py`，6 项）。

### 8.3 命令口分配

`g_CMD.receiveMode` 为 `0x09`，即仅 COM1 与 COM4 参与命令解析。

`COM2`（USART2，蓝牙）留给蓝牙应用协议，`COM3`（UART5，雷达）为 460800 的连续二进制流，
两者不参与命令解析，`CMD_PortInit()` 与 `CMD_PortProcess()` 会按位图跳过。
这两个口的数据由对应业务通过 `UART_ReadRx()` 自行读取。

### 8.4 字符串命令

基础命令由框架提供 `list`、`help`、`test`，业务命令按模块分组注册，共 25 条。

| 分组 | 命令 |
|---|---|
| 基础 | `list`、`help`、`test` |
| 系统 | `ping`、`ver`、`stat`、`strict <0\|1>`、`bcast <间隔ms\|0>` |
| 指示 | `led <0\|1\|2>`、`beep <0\|N>`、`light <0\|1>`、`bright <0~100>` |
| 机械臂 | `home`、`stop`、`pulse <ID> <us>`、`arm <角度>`、`arm <关节1~5> <值>` |
| 运动 | `motor <v> <w>`、`mstop`、`enc [窗口ms]` |
| 传感 | `us`、`bat`、`i2c`、`imu [帧数]` |
| 按键 | `key`、`keyclr` |

`arm`、`motor`、`enc`、`imu` 注册时使用变参形式，可同时接受一个或两个参数。
机械臂关节序号与总线 ID 一致，均为 1 起始：1 为底座（0~90 度）、2~4 为肩肘腕（不限幅）、
5 为爪子（0~75%）。`pulse` 命令绕过关节映射直接按 ID 下发，用于确认物理 ID。

### 8.5 HEX 命令

帧格式：`0x55 0xAA` + `commandId` + `funcId` + 2 字节长度 + 8 字节时间戳 + payload
+ CRC32 + `0xFFFE`。多字节字段一律**大端**。

| commandId | 功能 | 请求 payload | 成功响应 |
|---|---|---|---|
| `0x01` | 连通性测试 | 空 | OK |
| `0x02` | 设置时间基准 | 空（帧头带 64 位毫秒） | OK |
| `0x03` | 查询板级状态 | 空 | DATA 52 字节 |
| `0x04` | 周期广播状态帧 | 空（由 `bcast` 或 `0x0E` 开启） | DATA 52 字节 |
| `0x05` | 设置底盘速度 | 8 字节：`>f` lineMps + `>f` angularRps | OK |
| `0x06` | 查询状态帧 | 空（与 0x04 同一份） | DATA 52 字节 |
| `0x07` | 机械臂移动到坐标 | 8 字节：`>f` xMm + `>f` zMm | OK |
| `0x08` | 机械臂回零 | 空 | OK |
| `0x09` | 夹爪开合 | 1 字节：0~75 % | OK |
| `0x0A` | 夹爪旋转 | 4 字节：`>f` 度（-90~90） | OK |
| `0x0B` | 里程与航向清零 | 空 | OK |
| `0x0C` | 安全与底盘诊断 | 空 | DATA 20 字节 |
| `0x0D` | 外设控制 | 5 字节：dev + 3 参数 + 1 保留 | OK |
| `0x0E` | 设置广播周期 | 2 字节：`>H` 间隔 ms（0 = 关） | OK |

**funcId**：`0` = OK，`1` = ERROR（payload 1 字节错误码），`2` = DATA。

**错误码**：

| 码 | 含义 |
|---|---|
| `0x01` | 数据长度或 funcId 不匹配 |
| `0x02` | 时间戳无效 |
| `0x03` | 未知命令 |
| `0x04` | 安全闸未开放（PD3 在 OFF 或急停锁存） |
| `0x05` | 参数非法（NaN / 越界） |
| `0x10~0x18` | 机械臂逆解失败，具体值 = `0x10 + ArmStatus_T` |

`0x10~0x18` 这档是给 `0x07` / `0x0A` 用的：上位机能直接区分「x 太小会撞车体」
「超出可达半径」「大臂超限」，不必去解析字符串日志。`ArmStatus_T` 定义见 `bsp_arm.h`。

**52 字节状态帧**（`0x03` / `0x04` / `0x06` 共用，前 12 字节与旧固件完全一致）：

| 偏移 | 字段 | 类型 | 单位 |
|---|---|---|---|
| 0..1 | 前超声波 | uint16 | 0.1 cm，0 无回波 |
| 2..3 | 后超声波 | uint16 | 0.1 cm |
| 4..5 | 电池电压 | uint16 | mV |
| 6..9 | 系统时钟 | uint32 | kHz |
| 10..11 | 运行时间 | uint16 | ms（低 16 位） |
| 12..15 | odomX | float | m |
| 16..19 | odomY | float | m |
| 20..23 | odomYaw | float | rad，逆时针为正，已归一 |
| 24..27 | 实测线速度 | float | m/s |
| 28..31 | 实测角速度 | float | rad/s |
| 32..35 | 左轮速 | float | m/s |
| 36..39 | 右轮速 | float | m/s |
| 40..43 | IMU yaw | float | 度 |
| 44..47 | IMU roll | float | 度 |
| 48..51 | IMU pitch | float | 度 |

带宽：52 字节成帧约 66 字节 ≈ 5.7 ms @115200。20 Hz 占 11%，50 Hz 已到 29%，别报更密。

**20 字节诊断帧（`0x0C`）**：

| 偏移 | 字段 | 类型 | 说明 |
|---|---|---|---|
| 0..3 | 标志位 | uint32 | bit0 硬件使能 / bit1 急停锁存 / bit2 软件使能 / bit3 控制源为 HOST / bit4 参数区有效 |
| 4..7 | 急停触发次数 | uint32 | 累计 |
| 8..11 | 看门狗触发次数 | uint32 | 累计 |
| 12..13 | 看门狗阈值 | uint16 | ms，按当前速度反算 |
| 14..15 | 静默时间 | uint16 | ms，非 HOST 时恒 0 |
| 16..17 | 广播间隔 | uint16 | ms，0 = 未开启 |
| 18..19 | 急停长按门限 | uint16 | ms，解除需连续按住多久（常量 1500） |

这一帧是现场判「车为什么不动」的第一站：使能、急停、控制源三个状态一次拿全。

**外设控制（`0x0D`）**，payload `[dev][p1][p2][p3][p4]`，`p4` 保留：

| dev | 设备 | p1 | p2 | p3 |
|---|---|---|---|---|
| 0 | 蜂鸣器 | 0 停 / 1 常响 / 2 三声短鸣 | — | — |
| 1 | 前照灯 | 索引，`0xFF` = 全部 | 亮度 0~100 | 0 关 / 1 开 |
| 2 | 尾灯颜色 | R | G | B（切到 CUSTOM 常亮） |
| 3 | 尾灯模式 | 0 灭 / 1 自动 / 2 自定义 | — | — |

尾灯必须走 `RearLight_SetColor()` 而不是直接写 `WS2812_SetAll()`：后者会被 20 ms 的
自动模式任务立刻覆盖，现象是「设了颜色一秒就没了」。

**机械臂四条命令不吃电机安全闸**，与字符串 `arm` 保持一致——急停的设计是只锁底盘电机、
不断舵机（断力会让机械臂自由下落，比保持更危险）。要让机械臂停，用 `0x08` 回零或断电。

**可达域 ≠ `ARM_X_MIN/MAX` / `ARM_Z_MIN/MAX`**：那四个数只是**输入编辑范围**。实际可达性由
`Arm_SolveIk()` 按「剥掉 L3 后的腕点」判定：

```
xw = x - L3*cos(alpha)      zw = z - L3*sin(alpha)
d  = sqrt(xw*xw + zw*zw)    要求 30 <= d <= 180 (mm)
```

而 `alpha` 只能取 `s_AlphaPrefer` 里的九档（-45° ~ +30°），**不含竖直 90°**。所以 `z = 360`
只有竖直姿态才成立，实测可达 z 上限约 **270**（需配合 x ≈ 156 才有多档姿态可选）。
反例：`(100, 300)` 在编辑范围内，九档姿态算出的 `d` 都在 217~490，必然回 `ARM_ERR_TOO_FAR`。
ROS 侧做轨迹规划必须按上式筛点，不能把 X/Z 范围当矩形可达域用。

### 8.6 运行时统计

```c
extern CmdRuntimeStats_T g_CMD_RuntimeStats;
/* capacity / usedBytes / peakBytes / liveBlocks / allocFail / invalidFree
   hexFrames / stringLines / crcErrors / stringOverflows / timeouts
   reentryRejected / transmitRejected */
```

内存池容量为 65536 字节（TLSF，块头 8 字节、分配粒度 8 字节），实际峰值占用仅数百字节，
正常用例执行完毕后 `usedBytes` 与
`liveBlocks` 均回到 0。统计中的 `crcErrors`、`reentryRejected` 等字段可用于判断
上位机协议实现是否有问题。

### 8.7 移植要点

新增或替换中间件时，需要同步两处：`cmd_config.h` 中的 `CMD_COM_COUNT` 必须等于
`bsp_uart.h` 中的 `COM_COUNT`，`cmd.c` 中有静态断言校验；`cmd_string.c` 依赖
`bsp_system.c` 提供的 `String_CompareWithoutCase()`。

---