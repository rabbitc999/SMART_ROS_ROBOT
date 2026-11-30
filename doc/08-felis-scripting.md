# 08 Felis 脚本语言参考

> **定位**：串口控制台上的嵌入式 sh 方言的**完整语法与语义参考**。
> **读者**：要在车上下脚本、或修改脚本引擎的人。
> **状态**：本文描述的每一项都已在 `Middleware/Felis/` 里实现并**上机验证**
> （2026-11-30，COM7）。未实现的想法已剥离到 [09-felis-roadmap.md](09-felis-roadmap.md)。
> **关联**：[02 §4](02-bsp-architecture.md) 启动与调度 · [09](09-felis-roadmap.md) 未实现部分

---

## 1 怎么用

Felis 在四个串口上各跑一份独立实例（`FL_COM_COUNT = 4`），**每个口有自己的变量表**。
COM7（代码 COM1）是主控制台。

```
ping                              → pong
$x := 5                           → 赋值，无输出
echo {$x}                         → 5
$d := $sensor["us0"]              → 取超声波距离
$b := $d * 2                      → 乘 2
func f($n){ return $n * 2 }       → 定义函数，无输出
$r := f(5); echo {$r}             → 10
gc                                → 清变量与函数
```

**行首直接写 `$` 即可**，不需要任何前缀（见 §9.1）。

### 1.1 三个最容易踩的坑

| 现象 | 原因 | 正确写法 |
|---|---|---|
| `echo {17 % 5}` 输出字面量 | `{}` **只做变量插值**，不求值 | `$r := 17 % 5; echo {$r}` |
| `echo {255 >> 4}` 报错 | `>>` 被解析成**重定向** | 用 `<<` 或先赋值 |
| `$sensor.us0` 取不到 | **不支持点号**，只支持下标 | `$sensor["us0"]` |

`{}` 在命令行里还会触发**多行收集**（提示符变 `...>`），发完要补 `}` 或发 `abort`。

---

## 2 命令全表

命令分三层：**C 注册命令**（`FL_RegisterCommand`）、**C 函数**（`FL_RegisterCFuncs`，
脚本里当函数调）、**语言关键字**（编译期处理，不占命令表）。

### 2.1 框架内置命令

| 命令 | 参数 | 说明 |
|---|---|---|
| `echo [-n] [--stderr] <arg...>` | 可变 | 展开参数写到 stdout / stderr |
| `timer [list\|del <id>\|clear]` | 可变 | 查看、删除、清空定时任务 |
| `gc [stat\|reset]` | 可选 | 释放变量与函数（见 §7） |

### 2.2 BSP 命令（`cmd_user_string.c`）

车辆的字符串命令，如 `motor`、`arm`、`led`、`bat`、`att`、`param` 等，
完整清单见 [03](03-peripheral-api.md)。这些命令与脚本变量共用同一套展开规则。

### 2.3 硬件绑定函数（`script_bind.c`）

由 `ScriptBind_Init()` 注册，脚本里**当函数调**（带括号），不是命令：

| 类别 | 函数 | 返回 |
|---|---|---|
| 读取 | `us(0\|1)` | 超声波距离 cm |
| | `bat()` | 电池电压 V |
| | `speed()` | 当前线速度 m/s |
| | `odom()` | 里程 m |
| | `att()` | 姿态码 |
| | `safe()` | 安全闸 1/0 |
| | `armpose()` | 机械臂位姿 |
| | `ver()` | 版本号 |
| 动作 | `motor(v, w)` | 设速度 |
| | `stop()` | 停车 |
| | `arm(x, z)` | 机械臂移动 |
| | `armhome()` | 机械臂回零 |
| | `grip(pct)` | 夹爪开合 0~75 |
| | `led(mode)` | 灯光 |
| | `beep(n)` | 蜂鸣 |

`motor()` 走 **LOCAL 控制源**，不触发上位机看门狗；急停只锁底盘，不影响 `arm`/`led`。
详见 [02 §7](02-bsp-architecture.md)。

### 2.4 语言关键字（不占命令表）

`if` / `else` / `while` / `for` / `loop` / `break` / `continue` / `return` /
`func` / `global` / `guard` / `after` / `every` / `module` / `drop`（函数形式）

---

## 3 变量

### 3.1 命名与权限

`$` 前缀，最长 23 字符（`FL_VAR_COUNT × 24` 的槽位限制）。分三类：

| 类别 | 例子 | 读 | 写 | 说明 |
|---|---|---|---|---|
| **RO 只读** | `$sensor["us0"]`、`$chassis["v"]` | ✓ | ✗ | 引擎每拍刷新，写会报错 |
| **WO 只写** | `$stdio`、`$stderr` | ✗ | ✓ | 写入即输出 |
| **RW 读写** | `$x`、`$r` | ✓ | ✓ | 用户变量 |

另外 `$?` 是**上一条命令的状态码**，`$#` 是**参数个数**，两者都是特殊变量。

### 3.2 硬件状态 dict

三个 dict，**脚本用下标读**：

| 变量 | 字段 |
|---|---|
| `$sensor` | `us0` `us1` `bat` `yaw` `roll` `pitch` |
| `$chassis` | `v` `w` `x` `y` `yaw` `dist` `vl` `vr` |
| `$status` | `safe` `estop` `motorok` `armx` `armz` `armr` |

```
echo {$sensor["us0"]}      → 12.3456
echo {$chassis["v"]}       → 0
echo {$status["safe"]}     → 1
```

`ScriptBind_Tick()` 每 10 ms 跑一次，内部按 20 ms / 100 ms 分频原地刷新
（`FLVal_DictSet` 对已存在的键不重新分配，所以刷新本身不耗内存）。

> **点号写法不支持**：`$sensor.us0` 拿不到值。试过三条路都走不通——
> 改 `SYSVAR` 正则加 `\.` 会让方法调用 `$s.upper()` 被整串吞掉（78 个回归挂 16 个）；
> HareParse 的 DFA 不支持 `(?!...)` 前瞻；`VarReader` 在词法层就已经拿不到点号。
> **别再试**，用下标。

### 3.3 容量上限

| 项 | 值 | 宏 |
|---|---|---|
| 用户变量数（每通道） | 16 | `FL_VAR_COUNT` |
| 变量名长度 | 24 | — |
| 语法变量名长度 | 23 | `FL_AST_VARNAME` |

超限时静态检查会报 `variables exceed budget of 16`。

---

## 4 表达式

### 4.1 类型

| 类型 | 字面量 | 说明 |
|---|---|---|
| 整数 | `42`、`-7` | 32 位 |
| 浮点 | `3.14` | 单精度 |
| 字符串 | `"abc"`、`'abc'` | 单双引号等价 |
| nil | `nil` | 空值 |
| 数组 | `[1, 2, 3]` | 可 `push` |
| 元组 | `(1, 2)` | 不可变 |
| 字典 | `dict("k", 1)` | 键值对 |
| 集合 | `set(1, 2)` | 去重 |

**真值规则**：整数/浮点非 0 为真；字符串非空为真；`nil` 为假；空数组/字典为假。

### 4.2 运算符（优先级从高到低）

| 级别 | 运算符 |
|---|---|
| 1 | `()` `[]` `.`（仅方法调用） |
| 2 | `-` `!` `~`（单目） |
| 3 | `*` `/` `%` `//` |
| 4 | `+` `-` |
| 5 | `<<` `>>` |
| 6 | `<` `<=` `>` `>=` |
| 7 | `==` `!=` |
| 8 | `&` |
| 9 | `^` |
| 10 | `\|` |
| 11 | `&&` |
| 12 | `\|\|` |
| 13 | `:=`（赋值，右结合） |

> `>>` 在命令行里会被当成重定向，**移位请用 `<<` 或先赋值**。

### 4.3 内置函数

| 函数 | 说明 |
|---|---|
| `int(x)` | 转整数 |
| `array(...)` | 造数组 |
| `dict(k, v, ...)` | 造字典 |
| `set(...)` | 造集合 |
| `tuple(...)` | 造元组 |
| `err()` | 取上一次错误的描述，无错返回 `nil` |
| `drop("name")` | 释放变量或函数（见 §7） |

数组方法：`push(x)`、`len()`、`pop()` 等，见 §6.2。

---

## 5 语句

### 5.1 赋值

```
$x := 5              # 声明并赋值
$x := $x + 1         # 自增
$a, $b := 1, 2       # 多重赋值
```

### 5.2 条件

```
if ($x > 0) { echo 正数 } else { echo 非正数 }
```

### 5.3 循环

```
for ($i := 0; $i < 10; $i += 1) { echo {$i} }
while ($x > 0) { $x -= 1 }
loop { $x += 1; if ($x > 5) { break } }
```

支持 `break` / `continue`。`loop` 是无限循环，**必须自己 `break`**，
引擎有护栏但别依赖它。

### 5.4 用户函数

```
func f($x) { return $x * 2 }
$r := f(5); echo {$r}         → 10
```

**能力边界**：只支持**一层嵌套**——函数里可以调 C 函数、可以算表达式，
但**不能再调另一个用户函数，也不能递归**。

```
func h($n){ if($n<=1){return 1} else {return $n * h($n-1)} }
$r := h(5); echo {$r}         → 0     ← 不支持，返回 0
```

原因是 `CallHandler` 执行函数体时要再 `Compile` 一次，需要第 3 个编译器槽，
而 192 KB RAM 只放得下 2 个（见 [02 §8](02-bsp-architecture.md)）。
**返回 0 不是逻辑 bug，是槽位不够**，别去调语法。

| 上限 | 值 | 宏 |
|---|---|---|
| 函数个数 | 16 | `FL_FUNC_MAX` |
| 每函数参数 | 8 | `FL_FUNC_PARAMS` |
| 函数名长度 | 24 | `FL_FUNC_NAME` |
| 函数体长度 | 256 | `FL_FUNC_BODY` |
| 调用深度 | 8 | `FL_CALL_MAX` |

### 5.5 变量遮蔽

函数体内的 `$x := ...` **只活到函数返回**，不污染调用者：

```
$tmp := 999
func q($x) { $tmp := 1; return $x }
$v := q(7); echo {$tmp} {$v}      → 999 7
```

### 5.6 `global` 关键字

要穿透遮蔽就显式声明，语义与 Python 一致：

```
$gg := 1
func w() { global $gg; $gg := 99 }
$z := w(); echo {$gg}             → 99
```

`global` 只对**本层**生效，退出时恢复，不会泄漏到兄弟作用域。
上限 `FL_GLOBAL_MAX = 8` 个变量。

### 5.7 关闭用户函数

`felis_config.h` 的 `FL_ALLOW_USER_FUNC`：

| 值 | 行为 |
|---|---|
| `1`（默认） | 正常定义与调用 |
| `0` | `func` 声明被拒，报 `func is disabled in this build (FL_ALLOW_USER_FUNC=0)` |

**只关语言特性、不省 RAM**（函数表和编译器槽照旧分配）。内置 C 函数不受影响。
适合"只允许跑已审核的固定脚本"的场合。

### 5.8 定时

```
after 500 { echo 半秒后 }         # 一次性
every 1000 { echo 每秒 }          # 周期
timer list                        # 查看
timer del <id>
timer clear
```

定时任务在 `Timer_Task` 里按 tick 调度，**不要在定时体里做阻塞操作**
（硬实时任务不能等，见 [02 §5](02-bsp-architecture.md)）。

### 5.9 模块

```
module foo { func bar() { return 1 } }
foo.bar()
```

`module` 在编译期展开，不是运行期对象。

---

## 6 高级

### 6.1 错误处理

```
$r := f(5)
$e := err()
if ($e == nil) { echo OK } else { echo 失败: {$e} }
```

`guard <cond>` 断言，失败即中止当前帧。`?` 后缀做错误传播。

### 6.2 索引与方法

```
$a := array(1, 2, 3)
$a.push(4)
echo {$a[0]} {$a.len()}       → 1 4

$d := dict("k", 1)
echo {$d["k"]}                → 1
```

点号后面跟 `(` 是方法调用（`$a.push(4)`），**跟标识符则不做解析**（见 §3.2）。

### 6.3 命令替换

`{命令}` 把命令输出当字符串用，但**只对变量插值**，不做算术：

```
echo {1+2}                    → 1+2      字面量
$r := 1+2; echo {$r}          → 3        正确写法
```

### 6.4 重定向

```
echo hi > null                # 丢弃
echo hi 2> stderr             # 写 stderr
```

### 6.5 静态检查

`FL_Check()` 在每条命令执行前跑一遍，检查：

- 变量是否超预算（16 个）
- 表达式能否编译成字节码
- 调用的函数是否存在

检查失败报 `check: ...`，命令不执行。可用 `strict off` 关闭。

---

## 7 内存管理

### 7.1 自动与手动

变量的内存是**引用计数**自动回收的：重新赋值、`gc`、或作用域退出都会释放。
但脚本如果想**立刻**归还，用下面三条：

| 命令 | 作用 | 返回 |
|---|---|---|
| `drop("x")` | 释放变量 `$x` | 1（存在）/ 0 |
| `drop("f")` | 删除用户函数 `f` | 1 / 0 |
| `drop("funcs")` | 清空所有用户函数 | 删除数 |
| `gc` | 清本通道所有变量 + 所有函数 | — |
| `gc stat` | 只读池统计，**不清** | — |
| `gc reset` | **整个内存池重置到开机状态** | — |

```
gc stat       → pool live=2976 B in 27 blocks, peak=10688 B, cap=16384 B
gc            → gc: 5 var(s), 0 func(s) released, pool live=2976 B
gc reset      → gc reset: 10 var(s), 5 func(s) dropped, pool fully reset (16384 B)
```

### 7.2 三条规则

1. **`drop()` 收的是名字字符串**，不是值。`drop($x)` 会把 `$x` 求值后传进去，报错。
2. **只清当前通道**——每个 COM 口有独立变量表。
3. **`$?` `$#` `$stdio` `$stderr` 和 C 函数永远不清**——它们是语言面，不是数据。

### 7.3 `gc reset` 的副作用

它会**作废池里所有对象**，包括 `script_bind.c` 长期持有的 `$sensor`/`$chassis`/`$status`。
引擎通过 `FL_SetResetCallback()` 通知绑定层重建，`ScriptBind_Init()` 里已注册
`Bind_CreateVars`。**新增任何长期持有池内指针的模块都要照做**，否则下一拍写入就是野指针，
症状是后续命令报 `unknown function:`（函数名读成空串）。

`gc reset` 在函数运行中（`s_CallDepth != 0`）会**拒绝执行**。

### 7.4 实测基线

真机 COM7，纯 `echo` / `$r := f(5)` / 混合各 1000 次，各约 13 秒：

| 指标 | 结果 |
|---|---|
| 设备存活 | **3000/3000** |
| 池 live | 2976 B → **2976 B**（零增长） |
| 累计分配 | 2821 次，peak 10688 B 不变 |

**出现偏移就是新增了泄漏。**

---

## 8 常量速查

| 宏 | 值 | 含义 |
|---|---|---|
| `FL_VAR_COUNT` | 16 | 每通道用户变量数 |
| `FL_CALL_MAX` | 8 | 调用深度 |
| `FL_FUNC_MAX` | 16 | 用户函数个数 |
| `FL_FUNC_PARAMS` | 8 | 每函数参数数 |
| `FL_FUNC_NAME` | 24 | 函数名长度 |
| `FL_FUNC_BODY` | 256 | 函数体长度 |
| `FL_GLOBAL_MAX` | 8 | `global` 声明数 |
| `FL_PROG_MAX` | 96 | 指令数上限 |
| `FL_I_TEXT` | 112 | 单条语句文本长度 |
| `FL_I_LHS` | 28 | 赋值左值长度 |
| `FL_EXPR_CODE_MAX` | 16 | 表达式字节码槽位 |
| `FL_BLOCK_BUF_SIZE` | 512 | 块收集缓冲 |
| `FL_COM_COUNT` | 4 | 串口实例数 |
| `FL_COMPILER_SLOTS` | 2 | 编译器槽位数 |

---

## 9 排查记录

### 9.1 行首 `$` 失效（已修）

`cmd_runtime.cpp` 的 `textStart()` 原来只接受 `[a-zA-Z_]`，行首 `$` 被当作非文本字节丢弃，
`$x := 5` 到引擎时变成 `x := 5`，报 `unknown command: x`——**看不到任何关于 `$` 消失的线索**。

现在 `textStart()` 接受 `'$'`，直接写即可。曾试过的绕路都失败：反引号前缀（不在白名单）、
在 `FL_Input()` 里剥 `x ` 前缀（能工作但不必要）。**正确位置是协议层，改一行就够。**

### 9.2 硬件 dict 初始化顺序（已修）

三个 dict **必须在 `ScriptBind_Init()` 里创建**，紧跟 `CMD_Init()` → `FL_Init()` 之后。
改成在 Tick 里惰性创建会 BusFault（`BFAR=0x41000000`）——Tick 跑在任务上下文，
取不到与初始化阶段相同的池状态，`FLVal_MakeDict()` 返回坏指针。

`FLVal_MakeDict()` 在池不足时会把 kind 退化成 `FELISV_INT`，所以建完必须校验
`kind == FELISV_DICT` 再用。

### 9.3 含 `func` 的程序段错误（已修）

`ExprCode_T bc[]` 从 `FL_PROG_MAX`(96) 缩到 `FL_BC_MAX`(32) 省内存后，
三处循环仍用 `c->codeCap`(96) 当上界，**越界写 64 × 400 B ≈ 25 KB**，
现象是"含 `func` 加调用就整个程序无输出"（`0xC0000005`）。

已加独立字段 `Compiler_T.bcCap`，三处循环全部改用它。
**凡是有容量上限的数组，容量字段必须独立，不能借用 `codeCap`。**

### 9.4 `expression error` 与槽泄漏（已修）

`FL_Check` 编译失败路径直接 `return`，没调 `CompilerFree`，每次失败泄漏一个静态槽。
`FL_Check` 在每次 `FL_Execute` 之前都跑，两次失败就把槽耗光。

现在成功和失败两条路径都调 `CompilerFree`，且 `funcSnap`（7.7 KB）放在堆上
——它曾经是栈数组，占了 12 KB 栈的一大半。

### 9.5 池碎片化（已修）

`Inst_T[96]` 那种 13.8 KB 的大块反复申请释放，和 dict/字符串小块交错后
`CompilerInit()` 会返回 NULL。现在编译器存储**全部静态化**在 `CompilerStore_T` 里，
顶层命令不再碰池。槽用尽时打印 `no compiler slot free`，不再静默失败。