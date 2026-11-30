# 04 调试、回归与扩展接口

> **定位**：出问题怎么排查、改了代码怎么验证、扩展接口在哪。
> **读者**：现场排障、跑回归、准备加新模块的人。
> **关联**：[02-bsp-architecture.md](02-bsp-architecture.md) 架构 · 
> [03-peripheral-api.md](03-peripheral-api.md) 模块接口 · 
> [../AGENTS.md](../AGENTS.md) 约束与完成度。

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
| 编译 | `bash Project/CMake/build_check.sh` | `Total: 140, Failed: 0` |
| C 模块速测 | `bash Project/CMake/cmd_syntax_check.sh` | 单模块 armclang 语法检查，秒级，不写 `obj/` |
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

**不需要硬件的两项**（2026-11-30 实跑）：

```bash
python Project/Simulation/test_felis.py     # 78/78 PASS，Felis 语法/静态检查/错误传播
python Project/Simulation/test_sim.py       # 6/6 PASS，cmd_io stdout/stderr 分流与截断
```

### 11.1 Flash 占用（2026-11-30 Keil 实编）

`Program Size: Code=159828 RO-data=50512 RW-data=136 ZI-data=110896`，
ROM = 210476 B（**205.5 kB，占 384 kB 代码区的 53.5%**），RAM 111032 B（108.4 kB / 192 kB）。

按目标文件归类的 ROM 大头（Code + RO Data）：

| 来源 | 约占 | 说明 |
|---|---|---|
| Felis 引擎 + 生成解析器 | **68 kB** | 其中 `parser_table.c` 的 `s_FelisAction` 单数组 12740 B、`s_FelisExpectedData` 4840 B |
| `cmd_user_string.o` | 29 kB | 业务字符串命令表（31 条） |
| HAL 实际用到的部分 | ~10 kB | 只链接了 UART/TIM/DMA/FLASH/ADC/GPIO/RCC；ADC 走手写寄存器，**没有** `HAL_ADC_*` |
| `bsp_oled_cn.o` | ~10 kB | 283 字 16×16 中文字模 |
| C 库 printf 浮点/整数格式化 | ~6.3 kB | 大量 `%.2f` 命令回显的代价 |
| `bsp_oled.o` / `gui_page.o` | 8.5 kB | 图形绘制 + 业务页面 |

`Libraries/` 体积很大（HAL 源码 90 个单元、约 15.1 万行）是 ST 全套，**体积不等于占用**：
只有被引用到的函数才进 ROM。别据此判断"要裁 HAL"。

Keil 工程里 `cmd_io.c` 已在列（2026-11-30 的构建日志包含它，与 CMake 单元数一致）。
`Project/Simulation/sim.exe` 等 PC 产物不受影响。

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