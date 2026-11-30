#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Jibot1 机械臂 2D 矢状面运动学  (x = 前向水平距离, z = 离地高度, alpha = 爪俯仰)

底座没有偏航自由度 => 模型退化到 x-z 平面，官方公式里的 theta6 / atan(x/y)
/ sqrt(x*x+y*y) 全部去掉，x 直接取代原来的前向分量 y。

坐标与角度约定（全部与官方 z_kinematics.c 对齐）:
    原点     : 底座 1 号舵机轴（不是地面）
    x        : 正前方水平距离 mm
    z        : 相对 1 号舵机轴的高度 mm，向上为正
               地面在 z = -L0 = -220，所以 z=0 与肩同高、z>0 才是抬手
    alpha    : 爪（L3 连杆）与水平面夹角，向下为负，单位 deg

    0 号     底座偏航   —— 本工程无此自由度，恒为 0
    theta5   大臂 L1 与 +x 轴夹角，0=水平前指，90=竖直向上
    theta4   肘弯曲量，0=伸直，越大弯得越狠
    theta3   腕（相对爪的绝对姿态补偿）
    s2 = theta5 - 90   肩舵机
    s3 = theta4        肘舵机
    s4 = theta3        腕舵机

限位（源自官方代码，未放宽）:
    theta5 in [0, 180]   大臂只允许朝上半平面（不能向下俯）
    theta4 in [0, 135]   肘只允许一种弯折方向，且弯不到 180
    theta3 in [-90, 90]

用法:
    python arm_kinematics.py                  默认自检 + 关键点测试
    python arm_kinematics.py 200 0 -45        查单点 (x z alpha)
    python arm_kinematics.py --map            打印 x-z 可达域 ASCII 图
    python arm_kinematics.py --l3 60          换 L3 重新评估
    python arm_kinematics.py --sweep          扫 L3 敏感性
"""

import sys
import math
import argparse

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8")

# ---------------------------------------------------------------- 几何常数
L0 = 220.0   # 1 号舵机轴 -> 地面的竖直距离（用户实测 22cm），只用来定义地面位置
L1 = 105.0   # 1 号 -> 2 号舵机
L2 = 75.0    # 2 号 -> 3 号舵机
L3 = 180.0   # 3 号舵机 -> 爪末端（闭合后）

# ---------------------------------------------------------------- 限位
TH5_MIN, TH5_MAX = 0.0, 180.0
TH4_MIN, TH4_MAX = 0.0, 135.0
TH3_MIN, TH3_MAX = -90.0, 90.0

# 末端避让：爪尖 x 必须大于此值，否则会碰车体/底座
X_MIN = 65.0

ERR_TEXT = {
    "ok": "有解",
    "out_of_reach": "超出 L1+L2 可达半径",
    "too_close": "小于 |L1-L2|，折叠死区",
    "shoulder_limit": "theta5 超限（大臂不能向下俯）",
    "elbow_limit": "theta4 超限（肘弯折量越界）",
    "wrist_limit": "theta3 超限（腕补偿角越界）",
    "z_limit": "腕点钻到地面以下",
    "x_limit": "末端 x 太小，会撞底座",
}

D2R = math.pi / 180.0


def _clamp(v, lo=-1.0, hi=1.0):
    return lo if v < lo else (hi if v > hi else v)


# ---------------------------------------------------------------- 正解
def fk(s2, s3, s4, l0=L0, l1=L1, l2=L2, l3=L3):
    """三个舵机角 -> (x, z, alpha)。单位 deg / mm。"""
    th5 = s2 + 90.0
    th4 = s3
    alpha = s4 + th5 - th4

    xw = l1 * math.cos(th5 * D2R) + l2 * math.cos((th5 - th4) * D2R)
    zw = l1 * math.sin(th5 * D2R) + l2 * math.sin((th5 - th4) * D2R)

    x = xw + l3 * math.cos(alpha * D2R)
    # z 以 1 号舵机轴为原点，所以不加 l0（地面在 -l0）
    z = zw + l3 * math.sin(alpha * D2R)
    return x, z, alpha


# ---------------------------------------------------------------- 逆解
def ik(x, z, alpha, l0=L0, l1=L1, l2=L2, l3=L3):
    """(x, z, alpha) -> (s2, s3, s4) 或 (None, 错误码)。"""
    # 0) 末端避让
    if x < X_MIN:
        return None, "x_limit"

    # 1) 剥掉末端杆 L3，落到腕点
    xw = x - l3 * math.cos(alpha * D2R)
    zw = z - l3 * math.sin(alpha * D2R)   # z 已相对 1 号舵机轴，不减 l0

    if zw < -l0:
        return None, "z_limit"

    # 2) 两连杆可达性
    d = math.hypot(xw, zw)
    if d > (l1 + l2):
        return None, "out_of_reach"
    if d < abs(l1 - l2):
        return None, "too_close"

    # 3) 肩角：目标方向角 + 大臂与连线夹角（elbow-down 分支，与官方一致）
    phi = math.atan2(zw, xw)
    gam = math.acos(_clamp((d * d + l1 * l1 - l2 * l2) / (2.0 * l1 * d)))
    th5 = (phi + gam) / D2R
    if not (TH5_MIN <= th5 <= TH5_MAX):
        return None, "shoulder_limit"

    # 4) 肘弯折量
    beta = math.acos(_clamp((l1 * l1 + l2 * l2 - d * d) / (2.0 * l1 * l2)))
    th4 = 180.0 - beta / D2R
    if not (TH4_MIN <= th4 <= TH4_MAX):
        return None, "elbow_limit"

    # 5) 腕补偿
    th3 = alpha - th5 + th4
    if not (TH3_MIN <= th3 <= TH3_MAX):
        return None, "wrist_limit"

    return (th5 - 90.0, th4, th3), "ok"


# ---------------------------------------------------------------- 自检
def selftest(l0=L0, l1=L1, l2=L2, l3=L3):
    print("== FK / IK 互逆自检 ==")
    worst = 0.0
    n = 0
    s2 = -60.0
    while s2 <= 60.0:
        s3 = 0.0
        while s3 <= 130.0:
            s4 = -80.0
            while s4 <= 80.0:
                x, z, al = fk(s2, s3, s4, l0, l1, l2, l3)
                sol, err = ik(x, z, al, l0, l1, l2, l3)
                if sol is not None:
                    x2, z2, al2 = fk(*sol, l0, l1, l2, l3)
                    e = max(abs(x2 - x), abs(z2 - z), abs(al2 - al))
                    worst = max(worst, e)
                    n += 1
                s4 += 10.0
            s3 += 10.0
        s2 += 10.0
    print(f"   抽样 {n} 组，最大闭环误差 = {worst:.2e} mm/deg  "
          f"{'OK' if worst < 1e-4 else 'FAIL'}")
    return worst


# ---------------------------------------------------------------- 最近可行点
def suggest(x, z, alpha, l0=L0, l1=L1, l2=L2, l3=L3):
    """目标无解时给两个工程可用替代：同位置换 alpha / 同 alpha 换位置。"""
    # (1) 保 x,z 不动，找最接近 alpha 的可行值
    best_a, best_da = None, 1e9
    for a10 in range(-900, 901):
        a = a10 / 10.0
        if ik(x, z, a, l0, l1, l2, l3)[0] is not None:
            if abs(a - alpha) < best_da:
                best_da, best_a = abs(a - alpha), a
    # (2) 保 alpha 不动，从目标点向外螺旋找最近可达
    best_p = None
    for r in range(2, 320, 2):
        for t10 in range(0, 3600, 15):
            t = (t10 / 10.0) * D2R
            xx = x + r * math.cos(t)
            zz = z + r * math.sin(t)
            if ik(xx, zz, alpha, l0, l1, l2, l3)[0] is not None:
                best_p = (xx, zz, r)
                break
        if best_p:
            break
    out = []
    if best_a is not None:
        out.append(f"保位置 x={x:g} z={z:g} -> alpha={best_a:+g} "
                   f"(偏 {best_da:g} deg)")
    if best_p:
        out.append(f"保 alpha={alpha:+g} -> x={best_p[0]:.0f} z={best_p[1]:.0f} "
                   f"(移 {best_p[2]:g} mm)")
    return out


# ---------------------------------------------------------------- 单点
def show(x, z, alpha, l0=L0, l1=L1, l2=L2, l3=L3):
    sol, err = ik(x, z, alpha, l0, l1, l2, l3)
    tag = f"({x:g}, {z:g}, {alpha:g})".ljust(26)
    if sol is None:
        # 诊断为什么失败
        xw = x - l3 * math.cos(alpha * D2R)
        zw = z - l3 * math.sin(alpha * D2R)
        d = math.hypot(xw, zw)
        extra = (f"  腕点=({xw:.1f}, {zw:.1f})  d={d:.1f}  "
                 f"可达半径=[{abs(l1-l2):.0f}, {l1+l2:.0f}]")
        print(f"   {tag} 无解  {ERR_TEXT.get(err, err)}")
        print(f"      {extra}")
        for s in suggest(x, z, alpha, l0, l1, l2, l3):
            print(f"      替代: {s}")
        return None
    print(f"   {tag} s2={sol[0]:7.2f}  s3={sol[1]:7.2f}  s4={sol[2]:7.2f}"
          f"   theta5={sol[0]+90:6.2f}")
    return sol


# ---------------------------------------------------------------- 可达域
def reach_map(l0=L0, l1=L1, l2=L2, l3=L3,
              x0=-250, x1=450, z0=-60, z1=450, step=20, alpha_step=5):
    """在给定 alpha 集合下扫 x-z 平面，返回每个格点可解的 alpha 区间。"""
    alphas = [a / 1.0 for a in range(-90, 91, alpha_step)]
    rows = []
    z = z1
    while z >= z0:
        line = []
        x = x0
        while x <= x1:
            hit = [a for a in alphas if ik(x, z, a, l0, l1, l2, l3)[0] is not None]
            line.append(hit)
            x += step
        rows.append((z, line))
        z -= step
    return rows, x0, step


def print_map(l0=L0, l1=L1, l2=L2, l3=L3):
    rows, x0, step = reach_map(l0, l1, l2, l3)
    print(f"\n== x-z 可达域 (L0={l0:.0f} L1={l1:.0f} L2={l2:.0f} L3={l3:.0f}) ==")
    print("   符号: '.' 无解   '1' 仅窄 alpha   'o' alpha 可用>30deg   "
          "'O' alpha 可用>90deg   '#' 全 alpha 段可用")
    print("   横轴 x(-250..450, 每格20mm)  纵轴 z(上高下低)")
    print("      " + "".join("|" if (i % 5 == 0) else " " for i in range(len(rows[0][1]))))
    for z, line in rows:
        s = ""
        for hit in line:
            if not hit:
                s += "."
            elif len(hit) >= 37:
                s += "#"
            elif len(hit) >= 19:
                s += "O"
            elif len(hit) >= 7:
                s += "o"
            else:
                s += "1"
        mark = f"{z:6.0f} " if int(z) % 100 == 0 else "       "
        print(mark + s)
    print("      " + "".join("^" if (i % 5 == 0) else " " for i in range(len(rows[0][1]))))
    print("      x = " + " ".join(f"{x0 + i*step:.0f}" for i in range(0, len(rows[0][1]), 5)))


# ---------------------------------------------------------------- 主流程
def main():
    global TH5_MIN, X_MIN
    ap = argparse.ArgumentParser(add_help=True)
    ap.add_argument("point", nargs="*", type=float, help="x z alpha")
    ap.add_argument("--map", action="store_true")
    ap.add_argument("--sweep", action="store_true")
    ap.add_argument("--l3", type=float, default=L3)
    ap.add_argument("--l1", type=float, default=L1)
    ap.add_argument("--l2", type=float, default=L2)
    ap.add_argument("--l0", type=float, default=L0)
    ap.add_argument("--th5min", type=float, default=TH5_MIN,
                    help="放宽大臂下限做假设分析（270 度舵机理论可到 -45）")
    ap.add_argument("--xmin", type=float, default=X_MIN,
                    help="末端 x 下限，默认 65mm")
    a = ap.parse_args()

    TH5_MIN = a.th5min
    X_MIN = a.xmin
    l0, l1, l2, l3 = a.l0, a.l1, a.l2, a.l3

    print(f"L0={l0:g}  L1={l1:g}  L2={l2:g}  L3={l3:g}   (mm)")
    print(f"theta5 in [{TH5_MIN:g},{TH5_MAX:g}]  "
          f"theta4 in [{TH4_MIN:g},{TH4_MAX:g}]  "
          f"theta3 in [{TH3_MIN:g},{TH3_MAX:g}]  "
          f"末端 x > {X_MIN:g}\n")

    if a.point:
        if len(a.point) != 3:
            print("需要 3 个参数: x z alpha")
            return 1
        print("== 单点求解 ==")
        show(*a.point, l0, l1, l2, l3)
        return 0

    selftest(l0, l1, l2, l3)

    print("\n== 关键点（用户原始目标，y 前向分量直接当 x） ==")
    print("   z 已换算到新原点（1 号舵机轴 = 0，地面 = -220），物理位置与旧表一致")
    cases = [
        (200.0, -220.0, -45.0, "原 (0,200,0,-45) 爪尖贴地"),
        (230.0, -220.0, -30.0, "原 (0,230,0,-30) 爪尖贴地"),
        (120.0, -100.0, -20.0, "原 (-80,120,120,-20)"),
        (180.0, -240.0, -80.0, "原 (50,180,-20,-80) 地下 20"),
        (100.0, -70.0, -60.0, "参考 A"),
        (200.0, 0.0, -45.0, "肩高水平前伸 200"),
        (0.0, 80.0, 0.0, "参考 B 肩高 +80"),
    ]
    for x, z, al, note in cases:
        print(f"   [{note}]")
        show(x, z, al, l0, l1, l2, l3)

    print("\n== 肩高 z=0 上的 alpha 可行段 ==")
    for x in range(0, 361, 20):
        hits = [al for al in range(-90, 1, 5)
                if ik(float(x), 0.0, float(al), l0, l1, l2, l3)[0] is not None]
        if hits:
            print(f"   x={x:4d} : alpha {min(hits):+4d} .. {max(hits):+4d}  "
                  f"({len(hits)} 档可用)")
        else:
            print(f"   x={x:4d} : 无解")

    if a.map:
        print_map(l0, l1, l2, l3)

    if a.sweep:
        print("\n== L3 敏感性（肩高 z=0, alpha=-45 时最远可达 x） ==")
        for cand in (60.0, 100.0, 120.0, 150.0, 180.0):
            best = None
            for x10 in range(0, 6001):
                x = x10 / 10.0
                if ik(x, 0.0, -45.0, l0, l1, l2, cand)[0] is not None:
                    best = x
            print(f"   L3={cand:5.0f} -> 最远 x = "
                  f"{'无解' if best is None else f'{best:.1f} mm'}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
