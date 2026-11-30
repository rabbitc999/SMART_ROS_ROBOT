# 02 STM32 BSP 架构与模块接口

| 项 | 内容 |
|---|---|
| 目标硬件 | WHEELTEC L150Pro_C30D (2.0)，主控 STM32F407VET6 |
| 软件基础 | STM32F4 HAL v1.8.6 + armclang（C11 / C++17） |
| 对应固件 | 140 个编译单元，ROM 126.64 kB（RO 126.51 kB；Keil 侧待用户重编确认），RAM 90.48 kB（含 64 KiB 命令池、1.5 KiB 池句柄与 4.03 kB 输出双缓冲） |
| 相关文档 | 引脚与电气特性见 `01-stm32-hardware.md`，机械臂运动学见 `03-arm-kinematics.md`，界面样式见 `04-oled-ui.md` |

本文描述 BSP 的软件组织方式：模块如何分层、各外设驱动对外提供什么接口、
串口与命令中间件如何协作，以及在此基础上继续开发时需要注意的约束。
硬件接线与引脚分配不在本文范围内。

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
    ├── MDK-ARM/               Keil 工程文件（.uvprojx）
    └── Startup/               启动汇编，两套构建共用
```

### 1.2 分层规则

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
| 优化 | `-O1`，**必须与 Keil 的 `<Optim>2</Optim>` 一致**（MDK 的 `<Optim>` 是 1 基：1 = -O0，2 = -O1）；退回 `-O0` 会让 WS2812 的 DWT 轮询粒度变粗，白色第一颗偏紫 |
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

**优化级别必须是 `-O1`**：`.uvprojx` 里写 `<Optim>2</Optim>`（MDK 该字段从 1 开始计数，
`1` 就是 `-O0`，写错时功能全对、只有 WS2812 纯白第一颗偏紫）。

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
| `cmd_user_string.c` | 业务字符串命令表（23 条） |
| `cmd_config.h` | 串口数量配置，与 `bsp_uart.h` 的 `COM_COUNT` 保持一致 |
| `Middleware/Allocator/pool.c/.h` | TLSF 内存池：固定缓冲区、O(1) 分配释放、块头 8 字节；独立编译单元 |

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
不做动态分配。因为 `cmd_io.c` 不含板级头文件，`Project/Sim/` 能用 gcc 编译同一份代码，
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

## 9 硬件模块接口

各驱动遵循相同形态：一个 `Xxx_Init()` 完成引脚与时钟配置，随后是动作接口与
状态查询接口。本节按模块列出常用接口与使用要点，引脚分配见 `01-stm32-hardware.md`。

### 9.1 LED 与蜂鸣器

```c
void LED_Init(void);  void LED_ON(void);  void LED_OFF(void);  void LED_Turn(void);

void Beep_Init(void);  void Beep_On(void);  void Beep_Off(void);
void Beep_Play(uint32_t onMs, uint32_t offMs, uint32_t cycles);
void Beep_Stop(void);  void Beep_Enable(void);  void Beep_Disable(void);
void Beep_Tick(void);
```

LED 为低电平点亮。蜂鸣器为有源器件，置高即发声，`Beep_Play()` 支持指定单次时长、
间隔与次数；播放期间新的请求会被丢弃，不进入队列。

蜂鸣器依赖两个调用点，缺任一个都不会发声：`Beep_Enable()` 需在 `Beep_Init()` 之后调用，
否则内部使能标记保持为 0；`Beep_Tick()` 需在主循环以 20 ms 节拍累加调用，
否则计时器不会推进。

### 9.2 按键

```c
void  Key_Init(void);  void Key_Tick(void);
KeyVolatge_T Key_GetVoltage(KeyEnum_T key);   KeySM_T *Key_GetSm(KeyEnum_T key);

uint8_t Key_IsClicked / Key_IsDoubleClicked / Key_IsLongPressed / Key_IsRepeated(KeyEnum_T key);
uint8_t Key_HasEvent(KeyEnum_T key, KeyEvent_T event);
uint8_t Key_IsAction(KeyEnum_T key);   uint8_t Key_IsAnyKeyPressed(void);
void Key_ClearEvent(KeyEnum_T key, KeyEvent_T event);
void Key_ResetState(KeyEnum_T key);    void Key_SetEvent(KeyEnum_T key, KeyEvent_T event);
void Key_ClearAll(void);
void Key_Set*Callback(...);            /* up / down / click / long / double / repeat / idle */
```

使用该模块需要遵循以下约定。

`Key_Is*()` 系列在读到事件后会清除对应标志位，因此判断顺序固定为长按、双击、连击、单击，
否则长按会被误判为单击。

事件消费点在全工程中只保留一处，即 `User/main.c` 中的 `App_KeyPoll()`。该函数统一派发
串口日志、OLED 重绘与蜂鸣请求。新增业务逻辑应继续加在此处，不要再另外轮询 `Key_Is*()`，
否则两处读取会互相吞事件。

事件计数由 `Key_GetStat()` 提供：

```c
typedef struct { uint16_t click, dblClick, longPress, repeat; } KeyStat_T;
void Key_GetStat(KeyEnum_T key, KeyStat_T *stat);
void Key_ResetStat(void);
```

计数在 `Key_Tick()` 内部完成，做法是先取出本次新增的事件位再累加，不清除原始标志，
因此查询与显示不会影响正常的事件消费：

```c
uint8_t nowBits = (uint8_t)s_KeySm[key].event;
uint8_t fresh   = (uint8_t)(nowBits & ~s_EventSeen[key]);
/* 按 DOUBLE > LONG > REPEAT > CLICK 的优先级只计一次 */
s_EventSeen[key] = nowBits;
```

双击在第二次释放时会同时置位 `CLICK`，依靠上述优先级可避免重复计数。

### 9.3 电机与编码器

```c
extern uint8_t g_MotorEnableFlag;
void    Motor_Init(void);   void Motor_Stop(void);
void    Motor_SetPWM(MotorSelect_T index, int16_t pwm);        /* 绝对值 ±16799 */
int16_t Motor_SetPercent(MotorSelect_T index, float percent);  /* -100 ~ 100 */
void    Motor_SetDirection / Motor_GetDirection(MotorSelect_T index);
void    Motor_SetMode(MotorMode_T mode);
void    Motor_Enable / Motor_Disable(MotorSelect_T index);

void     Encoder_Init(void);   void Encoder_Clear(void);
int16_t  Encoder_GetCounter(EncoderSelect_T index);
```

电机驱动为 TB6612 双输入差动方式：一路给定满占空比，另一路给定差动占空比，两者差值决定转速。
PWM 时基为 10 kHz（PSC = 0，ARR = 16799），`Motor_SetPercent()` 将百分比直接映射到
±16799 的计数值。

本项目仅使用 A、B 两路。`bsp_motor.h` 中的 `MOTOR_CD_ENABLE` 默认为 0，
C/D 通道在四处被预处理指令排除：GPIO 初始化、TIM1 整段初始化、`Motor_WriteChannel()`
的分支以及 `Motor_SetPWM()` 的入口检查。需要四轮驱动时可在编译命令中通过
`-DMOTOR_CD_ENABLE=1` 临时开启。

停止电机应调用 `Motor_Stop()`，它把两路输入置为低电平，使电机进入高阻滑行。
双输入模式下写 0% 占空比会使两路都输出满占空比，等同于短路制动，不能用作停机手段。

`PD3` 为外部拨码开关，低电平有效，`g_MotorEnableFlag` 只是软件屏蔽位。
实测给 A、B 正向 PWM 时编码器计数为负，速度环需统一取反。
`Encoder_GetCounter()` 读取后会将计数器清零，返回值为上次读取以来的增量，
累计里程需在应用层自行累加。

### 9.4 总线舵机

逆解公式（$	heta_5$、$	heta_4$、$	heta_3$）、可达性判据与工作空间数值见
**`03-arm-kinematics.md`**；本节只讲接口与限位常数在哪。

```c
void     Servo_Init(void);                                    /* 仅初始化串口 */
uint8_t  Servo_GetId(ServoJoint_T joint);                     /* 关节 → 总线 ID */
float    Servo_ClampAngle(ServoJoint_T joint, float angle);
float    Servo_ApplyDirection(ServoJoint_T joint, float angle);
uint16_t Servo_AngleToPulse(float angle);
uint16_t Servo_JointAngleToPulse(ServoJoint_T joint, float angle);
void     Servo_SetAngle / Servo_SetGripper / Servo_SetAllAngle / Servo_SetPulse(...);
void     Servo_SendCommand(uint8_t servoId, uint16_t pulseUs, uint16_t timeMs);
void     Servo_SendRaw(char *command);
void     Servo_StopAll(void);   void Servo_Reset(void);
```

机械臂共 5 个自由度，通过两张映射表控制，调整行为时只需修改表内容：

```c
static const uint8_t s_ServoIdMap[SERVO_JOINT_COUNT]  = { 1, 2, 3, 4, 5 };      /* 底座至爪子 */
static const int8_t  s_ServoDirMap[SERVO_JOINT_COUNT] = { -1, -1, -1, -1, +1 };  /* 关节 1~4 取反 */
```

角度换算链路固定为限幅、方向、脉宽三步，最后由一次浮点到无符号整型的转换完成：

```text
Servo_ClampAngle() → Servo_ApplyDirection() → Servo_AngleToPulse()（1500 + 2000 × angle / 270 μs）
```

对外接口 `Servo_JointAngleToPulse()` 封装了这条链路，下发与回显都应通过它取值，
以保证两者一致。任何需要显示的脉宽值同样必须经由该接口获得。

浮点转无符号整型前需确认取值为正。若按
`(uint16_t)(SERVO_INIT + (uint16_t)(RANGE * angle / 270.0f))` 的方式书写，
负角度时内层转换属于未定义行为，Cortex-M4 的 `VCVT.U32` 会将其饱和为 0，
脉宽恒为 1500 μs，表现为正角度可动、负角度无响应。

底座行程为 0~90 度，肩、肘、腕不限幅，爪子为 0~75%。舵机到达机械限位并堵转后会触发
过载保护并停止输出，此时需发送 `stop`（`#255PDST!`）或重新上电恢复。
`Servo_Init()` 不会自动发送归零或运动命令，避免上电误动作。

### 9.5 WS2812 与前照灯

```c
void WS2812_Init(void);   void WS2812_SetPixel(uint8_t index, uint8_t r, uint8_t g, uint8_t b);
void WS2812_WriteAll(void);   void WS2812_Clear(void);   void WS2812_SetAll(uint8_t r, uint8_t g, uint8_t b);

void    Headlight_Init(void);
void    Headlight_On / Off / Toggle / Set(uint8_t index, ...);
void    Headlight_AllOn / AllOff(void);
void    Headlight_SetBrightness(uint8_t index, uint8_t percent);
void    Headlight_AllSetBrightness(uint8_t percent);
uint8_t Headlight_GetBrightness(uint8_t index);
```

WS2812 为 2 颗级联，数据顺序 GRB。
`WS2812_SetPixel()` 只更新缓存，需调用 `WS2812_WriteAll()` 才会锁存并输出。

**数据线：PC7（默认，不用改线）/ PB14（改线后可选，走 TIM12_CH1 硬件 PWM）。**

PC7 版用 CYCCNT 做绝对时刻基准，168 MHz 下：

| 参数 | 周期数 | 时间 | 说明 |
|---|---|---|---|
| 位周期 | 210 | 1250 ns | 由 `base += 210` 递增保证，不受轮询超调影响 |
| 0 码高 | 67 | 399 ns | 规格 400 ±150 |
| 1 码高 | 134 | 798 ns | 规格 800 ±150 |
| 复位低电平 | — | 80 µs | 规格 >50 µs |

**GPIO 必须用 `BSP_GPIO_FastModeInit()`。** `BSP_GPIO_Init()` 固定配
`GPIO_SPEED_FREQ_LOW`（2 MHz），800 kHz 方波的边沿会被拉圆，示波器按 50% 阈值
量出来的高电平比设定值宽几百 ns —— 这正是早期"0 码高 1.15 µs"的主因。
另外三条时序约束：上升沿对齐到基准时刻（不能"先拉高再等"，否则循环开销算进
高电平且逐位累积）、直接写 `BSRR`、每位检查落后量（超过 4 个位周期就重同步）。
还有一条：**脉宽要在拉高之前算完**，否则那几条指令被夹在上升沿和高电平结束之间。

上表三个时间值已用示波器实测达标（位周期 1.25 µs / 0 码高 0.40 µs / 1 码高 0.80 µs），
目视侧纯红、纯白两颗均正。但这些数据是在 **`-O1`** 下量的：`WS2812_WriteAll()` 靠
`while` 轮询 `CYCCNT`，-O0 下每圈十几条指令，判据落地时刻晚于设定值，白色第一颗会偏紫。
**`Project/CMake/build_check.sh` 的 `-O1` 必须与 Keil 的 `<Optim>2</Optim>` 保持一致**
（MDK 的 `<Optim>` 从 1 开始数，`1` 就是 `-O0`；改完可查
`Project/MDK-ARM/Objects/Project_Target.dep`，里面应全是 `-O1`）。

**改线到 PB14 后可切 TIM12_CH1 硬件 PWM**（`WS2812_USE_TIM12` 置 1）：
`PSC=0`、`ARR=104` → 105 tick = 1.25 µs，1 tick = 11.9 ns；
`CCR_T0H=34`（404.8 ns）、`CCR_T1H=67`（797.6 ns）。位周期由硬件保证，
软件只在每个 update 事件后改一次 `CCR1`。该分支的相位对齐靠
`CCR1 := CcrAt(0)` 后紧跟 `EGR := UG` —— UG 在硬件上同时完成"影子寄存器搬运 +
`CNT` 归零"，因此 bit0 的宽度与相位都是精确的。若改成"写 `CNT=0` 再写 `CCR1`"，
两者之间会隔着一次函数调用和几次地址装载（实测 120~240 ns），
足够把 1 码（797 ns）削进 0 码区间，整帧错位。

**TIM12 在 F407 上没有 DMA 请求**（RM0090 的 DMA 请求表不含 TIM9~TIM14），
所以两个分支都做不成「PWM + DMA 全硬件刷屏」，48 bit 期间都要关中断约 60 µs。

`WS2812_WriteAll()` 发送 48 bit 期间关全局中断（约 60 µs，对 5 ms/20 ms 控制节拍
无影响），并用**保存-恢复 `PRIMASK`** 的方式实现，不能用 `BSP_ENABLE_INT()`——
后者是无条件 `__set_PRIMASK(0)`，而 `WS2812_Init()` 内部的 `Clear()` 会在
全局中断尚未打开时调用它，从而把中断提前放出来。

`bsp_ws2812.c` 顶部有 `WS2812_USE_TIM12` 开关（**默认 0**，走 PC7 不改线）。
置 1 切换到 PB14 + TIM12 硬件 PWM，前提是尾灯数据线已经改到 PB14。

前照灯通过 TIM8 输出 1 kHz PWM 实现调光。时基为 1 MHz 计数、ARR = 999，
一个周期恰好 1000 个计数，因此比较值等于百分比乘以 10。

### 9.6 超声波

```c
void     Ultrasonic_Init(void);
void     Ultrasonic_Process(void);                     /* Cmd 任务每 10 ms 调用 */
void     Ultrasonic_Trigger(UltrasonicId_T id);        /* 手动触发，非阻塞 */
void     Ultrasonic_SetAutoPoll(uint8_t enable);
uint8_t  Ultrasonic_IsMeasuring(UltrasonicId_T id);
uint32_t Ultrasonic_GetEchoUs(UltrasonicId_T id);
float    Ultrasonic_GetDistanceCm(UltrasonicId_T id);  /* 读缓存，不阻塞 */
void     Ultrasonic_EXTI_IRQHandler(void);             /* 由 it.c 调用 */
```

驱动为非阻塞设计。TIM6 以 1 MHz 自由运行作为微秒计数器，ECHO 配置为双边沿中断：
上升沿记录当前计数值，下降沿取其差值得到回波宽度，16 位回绕由无符号减法自然处理。

调度由 `Ultrasonic_Process()` 完成，每 30 ms 判定超时，每 20 ms 交替触发前后两路，
同一时刻只测量一路以避免声波串扰。每路维护长度为 3 的滑动窗口并输出中位数，
样本不足时返回最近一次有效值。

距离换算为 `echo_us / 58`，无回波时返回 0。由于边沿时刻在中断内读取，
存在数微秒的响应延迟，对应约 0.1 cm 量级的误差。调试可读取
`s_OkCount[]`、`s_TimeoutCount[]`、`s_EchoUs[]`、`s_MeasureState[]`。

### 9.7 OLED

驱动使用软件 SPI，显存为 8 页 × 128 列，与 SSD1306 的页地址模式一致。
`OLED_ROTATE_180` 为 1 时通过段重映射与 COM 扫描方向实现 180 度显示，不影响显存排列。

绘制接口包括 `OLED_DrawPoint`、`DrawLine`、`DrawRectangle`、`DrawCircle`、`ShowImage`、
`ShowCharEx`、`ShowStringEx`、`ShowNumEx`、`ShowSignedNum`、`ShowHexNum`、`ShowBinNum`、
`ShowFloatNum` 与 `OLED_Printf`。刷新使用 `OLED_Update()` 或 `OLED_UpdateArea()`。
字体包含 8×16 与 6×8 两套 ASCII 字库，分别通过 `OLED_FONT_8X16` 与 `OLED_FONT_6X8` 引用。
中文用 `Board/Hardware/bsp_oled_cn.c` 的 16×16 字模表（当前 283 字），由
`Project/CMake/gen_cn_font.py` 扫描 `User/*.c|*.h` 与 `bsp_arm.c` 的字符串字面量自动生成。
**改完界面文案必须重跑一次脚本**，漏字不会报编译错误，只会在屏幕上变成空心方框。

应用层的界面排版（栅格、字号、反白、各组件尺寸、首页逐行坐标、宽度账）
统一放在 **`04-oled-ui.md`**，本节不再重复——UI 细节改动频繁，写两遍必然走散。

这里只固定一条接口约定：菜单页由 `gui.c` 的 `GUI_DrawTitle()` / `GUI_DrawRow()`
统一排版，自定义页（首页、各状态页）自己调 `OLED_ShowStringEx()` 并遵守 `04` 的边距表。

显示策略：`Display_Task` 每 **100 ms** 调一次 `GUI_Step()`。静态页只在按键事件后重绘；
实时页（姿态、测距、底盘、标定进度）由 `tickRefresh` 标记，每 2 拍即 **200 ms** 强制重绘
（`gui.h` 的 `GUI_TICK_REFRESH_DIV`）。数值格式化走 `GUI_FmtFloat` / `GUI_FmtInt` 等
自带的整数实现，不依赖浮点 printf。逐行重绘前不必整屏清，`OLED_UpdateArea()` 会覆盖干净。

### 9.8 软件 I2C 与 IMU

```c
int8_t SoftI2C_Init(void);
int8_t SoftI2C_WriteByte(uint8_t devAddr, uint8_t regAddr, uint8_t data);
int8_t SoftI2C_ReadByte (uint8_t devAddr, uint8_t regAddr, uint8_t *data);
int8_t SoftI2C_ReadReg  (uint8_t devAddr, uint8_t regAddr);
int8_t SoftI2C_WriteMultiBytes / SoftI2C_ReadMultiBytes(uint8_t devAddr, uint8_t regAddr, ...);
int8_t SoftI2C_ProbeDevice(uint8_t devAddr);

int8_t      Imu_Init(void);   int8_t Imu_Update(void);
uint8_t     Imu_GetAddress(void);   uint8_t Imu_GetWhoAmI(void);
const char *Imu_GetChipName(void);  const ImuData_T *Imu_GetData(void);
uint32_t    Imu_GetErrorCount(void);
uint8_t     Imu_ScanBus(void);   uint8_t Imu_GetScanCount(void);
uint8_t     Imu_GetScanAddress(uint8_t index);
```

软件 I2C 接口的 `devAddr` 参数为 7 位地址，驱动内部左移一位后与读写位组合，
即 `(devAddr << 1) | dir`。

IMU 驱动支持自动识别三款芯片：先读取 MPU 家族的 `WHO_AM_I`（`0x75`），
取值 0x68 识别为 MPU6050，0x71 或 0x73 识别为 MPU9250；
若不匹配则切换到 ICM20948 的 Bank0 读取 `0x00`，取值为 0xEA 即确认。
本板实测为 ICM20948，地址 0x68。

两款芯片的数据寄存器排列不同，连读顺序需分别处理：

| 芯片 | 起始寄存器 | 14 字节顺序 |
|---|---|---|
| MPU6050 / MPU9250 | `0x3B` | 加速度 6 + 温度 2 + 陀螺 6 |
| ICM20948 | `0x2D` | 加速度 6 + 陀螺 6 + 温度 2 |

量程统一配置为 ±2 g 与 ±250 dps，对应 16384 LSB/g 与 131 LSB/dps。
温度换算分别为 MPU 的 `raw / 340 + 36.53` 与 ICM20948 的 `raw / 333.87 + 21`。
ICM20948 初始化需要切换 Bank：先在 Bank0 复位并开启加速度计与陀螺仪，
再在 Bank2 配置量程，最后切回 Bank0 读取数据。

静止平放实测值为加速度 Z 轴约 1006~1012 mg、各轴角速度小于 2 dps、温度约 30 ℃。

`Imu_Update()` 不只是 `imu` 命令在用：姿态任务每 20 ms 也会调一次。
一次 14 字节读取耗时约 2~3 ms，不适合放入 1 kHz 中断或硬实时任务。

#### 9.8.1 片内磁力计 AK09916

ICM20948 内含 AK09916 三轴磁力计，但它在芯片内部的辅助 I2C 总线上，
默认不可见。要让它出现在主总线（7 位地址 `0x0C`）上，必须打开旁路：

```c
USER_CTRL(0x03)    bit5 I2C_MST_EN = 0   /* 关掉内部主控，别占用旁路 */
INT_PIN_CFG(0x0F)  bit1 BYPASS_EN  = 1   /* 打开旁路 */
```

这两个寄存器**只在 Bank0 存在**。Bank2 下同样的地址是陀螺零偏寄存器，
在那里写只会把零偏改掉而旁路一个字都没打开——现象就是 `i2c` 扫不到 `0x0C`，
`att 9` 报「磁力计探测失败 rc=-1」，而且没有任何别的线索。
所以 `Imu_MagBypass()` 每次都会先 `BANK_SEL = 0x00`，写完再回读
`INT_PIN_CFG` 确认 bit1 真的置上了，回读失败返回 `-4`。

磁力计初始化与读取：

```c
int8_t Imu_MagInit(void);        /* 0 成功，-1 通信失败，-2 型号不符，-3 非 ICM20948，-4 旁路没生效 */
int8_t Imu_UpdateMag(void);      /* 读 ST1 + 6 字节数据 + TMPS + ST2 共 9 字节 */
uint8_t Imu_IsMagReady(void);
const ImuMagData_T *Imu_GetMag(void);
```

- `WIA2`（`0x01`）= 0x09 确认型号；随后 `CNTL3 = 0x01` 软复位，`CNTL2 = 0x08`
  进连续测量模式 2（100 Hz）
- 数据寄存器 `HXL/HXH ... HZH` 为小端，换算系数 0.15 µT/LSB
- **ST2（`0x18`）必须读走**，否则 AK09916 不释放本次测量、`ST1` 的 DRDY 不再置位。
  注意 `0x17` 是 TMPS 温度而不是 ST2，所以从 `0x10` 要读 **9 字节**（0x10~0x18），
  只读 8 字节正好把 ST2 漏掉；读完还要看 ST2 的 bit3 `HOFL` 溢出位，置位就丢帧
- 本板实测总场 46~51 µT，水平分量 45~50 µT，垂直分量只有 8~10 µT
  （垂直分量偏小，怀疑电机铁件造成的硬磁偏置，尚未做椭球拟合标定）

> 磁力计只在 9 轴模式下读取（姿态任务里每 4 拍读一次，12.5 Hz；`att magcal` 采集期间
> 提到每拍都读，即 50 Hz，否则转两圈也采不到几个点，且此时磁力计不参与姿态修正）。
> 6 轴模式下虽然已初始化，但缓冲区一直是 0，`att` 因此不打印磁场行。

### 9.9 电池与电位器

```c
void     Battery_Init(void);
uint16_t Battery_GetAdc(uint32_t channel);
float    Battery_GetVoltage(void);          /* 返回伏，不是毫伏 */
uint16_t Battery_GetPotentiometer(void);
uint16_t Battery_UpdateVdda(void);          /* 读 VREFINT 重算 VDDA(mV) */
uint16_t Battery_GetVddaMv(void);           /* 取缓存值，供换算和诊断 */
```

换算链：

```
Vbat  = raw/4096 × VDDA/1000 × 11.0 × revise
VDDA  = 3300mV × VREFINT_CAL / raw(IN17)      /* 出厂校准值在 0x1FFF7A2A */
```

VDDA 不再假设 3.3 V，而是用内部基准 VREFINT 反算（写法同 LL 库
`__LL_ADC_CALC_VREFANALOG_VOLTAGE`）。本板实测 VDDA **3241 mV**，
配 11:1 分压、系数 1.00，对万用表 11.500 V 读到 11.499 V。通道分配见 `01-stm32-hardware.md` 第 13 节。

⚠️ 两个容易踩的点：①`HAL_ADC_Init()` 在本版 HAL 里**不碰 CR2.ADON**，
校准前要显式 `__HAL_ADC_DISABLE()`；②**F4 的采样时间寄存器是反的**，
`SMPR2` 管 IN0~IN9、`SMPR1` 管 IN10~IN18。

### 9.10 CAN

CAN 驱动保留完整实现（500 kbps，32 位掩码过滤器），但 `BSP_CAN_ENABLE` 默认为 0，
`Board_Init()` 不会调用 `CAN_Init()`，相关引脚保持复位后的默认状态。

```c
void    CAN_Init(void);
uint8_t CAN_SendMessage(uint32_t id, uint8_t *data, uint8_t length);
uint8_t CAN_ReadMessage(CanRxMessage_T *message);
uint8_t CAN_IsMessagePending(void);
```

启用时需把接收引脚按复用功能配置，并补做收发验证。

### 9.11 安全输入

使能开关与急停按钮合并为一个模块，对外提供只读状态与一个总闸判断。

```c
void    Safety_Init(void);
void    Safety_Step(void);          /* 硬实时任务每 5 ms 调用 */
uint8_t Safety_IsMotorEnabled(void);
uint8_t Safety_IsEstopped(void);
SafetyEstopState_T Safety_GetEstopState(void);
uint32_t Safety_GetEstopTripCount(void);
uint32_t Safety_GetEnableSwitchCount(void);   /* 使能开关累计切换次数（诊断） */
uint16_t Safety_GetEstopHoldMs(void);
uint16_t Safety_GetEstopHoldTargetMs(void);
void     Safety_ClearEstop(void);
```

`Safety_Step()` 由硬实时任务以 5 ms 周期精确调用，函数内部不再自计时，两路输入节奏分开：

- **急停**：每拍都读，去抖 2 次（约 10 ms）。瞬时按键，要尽快响应。
- **使能开关**：5 ms 节拍**分频 20 次**得到严格的 100 ms 采样周期，**不读 `HAL_GetTick()`**。
  擦写 Flash 期间 CPU 取指挂起、tick 几乎不前进（见 §9.12 的 `Param_Save()`），
  用 tick 判周期会让使能检测跟着停摆——那 1 秒里拨开关会毫无反应。

使能这一路的去抖是**非对称**的，两个方向要求不同：

| 方向 | 确认次数 | 响应时间 | 理由 |
|---|---|---|---|
| 使能 → 失能（拨到 OFF） | 1 次 | ≤ 100 ms | 危险方向，宁快勿慢；多等一拍车就多走约 100 ms |
| 失能 → 使能（拨回 ON） | 2 次 | 约 200 ms | 换挡瞬间两触点同时断开、被内部下拉读成 0，不确认会把「拨 ON」误判成一次重新授权 |

切换次数由 `Safety_GetEnableSwitchCount()` 累计，`motor` 命令会回显「使能开关 切换 N 次
采样周期 100 ms」。现场判据：**拨一次开关计数应只 +2**（一次失能、一次使能），
+4 以上说明开关接触不良正在抖。

`Safety_IsMotorEnabled()` 是唯一的放开条件，同时要求使能开关在允许侧且急停未锁存。
这个判断只放在 `Motor_SetPWM()` 一处：命令层、PS2 手柄、后续 UI 的所有输出最终都收敛
到该函数，一处设闸即可覆盖全部调用方。

急停状态机分三态：

| 状态 | 含义 | 迁移条件 |
|---|---|---|
| `ARMED` | 正常 | 检测到按下 → `WAIT_RELEASE`，同时停车、清除软件使能、蜂鸣三短 |
| `WAIT_RELEASE` | 已触发，等松手 | 松手 → `LATCHED` |
| `LATCHED` | 已锁存 | 连续按住 1.5 s → `ARMED`，蜂鸣两短；中途松开则计时清零 |

`WAIT_RELEASE` 这一态是必要的：没有它，触发急停的那一次按压只要够长就会被判成解锁动作。

使能开关掉电时调用 `Motor_Stop()` 并清除软件使能标志。**拨回 ON 时会自动恢复**
（`Safety_OnEnableRestored()`）——物理开关拨回本身就是一次明确的授权动作。

「一拨开关轮子就窜出去」的真实成因是底盘还留着拨 OFF 之前的目标速度，与软件标志无关：
那个由 `Chassis_Step()` 的安全闸 0→1 恢复边沿 `Chassis_Stop()` 清掉（§9.10）。
反过来说，早期这里什么都不做、而 `Motor_Enable()` 全工程没有调用点，结果是
**拨一次 OFF 就把电机永久锁死**，只能复位——现场只会当成板子故障。

### 9.12 参数存储

参数驻留在 Flash 最后一个扇区，与代码区物理隔离。

| 项 | 值 |
|---|---|
| 起始地址 | `0x08060000` |
| 扇区 | `FLASH_SECTOR_7` |
| 容量 | 128 KB |
| 占用 | 92 字节（23 个 Flash 字） |
| 寿命 | 10k 次擦写 |

结构体共 92 字节，由魔数、版本、长度、载荷与 CRC 组成：

| 字段 | 类型 | 说明 |
|---|---|---|
| `magic` | `uint32_t` | `0x5041524D`，用于识别空片与脏数据 |
| `version` | `uint16_t` | 结构体变更时递增，当前为 3 |
| `size` | `uint16_t` | `sizeof(Param_T)`，防结构体漂移 |
| `motorDir[4]` | `int8_t` | 方向表，`+1` 表示正占空比前进 |
| `countsPerMeter[4]` | `float` | 每米脉冲数，`0` 表示未标定 |
| `deadZone[4][2]` | `uint16_t` | 正/反向启转临界占空比，单位 0.1%，`0` 表示未标定 |
| `speedKp` `speedKi` | `float` | 速度环参数，`0` 表示未整定 |
| `headlightDefault` | `uint8_t` | 上电前照灯亮度 0~100 |
| `beepEnable` | `uint8_t` | 上电是否允许发声 |
| `encoderSign[4]` | `int8_t` | 编码器计数极性，`+1`/`-1`，默认取 `-motorDir` |
| `magOffset[3]` | `float` | 磁力计硬磁偏置，单位 µT，`att magcal` 生成 |
| `magScale[3]` | `float` | 磁力计水平软磁比例，`1.0` 表示未缩放 |
| `magCalValid` | `uint8_t` | 1 表示上面两组值有效 |
| `pad[3]` | `uint8_t` | 对齐到 4 字节 |
| `crc32` | `uint32_t` | 前 88 字节的 CRC32 |

**零值有专门语义。** 每米脉冲数、死区、速度环参数的 0 都不是"有效值"，而是"未标定"。
读取方必须先判 0 再决定用法，否则会把未标定的 0 当成真实比例算进去。

**校验分两层。** 先比对魔数、版本、长度与 CRC，再对方向表取值、亮度上限、蜂鸣开关做范围检查。
只靠 CRC 不够——半擦除或写入中断可能残留一段自洽但无意义的数据。

**整段重写，不做增量。** 每次保存擦除整个扇区再顺序编程 23 个字，逻辑简单到没有边界情况。
代价是擦除期间 CPU 取指被挂起约 1 秒，`HAL_GetTick()` 在这段时间几乎不前进
（SysTick 只有一次挂起中断），因此各模块基于 tick 的超时判断不会被误触发。
但这一秒内电机仍在通电，`Param_Save()` 内部先调 `Motor_Stop()` 再动 Flash。

**上电不自动写。** `Param_Init()` 只读不写：Flash 无效时用默认值填 RAM 并标记
`Param_IsStored() == 0`，由调用方决定何时落盘。否则每次开机都擦一遍扇区，毫无必要。

配套命令：

| 命令 | 作用 |
|---|---|
| `param` | 打印当前 RAM 值与 Flash 是否有效 |
| `param save` | 写入 Flash，先停车，约卡 1 秒 |
| `param load` | 从 Flash 重新载入并下发到各模块 |
| `param default` | 恢复默认值，只改 RAM，需再 `param save` 才落盘 |

参数区里的 `motorDir[]` 同时决定电机输出极性和编码器计数极性。方向标定不再提供独立命令，
改在参数区做：改 `motorDir` 后 `param save` 固化，不必改代码重烧。

### 9.13 差速底盘测速与速度环

左轮 A、右轮 B，正占空比即前进。换算链路自下而上分三层。

**第一层：编码器计数到轮速。** 霍尔编码器正交解码 4 倍频，减速比 30，线数 13，
据此每轮转一圈 1560 个计数；轮径 **85 mm**（实测外径），周长 0.26704 m，折算每米 5842 个计数。

> 轮径曾按 65 mm 写，导致每米计数偏大 30.8%，报告的速度和距离只有真值的 76.5%，而速度环又把错误反馈拉回目标值，表现为「闭环看着准、实际超速约 31%」。85 mm 仍是理论值，实车跑直线标出来的值会比 5842 略大（轮胎受压后有效周长变小）。
采样时只取本周期增量，速度等于增量除以「每米计数 × 实际 Δt」。

**第二层：轮速到底盘速度。** 正解为 `v = (vL + vR) / 2`、`ω = (vR − vL) / L`，
轮距 `L = 0.170 m`（实测）。航迹推算用航向中点积分，比直接用起始航向少一半离散误差。

**第三层：底盘速度到轮速。** 逆解为 `vL = v − ω·L/2`、`vR = v + ω·L/2`，
这一对公式与正解互为反函数，标定轮距时只需要改一个常数。

采样周期固定 20 ms，由 TIM7 硬实时任务保证；Δt 仍取 `Timer_GetUsTicks()` 的实际间隔
而不是标称值。这样即便某拍被更高优先级中断挤长，用实际 Δt 换算也只影响这一拍的噪声，
不会累积成系统性速度误差。间隔超过 100 ms 视为断拍，
照常读掉计数避免累积，但不更新速度也不跑控制。

控制律为前馈加 PI：

```c
out = deadZone * sign(target) + Kp * err + Ki * integral
```

前馈只在死区已标定（非 0）时加入，未标定就跳过，不猜。积分限幅 0.5，
输出限幅 ±100。`Kp = Ki = 0` 时退化为纯前馈，等价开环。
默认增益 `Kp = 100`、`Ki = 400`，单位是「百分比每（米每秒）」，实车需要再调。

**低速量化误差要注意。** 20 ms 窗口下，一个计数相当于 6.5 mm/s。
目标 0.1 m/s 时量化误差约占 6%，靠积分平滑可以接受；若要做更精细的低速控制，
可以把 `CHASSIS_TICK_US` 调到 50000，代价是环路带宽降到 20 Hz。

安全闸与急停的联动是硬连线到输出的：`Safety_IsMotorEnabled()` 为 0 时
这一拍不清积分、不写输出、直接 `Motor_Stop()`，避免解锁瞬间积分顶满冲出去。
目标从静止或大幅变化时也会清积分，防止旧积分造成过冲。

| 命令 | 含义 |
|---|---|
| `motor 0.1 0.2` | 前进 0.1 m/s，同时自转 0.2 rad/s |
| `motor 0.1 0` | 直行 0.1 m/s |
| `motor 0 0.5` | 原地自转 0.5 rad/s |
| `motor 0 0` | 停车 |
| `motor` | 打印目标值、实测值、两轮速度、里程与航向 |

### 9.14 手柄遥控

这一块分成两层，是两个模块、两个头文件：

| 层 | 文件 | 职责 | 主要接口 |
|---|---|---|---|
| 驱动（Board） | `Board/Hardware/bsp_gamepad.c` | 拼帧、BCC、快照发布、链路超时 | `Gamepad_Init/Poll/GetState/IsLinkAlive/GetStats` |
| 应用（User） | `User/app_pad.c` | 解锁状态机、底盘 v/w、机械臂、夹爪、前照灯 | `AppPad_Init/Step/GetMode/Disable/SetSpeedLimit/GetMax*/GetTarget*` |

驱动**不含任何控制语义**：它不知道哪个键管底盘、也不知道底盘存在，只回答
「手柄现在是什么状态」。车辆行为全部在 `User/app_pad.c`——换接收源
（PS2、上位机转发、串口遥测）时只换驱动，APP 不用重写。

```c
/* 驱动层：Board/Hardware/bsp_gamepad.h */
void          Gamepad_Init(void);
uint8_t       Gamepad_Poll(void);          /* 每 20 ms 无条件调：读走 FIFO + 判掉线 */
uint8_t       Gamepad_GetState(GamepadState_T *state);
uint8_t       Gamepad_IsLinkAlive(void);
void          Gamepad_GetStats(GamepadStats_T *stats);

/* 应用层：User/app_pad.h */
void          AppPad_Init(void);
void          AppPad_Step(void);           /* 普通任务每 20 ms 调用 */
AppPadMode_T  AppPad_GetMode(void);
uint8_t       AppPad_IsEnabled(void);
uint8_t       AppPad_NeedCenter(void);
void          AppPad_Disable(void);
void          AppPad_SetSpeedLimit(float linearMps, float angularRps);
float         AppPad_GetMaxLinear(void);
float         AppPad_GetMaxAngular(void);
float         AppPad_GetTargetLinear(void);
float         AppPad_GetTargetAngular(void);
```

接收链路是 BT10 蓝牙模块的手柄连接模式：模块插在 4P 蓝牙座（COM2，9600 8N1），
单击模块按键配对 RC500 手柄后，手柄状态按 14 字节帧从模块 TX 连续吐出。
`Gamepad_Init()` 只做一件事——把 COM2 的接收回调接到本模块；拼帧与校验在串口 DMA
中断里完成，全程无阻塞。

| 字节 | 内容 |
|---|---|
| 0~2 | `AA 55 0A`，长度字段恒为 10 |
| 3~6 | LX / LY / RX / RY，0~255，0x80 约中位 |
| 7~10 | LT / RT，16 位小端，实际只出现 `0x0000` 与 `0x00FF` |
| 11~12 | KEY，16 位小端按键位图 |
| 13 | BCC，前 13 字节逐字节异或 |

按键位：0~3 方向键、4 START、5 SELECT、6 L3、7 R3、8 LB、9 RB、10 HOME、11 FN、
12 A、13 B、14 X、15 Y。RC500 不上报 HOME 与 FN，这两位恒为 0。

控制映射（全部只在「遥控中」生效）：

| 输入 | 作用 |
|---|---|
| 左摇杆前后 | 线速度，前推为正；死区 ±25 之外的行程重新拉伸到满量程 |
| 右摇杆左右 | 角速度，右推为负（与逆时针为正的约定一致） |
| X 键 | 刹车：按住即 `Chassis_Stop()`，角速度一起清零 |
| B 键 | 油门：按住按上限前进（上限由 `pad speed` 设定，默认 0.5 m/s） |
| LT / LB | 机械臂末端 `x` 减 / 增，每 100 ms 走 1 mm（10 mm/s） |
| RT / RB | 机械臂末端 `z` 降 / 升，每 100 ms 走 1 mm（10 mm/s） |
| A / Y | 夹爪松开（置 0 %）/ 夹取（置 75 %），一步到位 |
| 方向键 ← / → | 爪旋转 −/+ 3 度，每 100 ms 一步（−90~90 度） |
| 方向键 ↑ / ↓ | 前照灯亮度 +/− 10 %，每 150 ms 一步（0 % 即灭，两路同调） |
| SELECT | 单击打开 3 秒解锁窗口；**遥控生效时再按一次 = 退出** |
| START | 退出遥控并停车 |

优先级：**刹车 > 油门 > 摇杆**。刹车按住时不保留转向，因为「按住 X 让车停住」是
手持遥控的第一反应，留着原地拧转反而危险。

摇杆与扳机是两种输入形态：摇杆是连续量，按比例映射；按键与扳机是开关量，
按固定步长每 100~150 ms 走一步（`bsp_gamepad.h` 里的 `GAMEPAD_*_STEP_*`）。
夹爪不步进：`A` 直接置 0 %、`Y` 直接置 75 %，因为夹爪只有「张开到最大」和「夹到底」
两个稳定用途，中间值靠 `arm grip <百分比>` 或菜单调。

机械臂末端取 **1 mm/步**：比舵机分辨率还细，按住不放是 10 mm/s，图的是点动对位；
每次 `Arm_MoveTo()` 自带 `ARM_MOVE_MS`（300 ms）平滑，新目标每 100 ms 覆盖一次，
实际手感接近「每 300 ms 走到位」，不会一顿一顿。

机械臂遥控的三条约定：

- **目标只在 `Arm_MoveTo()` 成功后才推进**。逆解解不出来的方向停在原地，换个方向
  还能继续走；如果把失败的目标也写入记录，会累积成一个越解越远的点。
- **退出遥控时机械臂保持姿势**，不回 Home。下次解锁按「那时的实际位姿」重新起步，
  避免拿上一条会话的旧目标当起点自己走一段。
- **后照灯（WS2812 尾灯）不接入手柄**。它由 `bsp_rearlight` 的 `auto` 模式按车速与
  转向自己刷，遥控再插一脚会和刹车灯、转向灯抢同一个像素；要改它只有参数区那条路
  （`light rear mode/bright`）。

安全上有两条：遥控默认不生效，必须显式解锁；连续 100 ms 收不到有效帧判为掉线，
立刻退出遥控并停车。手动退出（SELECT / START）与掉线都走 `Chassis_Stop()`，
不会残留速度指令；机械臂停在原地，前照灯保持当前亮度。
解锁状态由 `AppPad_GetMode()` 给出（`APP_PAD_MODE_NO_LINK` / `IDLE` / `ARMED` / `ACTIVE`），
`pad` 命令直接打印它。

> `Gamepad_Poll()` 每拍都会读走并丢弃 COM2 的 RX FIFO。这不是可选优化：该口没有
> 别的消费者，FIFO 写满后底层的发布函数会直接返回，连接收回调都不再触发。
> 换成 `UART_ClearRxFIFO()` 也能清空，但它和中断里的写入存在竞态，因此按消费者
> 身份读走更稳。

按键级的使用说明（哪个键管什么、怎么解锁、出问题先看哪里）在
`doc/05-gamepad-control.md`，本节只讲接口与帧格式。

| 命令 | 含义 |
|---|---|
| `pad` | 打印链路、模式、摇杆、扳机、按键、目标速度与接收统计 |
| `pad speed 0.3 1.0` | 设置遥控速度上限（受底盘限幅约束） |
| `pad off` | 退出遥控并停车 |

### 9.15 姿态解算与 OLED 显示

```c
void   Attitude_Init(void);   void Attitude_Step(void);
void   Attitude_Reset(void);  void Attitude_SetMode(AttitudeMode_T mode);
AttitudeMode_T Attitude_GetMode(void);
uint8_t Attitude_SetModeByName(const char *name);
const AttitudeAngle_T *Attitude_GetAngle(void);
AttitudeStatus_T Attitude_GetStatus(void);
uint8_t Attitude_IsMagUsable(void);
float   Attitude_GetCalibProgress(void);
float   Attitude_GetGyroBias(uint8_t axis);
```

Mahony 互补滤波 + 四元数，由普通任务每 20 ms 调用一次（`Attitude` 任务）。
参数：`Kp = 2.0`、`Ki = 0.05`、磁力计权重 `0.5`、单拍 `dt` 上限 0.10 s。

**两种模式。** 6 轴只用加速度与陀螺：重力能约束 roll/pitch，yaw 没有绝对参考，
靠陀螺积分会缓慢漂移，但完全不受电机电流与车体铁件影响，所以是**默认模式**。
9 轴再加磁力计，yaw 有绝对方位，代价是电机一开磁场就被污染，只有车停着时才准。

**静止校准。** 上电后连续采 80 拍（约 1.6 s）求陀螺零偏，期间角速度超过
25 dps 就判为在动、本次累加作废重来。校准期间 `Attitude_Step()` 只累加不解算。

**yaw 播种。** 从 6 轴切到 9 轴（或 9 轴下 `att reset` 校准完成）时，6 轴积分
出来的 yaw 与真实航向可能差上百度。地磁有垂直分量，Mahony 的叉积误差会把这么大
的 yaw 误差串成俯仰/横滚误差——实测切过去瞬间 pitch 会被顶偏 12°，几秒后才收回。
因此切换那一刻用磁力计直接把 yaw 对齐（`Attitude_SeedYaw()`）：保留 roll/pitch、
重算 yaw 并重写四元数，初始误差接近 0，没有过渡过程。

航向的平衡条件是「把磁向量转到地理系后水平 y 分量为零」：

```text
sin(psi) * hx + cos(psi) * hy = 0   =>   psi = atan2(-hy, hx)
```

`atan2` 的负号不能少。写成 `atan2(hy, hx)` 时种出来的航向与滤波器自己收敛到的
平衡点差 180°，反而会把姿态推得更偏。

**安装角。** `ATTITUDE_MOUNT_YAW_DEG` 描述车头方向相对 IMU `+x` 轴的角度，
输出欧拉角时按 `q_out = q_est ⊗ q_mount` 合成，三个角一起换到车体坐标系。
本车实测 IMU 的 `+x` 指向车尾，取 180°。判据：静止时加速度 Z 轴为 **+1023 mg**
说明机体 z 轴朝上，故 yaw 逆时针为正；车头朝西北时车体航向应为 +45°，
而原始读数 −140.7°，差 185.7°（180° 安装 + 约 5.7° 磁偏角，
固件参考磁北、手机罗盘一般给真北）。

**yaw 与手机罗盘的换算。** yaw 是逆时针为正（z 轴朝上时的右手系），
手机罗盘是顺时针为正，两者互为镜像：

```text
罗盘角 = (360 - yaw) mod 360        例：yaw +33.2  ->  罗盘 326.8 度
```

实测车头朝西北（手机读 326.8 度）时 yaw 为 +33.2 度，误差在 1 度以内，
说明 180 度安装角与本地磁偏角已经一起被这 5.7 度残差吸收掉了。
若要把 yaw 归到「真北 = 0」，把手机罗盘读数代进上式反推 delta 后微调
`ATTITUDE_MOUNT_YAW_DEG` 即可。

**OLED 显示。** 100 ms 刷新一次，四行 8×16 字体：

```text
IMU9 F21 B20      ← 模式 + 前后超声波距离
R+01.2            ← 横滚，右倾为正
P-00.4            ← 俯仰，抬头为正
Y+55.9            ← 航向，逆时针为正（0 = 磁北，正 = 偏西）
```

异常时首行替换为 `!! E-STOP !!`（反显）、`IMU NOT FOUND` 或
`KEEP STILL nn%`（校准进度）。角度按 0.1° 精度显示。

| 命令 | 含义 |
|---|---|
| `att` | 打印状态、模式、三个欧拉角、陀螺零偏，9 轴下附带磁场三轴与模长 |
| `att 6` / `att 9` | 切 6 轴 / 9 轴；切 9 轴会现场探测磁力计，失败时保持 6 轴并给出 `rc`。已经在 9 轴时直接返回，不做探测 |
| `att reset` | 姿态归零并重新校准陀螺零偏，需保持静止 |
| `att magcal` | 开始磁力计标定采集（必须先在 9 轴模式）。期间磁力计提到 50 Hz、且不参与姿态修正 |
| `att magcal stop` | 结算并应用，打印三轴跨度/偏置/比例表；无 `param save` 则掉电丢失 |
| `att magcal reset` | 清除标定，恢复原始读数（参数区里那份也一起清） |

> `att 9` 在已经是 9 轴时不会再探测一次：`Imu_MagInit()` 会软复位 AK09916 并重进
> 连续测量，磁场短暂失真，实测能把已经稳定的 yaw 拽偏约 1 度再慢慢收回。
>
> 冷启动时 `bsp_system` 里那次 `Imu_Init()` 的第一笔 I2C 事务偶发 NACK
> （ICM20948 上电时序比 MCU 长），因此 `Attitude_Init()` 会重试 3 次；
> 已经进入 `NO_IMU` 状态后，`Attitude_Step()` 还会每 2 秒重试一次，
> 模块后插也能恢复，不必重启。

**磁力计标定（`att magcal`）。** 用最小/最大值法：绕车竖直轴水平转满两整圈，
每轴记录 min/max，硬磁偏置取 `(min+max)/2`（圆的圆心），水平软磁把椭圆拉回圆，
比例 = `平均半径 / 本轴半径`，限定在 0.5~2.0 之间。Z 轴通常采不到完整圆，
只修偏置不缩放。

判据不能松：水平两轴跨度都必须 ≥ 30 µT（`IMU_MAGCAL_MIN_SPAN_UT`）且
平均半径 ≥ 15 µT（`IMU_MAGCAL_MIN_RADIUS_UT`），任一不满足就判无效并**保留上一次标定**。
实测**静止不动**时噪声跨度就有 3~5 µT；门槛曾设 12 µT，结果一次静止采集
（跨度 13.5 / 24.45 µT）被误判有效，套上去后磁场模长从 52 µT 塌到 12 µT、姿态被拽偏十几度。

标定结果写进参数区 `magOffset` / `magScale` / `magCalValid`（`PARAM_VERSION` 3），
`Param_Apply()` 时会调 `Imu_SetMagCal()` 装回去。默认仍是 6 轴，标定只对 9 轴生效。

---

## 10 调试与常见问题

| 现象 | 排查方向 |
|---|---|
| 执行命令后整机无响应 | 确认解析不在中断上下文；解析与打印应位于主循环 |
| 蜂鸣器不响 | 检查 `Beep_Enable()` 是否调用、`Beep_Tick()` 是否按 20 ms 节拍推进 |
| 长按被识别为单击 | 检查 `Key_Is*()` 的判断顺序应为长按、双击、连击、单击 |
| 电机停在 0% 却发热 | 双输入模式写 0% 为短路制动，停机应使用 `Motor_Stop()` |
| 编码器读数异常 | 确认读取方式为增量累加，且正向 PWM 时计数为负 |
| 舵机负角度无响应 | 检查浮点到无符号整型的转换是否在取正之后进行 |
| 舵机动作与关节不符 | 用 `pulse <ID> <us>` 逐路确认总线 ID 与关节的对应关系 |
| OLED 显示方向相反 | 修改 `bsp_oled.c` 顶部的 `OLED_ROTATE_180` |
| 轮速读数比真实值小数百倍、电机一给指令就飞转 | `Timer_GetUsTicks()` 返回的是 CPU 周期数而非微秒，见 §10.1 |
| 里程正常但轮速失真 | 同上。`distance += v·dt` 里 `dt` 约掉，所以只暴露在测速上 |
| `calibrate speed` 报「安全闸未开放」 | 使能开关拨到 3V3 一侧（ON）；或急停已锁存，长按 1.5 s 解除 |
| `isp_flash.py` 报「进不了 bootloader」 | 串口必须接板载 USB1（枚举为 COM7），USB3 没有自动下载电路 |
| 校准结果迟迟不打印 | 硬实时任务里不能串口输出，报告须经 `Chassis_PollReport()` 在主循环发出 |
| 底盘或安全节拍抖动大、`间隔` 字段跳动 | 检查是否有别处占用 TIM7，或硬实时任务里混进了超过半个周期的耗时操作 |
| 磁场读数一直不变、`att magcal` 停在「采集 0 帧」 | AK09916 的 ST2（`0x18`）没被读走，传感器不释放测量、DRDY 不再置位。`0x17` 是 TMPS 不是 ST2，必须从 `0x10` 读 9 字节，见 §9.8.1 |
| 标定后磁场模长明显变小、姿态被拽偏 | 采集时车没真的转满两圈，跨度不足却被判有效。`att magcal reset` 清除后重标 |

### 10.1 时基单位契约

`Timer_GetUsTicks()` 与 `Timer_GetDiffUs()` 的单位是**微秒**，两者必须成对使用：

```c
uint64_t startUs = Timer_GetUsTicks();
/* ... */
uint32_t dtUs = (uint32_t)Timer_GetDiffUs(startUs);
float    dtSec = (float)dtUs * 1e-6f;
```

底层是 DWT 的 `CYCCNT`，它计的是 **CPU 周期数**。168 MHz 下一个微秒有 168 个周期，
把它直接当微秒用会差 168 倍。这个错误的表现很有欺骗性：

- `Chassis_Step()` 的 20 ms 节拍门形同失效，实际跑到 6.5 kHz，但打出来的 `周期` 仍是 23000 µs 左右
- 测速 `v = counts / (K · dt)` 里 `dt` 大了 168 倍，轮速被压小 168 倍
- 里程 `distance += v · dt` 里 `dt` 正好约掉，**里程反而是准的**

于是现象变成「里程正常涨、轮速几乎为零」，速度环据此把积分顶满，占空比打满，电机飞转。
排查时若看到「里程和轮速互相矛盾」，先核对时基单位。

`Timer_GetTicks()` 仍然返回原始周期数，供需要周期精度的场合使用。`CYCCNT` 是 32 位，
168 MHz 下约 25.6 s 回绕一次，`Timer_GetDiffUs()` 内部用 32 位无符号减法处理回绕。

### 10.2 烧录口约束

板上有两颗 CH9102F，只有 USB1 那一路带自动下载电路：

| 口 | 串口 | 接到 | 自动下载 | 可 ISP 烧录 |
|---|---|---|---|---|
| USB1 | USART1 PA9/PA10 | COM7 | DTR→NRST、RTS→BOOT0 | 可 |
| USB3 | USART3 PD8/PD9 | COM8 | 无 | 不可 |

USB3 不能用另一条理由：STM32F4 内置 bootloader 的 USART3 固定在 PB10/PB11，
而本板 USART3 重映射到了 PD8/PD9，bootloader 收不到。

板上没有 BOOT0 跳线帽，所以烧录只能走 USB1。若插错口，`isp_flash.py` 会报
「进不了 bootloader」。脚本支持 `--wait-port <秒>`，用于插线后等待端口出现。

**烧录会擦掉参数区**：`isp_flash.py` 默认做全片擦除，Sector 7 里的标定值一并丢失，
烧完 `param` 会报「Flash 无有效数据」。这是预期行为，不是存储坏了。
每次烧录后需要重新 `calibrate speed` 再 `param save`；不想重标就用 `--no-erase`（仅目标区为空白时才安全）。

### 10.3 现场排障脚本

| 脚本 | 用途 |
|---|---|
| `speed_verify.py COM7 read` | 只读检查：`ping`、`ver`、`param`、`motor` |
| `speed_verify.py COM7 flash` | 参数区往返：`save` → `default` → `load` |
| `speed_verify.py COM7 calibrate` | 跑 `calibrate speed` 并等待结果（车轮须架空） |
| `speed_verify.py COM7 drive` | 低速驱动与转向验证 |
| `verify_enable.py COM7` | 轮询 `motor`，量出拨开关到电平翻转的延迟与 `切换` 计数增量 |
| `pad_probe.py COM7 40` | 手柄探头：窗口内操作一遍，输出各轴行程与按下过的按键位 |
| `wheelbase_probe.py COM7` | 轮距标定：原地转指定圈数，用里程反算左右轮距 |

早先用过、现已删除的脚本（`beep_probe.tcl` / `key_event_probe.tcl` 靠 OpenOCD 直接
改写 RAM 里的 `s_Beep`、`s_KeyStat`，结构体布局一变就失效；`wheel_probe.py`
验编码器、`safety_probe.py` 探安全闸，两者已验证完毕且功能被
`speed_verify.py` 与 `verify_enable.py` 覆盖）。

`motor` 无参输出的「计数」一行是现场最有用的信息：它给出上一拍的原始编码器增量。
轮子在转但这里恒为 0，说明编码器没接到或定时器没配好；
这里数值正常而「轮速」偏小，则是 `dt` 单位问题。

---

## 11 回归测试

| 项目 | 命令 | 判据 |
|---|---|---|
| 编译 | `bash Project/CMake/build_check.sh` | `Total: 137, Failed: 0` |
| 命令回归 | `python Project/CMake/cmd_verify.py COM8` | 23 项全部通过 |
| 串口 DMA | `python Project/CMake/uart_dma_verify.py COM8` | 6 组用例逐字节一致，含位置加权和校验 |
| IMU | `python Project/CMake/imu_verify.py COM8` | 能读到 `WHO_AM_I`，加速度模长约 1 g |
| 串口 ISP | `python Project/CMake/isp_flash.py COM7 115200` | 擦除、写入、校验全部完成 |
| 速度环 | `python Project/CMake/speed_verify.py COM7 drive` | 0.1/0.2/0.3 m/s 跟随误差 < 5% |
| 参数往返 | `python Project/CMake/speed_verify.py COM7 flash` | `save` 后报 Flash 有效，`load` 能还原校准值 |
| 调度节拍 | `motor`（空参）输出的「间隔」字段 | 稳定在 20000 µs，抖动不超过 10 µs |
| 手柄链路 | `pad`（模块已配对、手柄开机） | 显示「已连接」，有效帧持续增长，摇杆值随手柄动作变化 |

`cmd_verify.py` 覆盖 `ping`、`ver`、`us`、`stat`、`help`、`led`、未知命令，
以及 HEX 的 0x01 与 0x03 状态帧、宽松模式下的坏 CRC、`strict 1` 后的严格校验等场景。
脚本在打开串口后会立即将 DTR 与 RTS 置低，避免触发 COM7 上的自动下载电路。

---

## 12 扩展接口

BSP 已按功能边界预留扩展点，新增业务时只需改动对应的一处：

1. 按键业务（菜单、急停、示教）加在 `App_KeyPoll()`，该函数是唯一的事件消费点。
2. IMU 周期采样与姿态解算可挂入固定节拍任务，注意软件 I2C 单次读取耗时 2~3 ms。
   这类耗时属于毫秒级，应加普通任务而不要塞进硬实时任务。
3. 恢复四轮驱动时开启 `MOTOR_CD_ENABLE`，并重新标定方向映射表。
4. 接入 CAN 时开启 `BSP_CAN_ENABLE`，同时把接收引脚配置为复用功能。
5. 引入 RTOS 时，`run_tasks.c` 里的任务表可逐条映射为 RTOS 线程，硬实时任务对应
   最高优先级的周期线程，模块接口无需改动。
