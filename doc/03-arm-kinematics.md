# 03 机械臂 2D 矢状面运动学模型

| 项 | 内容 |
|---|---|
| 适用硬件 | Jibot1 机械臂，5 个总线舵机（底座 / 肩 / 肘 / 腕 / 爪） |
| 模型参数 | $L_0=220$、$L_1=105$、$L_2=75$、$L_3=180$（mm） |
| 对应固件 | `Board/Hardware/bsp_arm.c`（`Arm_SolveIK()`）、`bsp_arm.h`（限位常数） |
| 离线验算 | `Project/CMake/arm_kinematics.py`，改硬件常数必须与本文同步 |
| 相关文档 | 舵机接线与行程标定见 `01-stm32-hardware.md` §5，命令接口见 `02-stm32-board-system.md` §9.4 |

本文推导机械臂的二维运动学：正解、逆解、可达性判据与工作空间数值。
底座没有偏航自由度，模型退化到 $x$–$z$ 矢状面，因此全部是闭式解，不需要迭代。

文中三张几何图（连杆结构、腕点可达域、工作空间）由 TikZ 绘制并渲染为 PNG，
放在同目录的 `Image/` 下（矢量原图 `Image/arm-figures.pdf`）。图与正文的数值、判据一一对应，
不看图也能据此实现和排查。

---

## 1 一句话结论

**三个自由度对应三个任务，逆解唯一。真正的瓶颈不是臂长，而是肩关节
$\theta_5 \ge 0$ 这条限位** —— 它把腕点（3 号舵机）的最低高度锁死在离地
$L_0-L_2 = 145$ mm，从而逼得抓地时爪必须向下 $\ge 54^\circ$。

实践含义：**位置在可达域内，不代表姿态可达。** 目标点 $(x,z)$ 落在工作空间里，
若要求的 $\alpha$ 太「平」，$\theta_5$ 会解出负值而被拒。判据见 §5.3。

---

## 2 坐标与符号

原点取 1 号舵机（肩关节）轴线。$x$ 为前向水平距离，$z$ 为相对肩关节轴的高度、
**向上为正**；地面在 $z=-L_0=-220$ mm。$\alpha$ 为爪（$L_3$ 连杆）与水平面夹角，向下为负。

> **坐标约定改过一次，别用旧值**：早期版本以**地面**为 $z=0$（范围 0\~580），
> 现行固件与本文一律以**肩关节轴**为 $z=0$，换算 $z_{\text{新}}=z_{\text{旧}}-220$。
> 若把 $L_0$ 加回 FK/IK 的 $z$ 平移里，就等于退回旧约定，所有位置整体差 220 mm。
> 相关命令示例：`arm 200 0` 是与肩同高，`arm 200 -220` 才是爪尖贴地。

| 符号 | 含义 | 数值 / 范围 |
|---|---|---|
| $L_0$ | 地面 → 肩关节轴（**只用于定位地面**，不参与坐标平移） | 220 mm |
| $L_1$ | 1 号 → 2 号舵机（大臂） | 105 mm |
| $L_2$ | 2 号 → 3 号舵机（小臂） | 75 mm |
| $L_3$ | 3 号舵机 → 爪末端（闭合后） | 180 mm |
| $\theta_5$ | 大臂与 $+x$ 轴夹角，$0^\circ$ = 水平前指 | $[0^\circ,\,180^\circ]$ |
| $\theta_4$ | 肘弯曲量，$0$ = 伸直 | $[0^\circ,\,135^\circ]$ |
| $\theta_3$ | 腕补偿角 | $[-90^\circ,\,90^\circ]$ |
| $s_2,s_3,s_4$ | 肩 / 肘 / 腕三个舵机指令角 | — |
| $\alpha$ | 爪俯仰，向下为负 | 目标量 |

舵机指令角与几何关节角的映射：

$$
s_2 = \theta_5 - 90^\circ, \qquad s_3 = \theta_4, \qquad s_4 = \theta_3
$$

底座舵机（1 号）只绕 $z$ 轴转，不参与 $x$–$z$ 平面求解，故不在上式中。

---

## 3 正运动学（FK）

![连杆结构与角度定义](Image/arm-fig1-linkage.png)

先求腕点（3 号舵机轴心）$W=(x_w,z_w)$，再沿 $L_3$ 推到末端：

$$
\begin{aligned}
x_w &= L_1\cos\theta_5 + L_2\cos(\theta_5-\theta_4) \\
z_w &= L_1\sin\theta_5 + L_2\sin(\theta_5-\theta_4) \\
x   &= x_w + L_3\cos\alpha \\
z   &= z_w + L_3\sin\alpha
\end{aligned}
$$

姿态闭合条件 —— 末端杆的绝对角由腕舵机补上肘与肩的累计转角：

$$
\alpha = \theta_3 + \theta_5 - \theta_4
$$

**参考姿态**（文中反复用到）：$(x,z,\alpha) = (150,\,-220,\,-80^\circ)$，即爪垂直向下抓地面
（地面就是 $z=-220$），对应 $s_2=-73.4^\circ$、$s_3=92.6^\circ$、$s_4=-4.0^\circ$。

---

## 4 逆运动学（IK）

给定 $(x,z,\alpha)$，求 $(\theta_5,\theta_4,\theta_3)$。分三步，全部闭式解。

### 4.1 第一步：剥掉末端杆，落到腕点

把正解的末端两式反解：

$$
x_w = x - L_3\cos\alpha, \qquad z_w = z - L_3\sin\alpha
$$

### 4.2 第二步：肩与肘（两连杆逆解）

换到极坐标：

$$
d = \sqrt{x_w^2+z_w^2}, \qquad \varphi = \operatorname{atan2}(z_w,\,x_w)
$$

由余弦定理，得大臂与「肩 → 腕点」连线的夹角：

$$
\gamma(d) = \arccos\frac{d^2+L_1^2-L_2^2}{2L_1d}
$$

故肩角为

$$
\theta_5 = \varphi + \gamma(d)
$$

取 $+\gamma$ 即 elbow-down 分支，与官方 `z_kinematics.c` 一致。

肘的内夹角 $\beta$ 满足 $\cos\beta = \dfrac{L_1^2+L_2^2-d^2}{2L_1L_2}$，
官方的 $\theta_4$ 定义为弯曲量：

$$
\theta_4 = 180^\circ - \arccos\frac{L_1^2+L_2^2-d^2}{2L_1L_2}
$$

### 4.3 第三步：腕补偿

由姿态闭合条件直接反解：

$$
\theta_3 = \alpha - \theta_5 + \theta_4
$$

### 4.4 为什么解唯一

三个自由度对应三个任务 $(x,z,\alpha)$，恰好定解。
$\theta_5 = \varphi \pm \gamma$ 的两个分支中，$-\gamma$ 对应 elbow-up，
在 $\theta_5\ge 0$ 与 $\theta_4\ge 0$ 的限位下不可行，故只剩一支。

---

## 5 可达性判据

四条必须同时满足。**§5.3 是实际最常触发的一条**，排查「明明在范围内却被拒」时先看它。

### 5.1 末端避让

$$
x \ge 65 \text{ mm}
$$

低于此值时爪会撞车体 / 底座。

### 5.2 距离环

肘弯不到 $135^\circ$ 以上，故 $d$ 不能太小。由 $\theta_4\le 135^\circ$ 得
$\cos\beta \ge \cos 45^\circ$，即

$$
d \ge d_{\min} = \sqrt{L_1^2+L_2^2-\sqrt{2}\,L_1L_2} = 74.25 \text{ mm}
$$

同时不能超过大臂小臂拉直的长度：

$$
d \le L_1+L_2 = 180 \text{ mm}
$$

### 5.3 肩限位（真正的瓶颈）

$\theta_5 \ge 0$ 等价于 $\varphi + \gamma \ge 0$，即

$$
\varphi \ge -\,\gamma(d)
$$

$\gamma(d)$ 在 $[d_{\min},\,L_1+L_2]$ 上单调递减（其无约束极大点在
$d=\sqrt{L_1^2-L_2^2}=73.5$，已落在 $d_{\min}$ 之下），故

$$
\gamma_{\max} = \gamma(d_{\min})
= \arccos\frac{d_{\min}^2+L_1^2-L_2^2}{2L_1d_{\min}}
= \arccos(0.6998) = 45.6^\circ
$$

![腕点可达域](Image/arm-fig2-wrist-reach.png)

**腕点相对肩关节最多只能低 $45.6^\circ$。** 大臂不允许垂到水平面以下，
所以想让手够低，只能靠小臂那 75 mm 往下折去补；小臂最多补 $45.6^\circ$，
再多就得让肩膀俯下去，于是超限。

这就是「标称范围 ≠ 可达域」的根源：`ARM_Z_MAX_MM = 360` 这类常数只在
$\theta_5 = 90^\circ$（竖直）时成立，实际能到多高取决于允许的 $\alpha$。

### 5.4 腕限位

腕补偿角本身也有行程限制，超了爪会自己转过头去：

$$
-90^\circ \le \theta_3 \le 90^\circ
$$

### 5.5 腕点高度下限（最实用的推论）

由正解的 $z_w$ 式，$z_w$ 的最小值出现在 $\theta_5=0$、$\theta_4=90^\circ$：

$$
\min z_w = -L_2 = -75 \text{ mm}
$$

（相对肩关节，即离地 $L_0-L_2=145$ mm。）于是任何目标点要可达，必须

$$
z - L_3\sin\alpha \ge -75
\quad\Longleftrightarrow\quad
\alpha \le \arcsin\frac{z+75}{L_3}
$$

**地面 $z=-220$ 时 $\alpha \le \arcsin(-145/180) = \arcsin(-0.8056) = -53.7^\circ$** ——
爪子要碰到地面，至少要向下 $54^\circ$。想「爪平贴地面」在地面高度上做不到。

---

## 6 工作空间（数值）

![x-z 平面工作空间](Image/arm-fig3-workspace.png)

$x$–$z$ 平面工作空间，已含 $x\ge 65$ 避让约束：

| 指标 | 几何极限（$\alpha$ 任意） | 含 $x\ge 65$ 避让 | 固件实际 |
|---|---|---|---|
| 最高 $z$ | 360 mm | 354 mm（$x=65$ 处） | 360 mm（`ARM_Z_MAX_MM`） |
| 最远 $x$ | 360 mm（$z=0$） | 360 mm | 350 mm（`ARM_X_MAX_MM`） |
| 最低 $z$ | $-255$ mm（地面下 35） | $-255$ mm | $-220$ mm（爪尖落地） |
| 地面 $z=-220$ 可行段 | $x\in[63,\,234]$ | $x\in[65,\,233]$ | $x\in[65,\,233]$ |

地面抓取时 $\alpha$ 的可用区间：

| $x$ (mm) | 80 | 120 | 160 | 200 | 230 |
|---|---|---|---|---|---|
| $\alpha$ 可用 | $-90^\circ\sim-85^\circ$ | $-90^\circ\sim-70^\circ$ | $-90^\circ\sim-60^\circ$ | $-75^\circ\sim-55^\circ$ | 仅 $\approx-56^\circ$ |

规律：**越往前伸，爪越必须竖直朝下。**

> **固件实现差异（重要）**：表格前两列是几何允许值，实际固件另有两道闸。
> ① 软限位 `ARM_X_MAX_MM=350`、`ARM_Z_MIN/MAX_MM=-220/360`；
> ② $\alpha$ **不开放给调用者** —— `Arm_Plan()` 只按 9 档候选
> $\{-45,-60,-30,-75,-15,-90,0,15,30\}^\circ$ 依次试，第一个解得出来的就用。
>
> 因此**实测可达域只有 $x\in[65,\,350]$、$z\in[-200,\,240]$**，比几何域小得多，
> 四个角都是空的。按本文规划轨迹后被 `0x13`(TOO_FAR) 拒，先查 $\alpha$ 是否
> 超出候选表，而不是怀疑坐标算错。同一 $(x,z)$ 两次调用返回不同的「夹爪 N 度」
> 是候选表择优的正常现象，不是抖动。

---

## 7 四个目标点的诊断

四个原始目标的位置全部落在可达域内，失败原因一致 —— $\alpha$ 太「平」，
导致 $\theta_5$ 要求为负。判据用 §5.3 的 $\varphi \ge -\gamma(d)$。

| 目标 $(x,z,\alpha)$ | 腕点 $(x_w,z_w)$ | $d$ | $\gamma$ | $\varphi$ | $\varphi+\gamma$ | 结论 |
|---|---|---|---|---|---|---|
| $(200,\,-220,-45^\circ)$ | $(72.7,\,-92.7)$ | 117.8 | $38.8^\circ$ | $-51.9^\circ$ | $-13.1^\circ$ | 差 $13.1^\circ$ |
| $(230,\,-220,-30^\circ)$ | $(74.1,\,-130.0)$ | 149.6 | $27.8^\circ$ | $-60.3^\circ$ | $-32.5^\circ$ | 差 $32.5^\circ$ |
| $(120,\,-100,-20^\circ)$ | $(-49.1,\,-38.4)$ | 62.4 | — | $-142^\circ$ | — | $d<d_{\min}$，且腕点在身后 |
| $(180,\,-240,-80^\circ)$ | $(148.7,\,-62.7)$ | 161.4 | $21.9^\circ$ | $-22.9^\circ$ | $-1.0^\circ$ | 只差 $1.0^\circ$ |

最近的可行替代：

- $(200,\,-220) \to \alpha = -54.1^\circ$
- $(230,\,-220) \to \alpha = -55.9^\circ$
- $(120,\,-100) \to \alpha = -64.1^\circ$
- $(180,\,-240) \to$ 仅需把 $\alpha$ 改到 $-78.7^\circ$，或把 $z$ 抬高 2 mm

---

## 8 移植到 STM32 的伪码

```c
#define ARM_L0   220.0f
#define ARM_L1   105.0f
#define ARM_L2    75.0f
#define ARM_L3   180.0f

#define ARM_X_MIN        65.0f
#define ARM_D_MIN        74.25f
#define ARM_TH5_MIN       0.0f
#define ARM_TH5_MAX     180.0f
#define ARM_TH4_MAX     135.0f
#define ARM_TH3_LIM      90.0f

/* return 0 on success, negative error code otherwise */
int Arm_SolveIK(float x, float z, float alpha,
                float *s2, float *s3, float *s4)
{
    float xw, zw, d, phi, gam, th5, th4, th3;

    if (x < ARM_X_MIN) return -1;                 /* avoid chassis */

    xw = x - ARM_L3 * cosf(alpha * DEG2RAD);
    zw = z - ARM_L3 * sinf(alpha * DEG2RAD);      /* z 已相对肩关节，不再减 L0 */

    d   = sqrtf(xw*xw + zw*zw);
    if (d > (ARM_L1 + ARM_L2)) return -2;         /* too far */
    if (d < ARM_D_MIN)         return -3;         /* folded too tight */

    phi = atan2f(zw, xw) * RAD2DEG;
    gam = acosf((d*d + ARM_L1*ARM_L1 - ARM_L2*ARM_L2)
                / (2.0f * ARM_L1 * d)) * RAD2DEG;

    th5 = phi + gam;
    if (th5 < ARM_TH5_MIN || th5 > ARM_TH5_MAX) return -4;  /* shoulder */

    th4 = 180.0f - acosf((ARM_L1*ARM_L1 + ARM_L2*ARM_L2 - d*d)
                         / (2.0f * ARM_L1 * ARM_L2)) * RAD2DEG;
    if (th4 > ARM_TH4_MAX) return -5;             /* elbow */

    th3 = alpha - th5 + th4;
    if (fabsf(th3) > ARM_TH3_LIM) return -6;      /* wrist */

    *s2 = th5 - 90.0f;
    *s3 = th4;
    *s4 = th3;
    return 0;
}
```

注意三点：

1. 单位统一用 `float` 的 mm 与度，不要混用 cm。官方示例内部乘了 10 做定点放大，
   STM32 上 `float` 精度足够，不需要。
2. 错误码顺序与官方 STM32 版保持一致（肩 = 5、肘 = 3，与 Arduino 版对调过，别抄错）。
3. 参数区若存角度限位，改 `Param_ResetDefaults()` 不等于改生效值，
   必须再执行 `param default` + `param save`。

---

## 9 待确认

`theta5` 下限目前沿用官方的 $0^\circ$。若机械结构允许大臂俯到水平以下，
把它放宽到 $-45^\circ$（270° 舵机 $s_2=-135$ 正好是行程极限），则：

- 地面可达区间扩至 $x\in[65,\,240]$
- $\alpha$ 可选段从 $-55^\circ\sim-90^\circ$ 拓宽到 $-25^\circ\sim-90^\circ$
- §7 里 A、B 两个目标直接就有解

这一条需要实测有无结构干涉后才能定，改动会波及 §5 与 §6 的全部数值。

---

## 10 与固件实现的一致性检查

改 `bsp_arm.h` 的限位常数时，以下四处必须同步，否则离线结论与实机行为会分叉：

| 位置 | 内容 |
|---|---|
| `bsp_arm.h` | `ARM_L0_MM` / `L1` / `L2` / `L3`、`ARM_X_MIN_MM`、`ARM_X_MAX_MM`、`ARM_Z_MIN_MM`、`ARM_Z_MAX_MM`、`ARM_TH5_MIN/MAX`、`ARM_TH4_MAX`、`ARM_TH3_MIN/MAX` |
| `bsp_arm.c` | `Arm_Plan()` 的 9 档 $\alpha$ 候选表（决定实际可达域比几何域小多少） |
| `arm_kinematics.py` | 离线验算脚本里的同名常数 |
| 本文 §2 与 §6 | 坐标基准、参数表与工作空间数值 |
| **坐标基准** | $z$ 以**肩关节轴**为 0、地面为 $-220$。改这一条会同时波及固件、脚本、本文全部数值 |

历史教训：`ARM_Z_MAX_MM = 360` 曾按「竖直姿态」写进软限位判断，
导致 `(100, 300)` 这种在标称范围内、但按候选姿态不可达的点被静默拒绝，
现场表现为「坐标明明算对了却回 TOO_FAR」。
