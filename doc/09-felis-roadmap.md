# 09 Felis 未实现部分与扩展设想

> **定位**：Felis 脚本语言中**尚未实现**的命令与特性，以及实现时需要留意的前提。
> **读者**：想扩展脚本引擎的人。
> **状态**：本文描述的内容**代码里没有**，除非另注。已实现的完整参考见
> [08-felis-scripting.md](08-felis-scripting.md)。
> **关联**：[08](08-felis-scripting.md) 已实现参考 · [02 §8](02-bsp-architecture.md) 内存预算

---

## 1 未注册的命令

以下命令在早期设计稿里出现过，**`FL_RegisterCommand()` 从未注册过它们**，
现在调用会报 `unknown command`：

| 命令 | 原始设想 | 为什么没做 |
|---|---|---|
| `var <name> <type>` | 显式声明变量类型 | `$x := ...` 已自动推断，多余 |
| `source <file>` | 执行脚本文件 | 板上无文件系统，只能从串口灌 |
| `eval <str>` | 执行字符串 | 有注入风险，且 `{cmd}` 命令替换已覆盖多数场景 |
| `alias <name>=<cmd>` | 命令别名 | 内存紧张，收益低 |
| `strict off` | 关闭静态检查 | 检查成本低，关掉得不偿失 |
| `tee <file>` | 双目标输出 | 无文件系统 |

**要做 `source` 的话**：得先有存储（Flash 参数区还剩的扇区），
且要考虑灌入过程中的掉电一致性——不是加个命令就完事。

## 2 递归与多层嵌套函数

见 [08 §5.4](08-felis-scripting.md)。当前**只支持一层函数嵌套**，递归返回 0。

### 2.1 为什么卡住

`CallHandler` 执行函数体要把体再 `Compile` 一次，需要**第 3 个编译器槽**。
每槽约 30 KB：

```
Inst_T[96]         3.3 KB   (34 B × 96)
CFrame_T[6]        5.4 KB   (900 B × 6)
文本池             4.0 KB
ExprCode_T[32]    12.8 KB   (400 B × 32)
Compiler_T 本体    少量
```

三个槽 90 KB，而数据区总共 116 KB，还要留给 16 KB 池和其他所有模块。

### 2.2 可能的解法（按性价比排序）

| 方案 | 省下 | 代价 |
|---|---|---|
| `ExprCode_T` 按实际指令数分配 | 每槽省 8~10 KB | 回到动态分配，有碎片风险 |
| 递归时复用第 1 个槽 | 省整整一槽 | 要保证第 1 层不再被访问，逻辑复杂 |
| 把 `CFrame_T.src` 改成共享指针 | 每槽省 3 KB | 嵌套块时生命周期难管 |
| 换更大的 MCU | — | 不现实 |

**方案 1 最现实**：`bc` 只在含循环的程序里分配，且大小 = 实际指令数，
含循环的函数体通常只有十几条指令。但要注意这曾经是碎片化的来源
（见 [08 §9.5](08-felis-scripting.md)），必须配一个够大的池。

## 3 表达式与类型的扩展

早期设计稿里有、代码里没有的：

| 特性 | 说明 |
|---|---|
| `float()` / `str()` | 只实现了 `int()` |
| 字符串方法 `upper()` / `lower()` / `find()` | 未实现 |
| 字典遍历 `for ($k in $d)` | 无 `in` 语法 |
| 切片 `$a[1:3]` | 索引只支持单下标 |
| 复合赋值 `+=` 以外的 `*=` `/=` | 只支持 `+=` `-=` |

## 4 命令行输出

| 特性 | 状态 |
|---|---|
| 管道 `cmd1 \| cmd2` | 代码里有 `pipeIn`（`ExecCommandLine` 内静态缓冲），但**未在文档承诺的范围内验证** |
| 多级管道 | 同上 |
| `2>` 重定向到文件 | 无文件系统，只支持 `> null` 和 `2> stderr` |

## 5 如果要加新命令

### 5.1 C 注册命令

```c
static int CmdXxx(uint16_t comX, int argc, char **argv)
{
    /* argc 含命令名本身，argv[0] 是命令名 */
    CMD_Printf(comX, "...");
    return 0;
}

void FL_Init(void)
{
    ...
    FL_RegisterCommand("xxx", CmdXxx);
}
```

**输出必须走 `CMD_Printf()` / `CMD_PrintErr()`**，不要直接调 `UART_VaListPrintf()`——
那样 PC 模拟看不见，还会把 stdout/stderr 两条流重新混在一起。

### 5.2 硬件绑定函数

走 `script_bind.c` 五步：写 `Script_Xxx` → 加进 `s_ScriptFuncs[]` →
补 `bindstub` 桩头 → 补 `test_bind.c` 断言 → `bash Project/Simulation/build_bind.sh`。

### 5.3 加完必须做的检查

1. 宿主机回归：`python Project/Simulation/test_felis.py`（78 例）
2. 真机压力测试：`echo` / 函数调用 / 混合各 1000 次，**池 live 必须不变**
3. 更新 [08 §2](08-felis-scripting.md) 的命令表

## 6 语法层未落地的想法

| 想法 | 障碍 |
|---|---|
| `$ns.field` 点号访问 | HareParse 的 DFA 不支持 `(?!...)` 前瞻；改正则会让方法调用被吞。**已放弃，见 [08 §3.2](08-felis-scripting.md)** |
| `{}` 里做算术求值 | 与"命令替换"语义冲突，现在只做变量插值 |
| 多行字符串字面量 | 词法层按行切分，块收集只认 `{}` |
| 用户自定义运算符 | 语法分析器是生成的，改动成本高 |