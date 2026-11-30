# 03 BSP 硬件模块接口：bsp_xxx 逐个

> **定位**：每个 `Board/Hardware/bsp_xxx.c/.h` 对外提供什么接口、怎么用、有什么坑。
> **读者**：调用某个外设驱动、或要改驱动的人。
> **关联**：架构与构建见 [02-bsp-architecture.md](02-bsp-architecture.md)；
> 调试与回归见 [04-debug-and-regression.md](04-debug-and-regression.md)。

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
**`05-arm-kinematics.md`**；本节只讲接口与限位常数在哪。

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
`while` 轮询 `CYCCNT`，
**`Project/CMake/build_check.sh` 的 `-O1` 与 Keil 的 `<Optim>2</Optim>` 对齐**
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
统一放在 **`06-oled-ui.md`**，本节不再重复——UI 细节改动频繁，写两遍必然走散。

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
`doc/07-gamepad-control.md`，本节只讲接口与帧格式。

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