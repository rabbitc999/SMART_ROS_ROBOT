#ifndef __BSP_ARM_H
#define __BSP_ARM_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 机械臂二维坐标控制（x-z 矢状面）
 *
 * 底座没有偏航自由度，整条手臂只在竖直平面里动，所以位置只需要两个数：
 *   x  底座轴线正前方的水平距离，mm
 *   z  以 1 号舵机轴为原点的高度，mm —— 向上为正，地面在 z = -220
 *      （原点是肩关节轴线，不是地面：底座法兰到地面就是 L0 = 220mm，
 *       所以 z=-220 是地面、z=0 与肩同高、z>0 才是抬手）
 * 夹爪朝向（alpha）不开放：三个关节只有两个位置自由度，剩下一个是冗余的，
 * 由本模块自动挑一个能解且姿态自然的取值，见 Arm_Plan()。
 *
 * 几何常数来自 Project/CMake/arm_kinematics.py 的实测模型（L0 = 22cm 实测），
 * 换手臂/换连杆必须同步改这里和那个脚本，否则算出来的位置会对不上。
 */

#define ARM_L0_MM        220.0f   /* 地面 -> 肩关节轴线的竖直距离 */
#define ARM_L1_MM        105.0f   /* 肩 -> 肘 */
#define ARM_L2_MM        75.0f    /* 肘 -> 腕 */
#define ARM_L3_MM        180.0f   /* 腕 -> 爪末端（闭合后） */

/* 关节软限位，源自官方 z_kinematics.c，未放宽 */
#define ARM_TH5_MIN      0.0f     /* 大臂与 +x 夹角，只允许上半平面 */
#define ARM_TH5_MAX      180.0f
#define ARM_TH4_MIN      0.0f     /* 肘弯折量，只能往一个方向弯 */
#define ARM_TH4_MAX      135.0f
#define ARM_TH3_MIN      (-90.0f) /* 腕补偿角 */
#define ARM_TH3_MAX      90.0f

/* 目标坐标的编辑范围：末端太靠近底座会撞车体，这里和 IK 用的是同一个下限 */
#define ARM_X_MIN_MM     65.0f
#define ARM_X_MAX_MM     350.0f
#define ARM_Z_MIN_MM     (-ARM_L0_MM)              /* -220，爪尖落地 */
#define ARM_Z_MAX_MM     (ARM_L1_MM + ARM_L2_MM + ARM_L3_MM)  /* 360，竖直伸直 */

/*
 * 注意：上面四个数只是输入编辑范围，不等于实际可达域。
 *
 * 可达性由 Arm_SolveIk 按"剥掉 L3 后的腕点"判定：
 *     xw = x - L3*cos(alpha)
 *     zw = z - L3*sin(alpha)
 *     d  = sqrt(xw*xw + zw*zw)，要求 |L1-L2| <= d <= L1+L2（30 ~ 180 mm）
 * 而 alpha 只能取 s_AlphaPrefer 里那九档（-45 ~ +30），中间没有 90。
 * 所以 z 越高越解不出来：z = 360 只有 alpha = 90（竖直）才成立，而 90 不在候选里。
 * 实测（2026-11-29）z 上限约 270，且要配合 x 约 156 才有多档姿态可选。
 *
 * 反例：(100, 300) 明明在编辑范围内，九档姿态算出的 d 都在 217~490，
 * 必然回 ARM_ERR_TOO_FAR。上位机做轨迹规划要按上面的公式筛点，
 * 不要把 X/Z 范围当成一个矩形可达域来用。
 */

/* 单次移动的平滑时间 */
#define ARM_MOVE_MS      300U

/*
 * 爪子两个自由度（与 SERVO_GRIPPER_PERCENT_MAX / TH3 限位保持一致）
 *
 *   开合  ID5  0~75 %，靠 Servo_SetGripper() 换算脉宽
 *   旋转  ID4  与腕关节是同一个舵机，-90~90 度，对应 IK 里的 s4
 *
 * 旋转之所以单独开放：IK 只能按 s_AlphaPrefer 自动挑姿态，用户没法指定
 * 夹爪朝哪。arm spin 就是手动指定这一维，代价是爪尖位置会跟着动
 * （因为爪尖挂在 L3 末端），所以执行后位姿记录会重新按正解算一遍。
 */
#define ARM_GRIPPER_MIN  0U
#define ARM_GRIPPER_MAX  75U

/* 逆解状态码 */
/**
  * @brief  机械臂逆解状态码：ARM_OK 表示成功，其余为各类失败原因
  */
typedef enum __ArmStatus_T
{
    ARM_OK = 0,
    ARM_ERR_X_MIN,      /* 末端 x 太小，会撞底座/车体 */
    ARM_ERR_Z_LOW,      /* 腕点钻到地面以下 */
    ARM_ERR_TOO_FAR,    /* 超出 L1+L2 可达半径 */
    ARM_ERR_TOO_CLOSE,  /* 小于 |L1-L2|，折叠死区 */
    ARM_ERR_SHOULDER,   /* 大臂角超限 */
    ARM_ERR_ELBOW,      /* 肘弯折量超限 */
    ARM_ERR_WRIST,      /* 腕补偿角超限 */
    ARM_ERR_UNREACHABLE /* 试遍所有候选姿态都无解 */
} ArmStatus_T;

/**
  * @brief  初始化机械臂：载入参数区关节角并下发舵机
  * @return 无返回值
  */
void        Arm_Init(void);
/**
  * @brief  将末端移动到指定 x/z 坐标（mm），内部做逆解与软限位检查
  * @param  xMm 目标 x 坐标，单位 mm
  * @param  zMm 目标 z 坐标，单位 mm
  * @return 逆解状态码，ARM_OK 表示成功
  */
ArmStatus_T Arm_MoveTo(float xMm, float zMm);
/**
  * @brief  检查目标点是否可达并给出候选夹爪姿态角，不实际下发舵机
  * @param  xMm 目标 x 坐标，单位 mm
  * @param  zMm 目标 z 坐标，单位 mm
  * @param  alphaDeg 输出：候选夹爪姿态角（度）
  * @return 逆解状态码，ARM_OK 表示可达
  */
ArmStatus_T Arm_Check(float xMm, float zMm, float *alphaDeg);
/**
  * @brief  单独设置腕关节（爪旋转）角度，肩肘保持不动
  * @param  angleDeg 腕部目标角度，单位度
  * @return 逆解状态码，ARM_OK 表示成功
  */
ArmStatus_T Arm_SetWrist(float angleDeg);
/**
  * @brief  设置夹爪开合百分比
  * @param  percent 开合百分比，0~75
  * @return 无返回值
  */
void        Arm_SetGripper(uint8_t percent);
/**
  * @brief  获取当前夹爪开合百分比
  * @return 夹爪开合百分比，0~75
  */
uint8_t     Arm_GetGripper(void);
/**
  * @brief  机械臂回到上电默认中位姿态
  * @return 无返回值
  */
void        Arm_Home(void);
/**
  * @brief  由当前三个关节角正解出末端 x/z 坐标与夹爪姿态角
  * @param  xMm 输出：末端 x 坐标（mm）
  * @param  zMm 输出：末端 z 坐标（mm）
  * @param  alphaDeg 输出：夹爪姿态角（度）
  * @return 无返回值
  */
void        Arm_GetPose(float *xMm, float *zMm, float *alphaDeg);
/**
  * @brief  读取当前三个关节角（肩 s2 / 肘 s3 / 腕 s4）
  * @param  s2 输出：大臂角（度）
  * @param  s3 输出：肘角（度）
  * @param  s4 输出：腕角（度）
  * @return 无返回值
  */
void        Arm_GetAngles(float *s2, float *s3, float *s4);
/**
  * @brief  把逆解状态码翻译成中文说明文本
  * @param  status 逆解状态码
  * @return 状态码对应的中文描述字符串
  */
const char *Arm_StatusText(ArmStatus_T status);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_ARM_H */
