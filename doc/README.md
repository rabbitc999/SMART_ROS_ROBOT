# 文档索引

> 本目录的入口。按「你想知道什么」找对应的文档。

## 按问题索引

| 我想知道 | 读这份 |
|---|---|
| 引脚怎么接、电平极性、电气特性 | [01-stm32-hardware.md](01-stm32-hardware.md) |
| 工程怎么分层、外设与定时器怎么分配、怎么编译烧录、任务怎么调度 | [02-bsp-architecture.md](02-bsp-architecture.md) |
| 某个 `bsp_xxx` 模块对外提供什么接口 | [03-peripheral-api.md](03-peripheral-api.md) |
| 出问题了怎么排查、回归测试怎么跑 | [04-debug-and-regression.md](04-debug-and-regression.md) |
| 机械臂逆解公式、可达域数值 | [05-arm-kinematics.md](05-arm-kinematics.md) |
| OLED 界面栅格、字号、反白规则、各页布局 | [06-oled-ui.md](06-oled-ui.md) |
| 手柄怎么开车、按键总表、解锁流程 | [07-gamepad-control.md](07-gamepad-control.md) |
| Felis 脚本怎么写：语法、变量、函数、`drop`/`gc` | [08-felis-scripting.md](08-felis-scripting.md) |
| 脚本语言还缺什么、怎么扩展 | [09-felis-roadmap.md](09-felis-roadmap.md) |
| 交接结论、不可回退的约束、完成度 | [../AGENTS.md](../AGENTS.md) |
| 上位机 ROS2 工作空间怎么编译、怎么跑、有哪些话题 | [../ROS2/README.md](../ROS2/README.md) |

## 文档清单

| 编号 | 文件 | 定位 | 状态 |
|---|---|---|---|
| 01 | [01-stm32-hardware.md](01-stm32-hardware.md) | 硬件连接：引脚、极性、电气特性、核对要点 | 已实机验证 |
| 02 | [02-bsp-architecture.md](02-bsp-architecture.md) | 工程结构、外设分配、构建烧录、任务调度、串口、命令中间件 | 主体已实现 |
| 03 | [03-peripheral-api.md](03-peripheral-api.md) | 15 个 `bsp_xxx` 硬件模块接口 | 逐个模块状态见对应小节 |
| 04 | [04-debug-and-regression.md](04-debug-and-regression.md) | 调试排错、回归测试、扩展接口 | — |
| 05 | [05-arm-kinematics.md](05-arm-kinematics.md) | 机械臂 2D 矢状面运动学（平台无关） | IK 数值已验证 |
| 06 | [06-oled-ui.md](06-oled-ui.md) | OLED 样式规范 | 已实现，UI 未实机确认 |
| 07 | [07-gamepad-control.md](07-gamepad-control.md) | 手柄遥控操作手册 | 手柄已实机验证 |
| 08 | [08-felis-scripting.md](08-felis-scripting.md) | Felis 脚本语言完整参考 | **已实现，已上机验证** |
| 09 | [09-felis-roadmap.md](09-felis-roadmap.md) | 未实现部分与扩展设想 | 设计稿 |
| — | [../ROS2/README.md](../ROS2/README.md) | 上位机 ROS2：Rust 核心、桥接节点、URDF、导航 | 代码已落地，未上机 |

## 阅读路线

| 场景 | 顺序 |
|---|---|
| 新接手 | 01 → 02 §1~§4 → [../AGENTS.md](../AGENTS.md) 约束 → 按需查 03 |
| 改某个外设 | 03 对应小节 → 02 §2 查资源冲突 → 04 跑回归 |
| 现场排障 | 04 §10 → [../AGENTS.md](../AGENTS.md) 的约束（很多"故障"是踩了某条） |
| 写脚本 | 08（已实现语法）→ 09（能力边界） |

## 状态标记的含义

文档里出现的状态词按这个口径理解：

| 标记 | 含义 |
|---|---|
| **已实现 / 已上机验证** | 代码里有，且在实物上跑通过 |
| **已实现，未上机** | 代码里有，只做过宿主机测试或编译验证 |
| **设计稿** | 代码里**没有**，只是想法 |

[09-felis-roadmap.md](09-felis-roadmap.md) 里描述的全部是设计稿；
[08-felis-scripting.md](08-felis-scripting.md) 里描述的全部已实现。
两者的分界线是「`FL_RegisterCommand()` / 语法关键字里有没有」。

## 维护约定

1. **事实以代码为准**。文档里写常量、函数名、能力边界时，去 `Middleware/` 和 `Board/` 里核对，
   不要凭印象。已有教训：旧 06 文档把 `echo` 写成「规划新增第 32 条」，而它早在
   `FL_RegisterCommand()` 里注册了。
2. **新增/删除能力后同步改三处**：对应 doc 文档、[../AGENTS.md](../AGENTS.md) 的约束条目、
   本索引的状态列。
3. **编号连续**：01~09，不用 `02a` 这类后缀。新增文档时接在末尾并更新本表。
4. **文档编码是 UTF-8**（源码是 GBK，别混）。
