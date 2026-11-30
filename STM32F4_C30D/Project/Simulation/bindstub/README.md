# 脚本-硬件绑定层用法

`User/script_bind.c` 把 BSP 的能力注册成 Felis 脚本函数，脚本可以直接读写硬件。

## 函数表

| 类别 | 脚本写法 | 返回 | 说明 |
|---|---|---|---|
| 读取 | `us(0)` / `us(1)` | cm | 前 / 后超声波 |
| 读取 | `bat()` | V | 电池电压 |
| 读取 | `speed(0..3)` | m/s 或 rad/s | 0=线速度 1=角速度 2=左轮 3=右轮 |
| 读取 | `odom(0..3)` | m 或 rad | 0=X 1=Y 2=航向 3=累计路程 |
| 读取 | `att(0..2)` | 度 | 0=yaw 1=roll 2=pitch |
| 读取 | `safe(0|1)` | 0/1 | 0=电机可动 1=急停锁存 |
| 读取 | `armpose(0..2)` | mm 或 度 | 末端 X / Z / 夹爪角度 |
| 读取 | `ver()` | 字符串 | 固件版本 |
| 动作 | `motor(v, w)` | 0 成功 / 4 安全闸关闭 | 底盘速度 |
| 动作 | `stop()` | 0 | 立即停车 |
| 动作 | `arm(x, z)` | 0 成功 / 其它=ArmStatus_T | 机械臂到末端坐标 |
| 动作 | `armhome()` | 0 | 机械臂回中 |
| 动作 | `grip(0~75)` | 0 | 夹爪开合，超限自动钳制 |
| 动作 | `led(0~100)` | 0 | 前照灯亮度，超限自动钳制 |
| 动作 | `beep(n)` | 0 | 蜂鸣 n 声，上限 10 |

## 实机用法示例

单条命令，读取值用 `{ }` 插值：

```
echo {us(0)}          -> 21.5
echo {bat()}          -> 12.22
echo {att(1)}         -> 0.23
```

动作类直接调用即可，返回值读 `$?`：

```
motor(0.1, 0.0)
echo {$?}             -> 0
stop()
```

## 三个注意点

1. **`{ }` 只做变量插值，不做表达式运算。**
   `echo {us(0) + us(1)}` 会原样输出 `{us(0) + us(1)}`。
   需要运算时先用 `$x := ...` 赋值到变量再插值。

2. **单行脚本里的 `$x := ...` 不会通过静态检查**，会报
   `check: undefined variable $x`。这是引擎的主动设计（防拼写错误）。
   多行 `if` 块要逐行发送、等 `...>` 收完再执行。

3. **`motor()` 走 LOCAL 控制源**，与手敲 `motor` 等价、不触发上位机看门狗。
   急停只锁底盘，`arm()` / `led()` 照常可用。

## 新增一个硬件能力

1. 在 `User/script_bind.c` 写一个 `static int Script_Xxx(FLVal_T *args, int argc, FLVal_T *out)`
2. 读取类用 `Bind_RetFloat/Int/Str` 写 `out`，动作类用 `Bind_RetInt` 返回 0 或错误码
3. 在 `s_ScriptFuncs[]` 加一行
4. 在 `Project/Simulation/bindstub/bsp_system.h` 补函数原型桩
5. 在 `Project/Simulation/test_bind.c` 加桩实现与一条断言
6. `bash Project/Simulation/build_bind.sh` 跑宿主机测试，再交叉编译烧录

## 宿主机验证

```bash
bash Project/Simulation/build_bind.sh
```

用 `bindstub/` 里的桩头文件替代真实硬件头，11 条断言覆盖参数解析、返回值类型、
错误码透传与越界钳制，不需要板子。