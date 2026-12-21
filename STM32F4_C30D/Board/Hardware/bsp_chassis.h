#ifndef __BSP_CHASSIS_H
#define __BSP_CHASSIS_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 差速底盘：编码器测速 + 运动学正逆解 + 速度环
 *
 * 一、换算依据
 *    编码器为霍尔增量式，正交解码 4 倍频；电机减速比 30；编码器线数 13；
 *    车轮直径 85 mm（实测外径）；两驱动轮轮距 170 mm（实测，原 177 mm 是估的）。据此：
 *      每轮转 1 圈计数 = 4 x 13 x 30 = 1560
 *      轮周长       = pi x 0.085 = 0.26704 m
 *      每米计数     = 1560 / 0.26704 = 5841.9
 *    注：85 mm 是轮胎外径的几何测量值。轮胎受压后有效滚动半径略小，
 *    所以实车跑直线标出来的 countsPerMeter 会比 5841.9 略大一点，属正常。
 *
 * 二、方向约定
 *    左轮 A、右轮 B，正占空比 = 前进。电机极性与编码器极性分开标定：
 *    motorDir[] 管输出方向，encoderSign[] 管计数方向，互不牵连。
 *    实测给 A、B 正向 PWM 时计数为负，故默认 encoderSign 取 -motorDir，
 *    即 A = -1、B = +1。若某路「轮子转对了但速度符号相反」，改这一项即可。
 *
 * 三、采样与闭环
 *    20 ms 固定节拍，Δt 取 Timer_GetUsTicks() 的实际间隔而非标称 20 ms，
 *    这样主循环抖动不会变成速度误差。控制律为前馈 + PI：
 *      out = deadZone x sign(target) + Kp x err + Ki x integral
 *    前馈只用参数区标定过的死区值，未标定（0）时跳过。
 *    Kp = Ki = 0 时退化为纯前馈，等价开环。
 */

/* 圆周率与整圈，odom 航向归一用 */
#define CHASSIS_PI                  3.14159265f
#define CHASSIS_TWO_PI              6.28318531f

/* 机械常数：换轮子或换电机只需改这一段 */
#define CHASSIS_WHEEL_DIAMETER_M    0.085f
#define CHASSIS_GEAR_RATIO          30.0f
#define CHASSIS_ENCODER_PPR         13.0f
#define CHASSIS_ENCODER_MULTIPLE    4.0f
#define CHASSIS_WHEEL_BASE_M        0.170f

#define CHASSIS_COUNTS_PER_REV      (CHASSIS_ENCODER_MULTIPLE * CHASSIS_ENCODER_PPR * CHASSIS_GEAR_RATIO)
#define CHASSIS_COUNTS_PER_METER    (CHASSIS_COUNTS_PER_REV / (3.14159265f * CHASSIS_WHEEL_DIAMETER_M))

/* 采样与控制周期 */
#define CHASSIS_TICK_US             20000U
#define CHASSIS_TICK_MIN_US         (CHASSIS_TICK_US / 2U)  /* 防重复调用的下限 */

/*
 * 控制源：谁在开车。
 *
 * 用户可能根本不用上位机（手敲 motor、手柄遥控、跑标定），所以看门狗不能无条件开。
 * LOCAL 时完全不看超时；一旦收到 HEX 0x05 就切成 HOST 并开始计超时，
 * 超时或任何本地停车动作都会切回 LOCAL。
 */
/**
  * @brief  底盘速度控制源：本地（LOCAL）或上位机（HOST）
  */
typedef enum __ChassisSource_T
{
    CHASSIS_SRC_LOCAL = 0,
    CHASSIS_SRC_HOST  = 1
} ChassisSource_T;

/*
 * 通信看门狗：不看时间，看"超时窗口内还能跑多远"。
 *
 *   超时阈值 = 允许位移 / 当前速度      （速度取目标与实测的较大值）
 *
 * 1.0 m 的位移里要留出 0.3 m 给滑行 —— Chassis_Stop() 是断输出高阻滑行，
 * 车还会往前走一段，所以窗口按 0.7 m 设计。低速时用 2000 ms 兜底，
 * 下限 150 ms 是为了给上位机留出发送周期（20 Hz 是 50 ms）。
 */
#define CHASSIS_HOST_GUARD_DISTANCE_M   0.7f
#define CHASSIS_HOST_GUARD_MAX_MS       2000U
#define CHASSIS_HOST_GUARD_MIN_MS       150U

/* 目标限幅：超出即截断，避免一条命令把车甩出去 */
#define CHASSIS_MAX_LINEAR_MPS      1.0f
#define CHASSIS_MAX_ANGULAR_RPS     4.0f

/* 积分限幅，单位 m/s*s，防止堵转时积分饱和 */
#define CHASSIS_INTEGRAL_LIMIT      0.5f

/* 轮序 */
#define CHASSIS_LEFT                0U   /* A 路 */
#define CHASSIS_RIGHT               1U   /* B 路 */

/**
  * @brief  底盘状态快照结构：速度、里程与航向等
  */
typedef struct __ChassisState_T
{
    float    wheelMps[2];    /* [0] 左轮 [1] 右轮，单位 m/s */
    float    linearMps;      /* 底盘线速度 m/s */
    float    angularRps;     /* 底盘角速度 rad/s，逆时针为正 */
    float    odomX;          /* 航迹推算位置 m */
    float    odomY;
    float    odomYaw;        /* 航向角 rad */
    float    distanceM;      /* 累计路程 m，只累加不扣减 */
    uint32_t dtUs;           /* 上次采样实际间隔 us */
    uint32_t tickCount;      /* 采样次数，用于判断是否在跑 */
    int16_t  lastCounts[2];   /* 调试：上一拍原始计数 */
    float    countsPerMeter; /* 调试：当前生效的每米脉冲 */
} ChassisState_T;

/**
  * @brief  初始化差速底盘：加载标定参数与里程清零
  * @return 无返回值
  */
void Chassis_Init(void);
/**
  * @brief  底盘速度环步进，由 20 ms 硬实时任务调用
  * @return 无返回值
  */
void Chassis_Step(void);          /* 硬实时任务调用：每 20ms 一次 */
/**
  * @brief  主循环调用：把校准报告从内部缓冲发出去
  * @return 无返回值
  */
void Chassis_PollReport(void);    /* 主循环调用：把校准报告发出去 */

/*
 * 速度环自动校准。前提是车轮架空，校准时逐轮单独驱动。
 * reportCom 为结果回报的串口号，传 0 表示不打印。
 * 返回 0 表示已启动，1 车正在运行、2 安全闸未开放、3 已在标定中。
 */
/**
  * @brief  启动底盘速度环标定
  * @param  reportCom 标定报告输出串口
  * @return 1=已启动，0=正被遥控占用
  */
uint8_t Chassis_CalibStart(uint8_t reportCom);
/**
  * @brief  中止当前标定
  * @return 无返回值
  */
void    Chassis_CalibAbort(void);
/**
  * @brief  判断是否处于标定中
  * @return 1=标定中，0=否
  */
uint8_t Chassis_IsCalibrating(void);

/*
 * 设置底盘目标速度。lineMps 为前进方向线速度，angularRps 为自转角速度。
 * 两者同时为 0 等价于 Chassis_Stop()。
 */
/**
  * @brief  设置底盘目标速度（本地控制源，无看门狗）
  * @param  lineMps 目标线速度，m/s
  * @param  angularRps 目标角速度，rad/s
  * @return 无返回值
  */
void Chassis_SetVelocity(float lineMps, float angularRps);   /* 本地控制源 */
/**
  * @brief  设置底盘目标速度（上位机控制源，带看门狗）
  * @param  lineMps 目标线速度，m/s
  * @param  angularRps 目标角速度，rad/s
  * @return 无返回值
  */
void Chassis_SetHostVelocity(float lineMps, float angularRps); /* 上位机控制源，带看门狗 */
/**
  * @brief  停止底盘（断输出高阻滑行）
  * @return 无返回值
  */
void Chassis_Stop(void);

/* 控制源与看门狗状态，供 motor 命令与上位机排查 */
/**
  * @brief  获取当前控制源（本地/上位机）
  * @return 当前控制源枚举
  */
ChassisSource_T Chassis_GetSource(void);
/**
  * @brief  获取上位机看门狗累计触发次数
  * @return 累计触发次数
  */
uint32_t        Chassis_GetHostTimeoutCount(void);  /* 看门狗累计触发次数 */
/**
  * @brief  获取当前生效的看门狗超时阈值
  * @return 超时阈值，单位 ms
  */
uint32_t        Chassis_GetHostGuardMs(void);       /* 当前生效的超时阈值 */
/**
  * @brief  获取距上一次上位机速度帧的毫秒数
  * @return 静默时长，单位 ms
  */
uint32_t        Chassis_GetHostSilenceMs(void);     /* 距上一次 0x05 的毫秒数 */

/**
  * @brief  获取当前底盘状态快照（速度/里程/姿态等）
  * @return 指向状态结构体的只读指针
  */
const ChassisState_T *Chassis_GetState(void);
/**
  * @brief  获取当前目标线速度
  * @return 目标线速度，m/s
  */
float   Chassis_GetTargetLinear(void);
/**
  * @brief  获取当前目标角速度
  * @return 目标角速度，rad/s
  */
float   Chassis_GetTargetAngular(void);
/**
  * @brief  判断底盘是否有非零目标速度
  * @return 1=有速度指令，0=静止
  */
uint8_t Chassis_IsActive(void);
/**
  * @brief  参数区改动后刷新每米计数等标定值
  * @return 无返回值
  */
void    Chassis_ReloadCalibration(void); /* 参数区改动后刷新每米计数 */
/**
  * @brief  里程与航向清零
  * @return 无返回值
  */
void    Chassis_ResetOdometry(void);      /* 里程与航向清零（调试/上车前） */
/**
  * @brief  判断每米计数是否来自参数区标定值
  * @return 1=已标定，0=默认值
  */
uint8_t Chassis_IsCalibrated(void);   /* 每米计数是否来自参数区标定值 */
/**
  * @brief  获取当前每米编码计数
  * @return 每米计数
  */
float   Chassis_GetCountsPerMeter(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_CHASSIS_H */
