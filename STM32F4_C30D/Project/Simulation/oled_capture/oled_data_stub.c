/**
  * @file oled_data_stub.c
  * @brief 界面数据桩：给 gui.c / gui_page.c 提供有意义的假数据
  *
  * gui_page.c 画每一页会读参数区、底盘状态、姿态、电池、超声波等。
  * 宿主机上没有硬件，若全返回 0，主页只有一片 "0.0 / 0%"，看不出排版对不对。
  *
  * 这里给一组固定但**贴近实车**的值——目的不是测硬件，而是测界面：
  * 数字宽度、单位对齐、进度条位置、超限提示这类问题能直接看出来。
  *
  * 所有原型以固件头文件为准，符号清单来自
  *   nm -u gui.o gui_page.o
  * 改桩前重新跑一次那条命令，并回头文件核对签名。
  */
#include <stdint.h>
#include <string.h>

#include "bsp_param.h"
#include "bsp_attitude.h"
#include "bsp_chassis.h"
#include "bsp_battery.h"
#include "bsp_ultrasonic.h"
#include "bsp_safety.h"
#include "bsp_servo.h"
#include "bsp_arm.h"
#include "bsp_beep.h"
#include "bsp_gamepad.h"
#include "net_link.h"
#include "app_pad.h"

/* ------------------------------------------------------------------ */
/* 系统节拍                                                            */
/* ------------------------------------------------------------------ */

/**
 * @brief  假系统节拍：每次调用前进 10 ms，让动画页有变化
 * @param  无
 * @retval 累加的毫秒计数
 */
uint32_t HAL_GetTick(void)
{
    static uint32_t s_Tick = 1000U;
    s_Tick += 10U;      /* 每次前进 10 ms，让动画类页面有变化 */
    return s_Tick;
}

/* ------------------------------------------------------------------ */
/* 参数区：一份接近实车标定的 Param_T                                  */
/* ------------------------------------------------------------------ */

static Param_T s_Param;

/**
 * @brief  参数初始化桩（空实现）
 * @param  无
 * @retval 无
 */
void Param_Init(void)  { }
/**
 * @brief  参数下发桩（空实现）
 * @param  无
 * @retval 无
 */
void Param_Apply(void) { }
/**
 * @brief  参数恢复默认桩（空实现）
 * @param  无
 * @retval 无
 */
void Param_ResetDefaults(void) { }

/**
 * @brief  读取参数快照（首次调用填入接近实车标定的值）
 * @param  无
 * @retval 参数结构指针
 */
const Param_T *Param_Get(void)
{
    static int s_Init = 0;

    if (s_Init == 0)
    {
        int i;
        memset(&s_Param, 0, sizeof(s_Param));
        s_Param.magic   = PARAM_MAGIC;
        s_Param.version = PARAM_VERSION;
        s_Param.size    = (uint16_t)sizeof(Param_T);

        for (i = 0; i < (int)PARAM_MOTOR_COUNT; i++)
        {
            s_Param.motorDir[i]       = 1;        /* 正占空比 = 前进 */
            s_Param.countsPerMeter[i] = 5841.9f;  /* 实车标定值 */
            s_Param.deadZone[i][0]    = 0U;       /* 未标定 */
            s_Param.deadZone[i][1]    = 0U;
            s_Param.encoderSign[i]    = -1;       /* 默认 -motorDir */
        }
        s_Init = 1;
    }
    return &s_Param;
}

/**
 * @brief  读取可编辑参数缓冲指针
 * @retval 参数结构指针
 */
Param_T *Param_Working(void)  { return &s_Param; }
/**
 * @brief  参数保存桩
 * @retval 恒 0
 */
uint8_t  Param_Save(void)     { return 0U; }
/**
 * @brief  参数加载桩
 * @retval 恒 0
 */
uint8_t  Param_Load(void)     { return 0U; }
/**
 * @brief  参数是否已存储桩
 * @retval 恒 1
 */
uint8_t  Param_IsStored(void) { return 1U; }

/**
 * @brief  参数 CRC 桩
 * @param  data: 数据首地址
 * @param  length: 字节数
 * @retval 恒 0
 */
uint32_t Param_Crc32(const uint8_t *data, uint32_t length)
{
    (void)data; (void)length;
    return 0U;
}

/* ------------------------------------------------------------------ */
/* 姿态                                                                */
/* ------------------------------------------------------------------ */

/**
 * @brief  姿态复位桩（空实现）
 * @param  无
 * @retval 无
 */
void Attitude_Reset(void) { }

/**
 * @brief  读取姿态模式桩
 * @retval 恒 6 轴模式
 */
AttitudeMode_T Attitude_GetMode(void)          { return (AttitudeMode_T)0; }  /* 6 轴 */
/* 注意：枚举里 ATTITUDE_STATUS_NO_IMU = 0，写 (AttitudeStatus_T)0 会变成
 * "IMU 不可用"，主页姿态行显示 R=-- P=-- Y=--。必须显式给 RUNNING。 */
/**
 * @brief  读取姿态状态桩（显式返回 RUNNING，避免显示成 IMU 不可用）
 * @retval 运行状态
 */
AttitudeStatus_T Attitude_GetStatus(void)      { return ATTITUDE_STATUS_RUNNING; }
/**
 * @brief  磁力计探测桩
 * @retval 恒 0
 */
int8_t   Attitude_ProbeMag(void)               { return 0; }
/**
 * @brief  磁力计可用性桩
 * @retval 恒 0（不可用）
 */
uint8_t  Attitude_IsMagUsable(void)            { return 0U; }
/**
 * @brief  磁力计标定进度桩
 * @retval 恒 0
 */
float    Attitude_GetCalibProgress(void)       { return 0.0f; }
/**
 * @brief  航向播种次数桩
 * @retval 恒 0
 */
uint16_t Attitude_GetSeedCount(void)           { return 0U; }

/**
 * @brief  读取陀螺零偏桩（给接近零的值以检查符号与小数位）
 * @param  axis: 轴编号 0=X 1=Y 2=Z
 * @retval 零偏值
 */
float Attitude_GetGyroBias(uint8_t axis)
{
    /* 0=X 1=Y 2=Z，给接近零的偏置，检查符号位与小数位 */
    return (axis == 0U) ? 0.012f : ((axis == 1U) ? -0.021f : 0.003f);
}

/* 固件返回指向内部静态结构的 const 指针 */
/**
 * @brief  读取姿态角桩（首次填入固定角度）
 * @param  无
 * @retval 姿态角指针
 */
const AttitudeAngle_T *Attitude_GetAngle(void)
{
    static AttitudeAngle_T s_Angle;
    static int s_Init = 0;

    if (s_Init == 0)
    {
        s_Angle.roll  =  0.3f;
        s_Angle.pitch = -1.2f;
        s_Angle.yaw   = 45.7f;
        s_Init = 1;
    }
    return &s_Angle;
}

/* ------------------------------------------------------------------ */
/* 底盘：非零速度与里程，检查小数位与符号                              */
/* ------------------------------------------------------------------ */

/**
 * @brief  读取底盘状态桩（非零速度与里程，检查排版小数位/符号）
 * @param  无
 * @retval 底盘状态指针
 */
const ChassisState_T *Chassis_GetState(void)
{
    static ChassisState_T s_State;
    static int s_Init = 0;

    if (s_Init == 0)
    {
        memset(&s_State, 0, sizeof(s_State));
        s_State.linearMps   =  0.25f;
        s_State.angularRps  = -0.10f;
        s_State.odomX       =  1.234f;
        s_State.odomY       = -0.567f;
        s_State.odomYaw     =  0.798f;
        s_State.distanceM   =  2.345f;
        s_State.wheelMps[0] =  0.31f;
        s_State.wheelMps[1] =  0.19f;
        s_Init = 1;
    }
    return &s_State;
}

/**
 * @brief  底盘是否标定中桩
 * @retval 恒 0
 */
uint8_t Chassis_IsCalibrating(void) { return 0U; }
/**
 * @brief  底盘是否已标定桩
 * @retval 恒 1
 */
uint8_t Chassis_IsCalibrated(void)  { return 1U; }
/**
 * @brief  底盘是否激活桩
 * @retval 恒 1
 */
uint8_t Chassis_IsActive(void)      { return 1U; }

/**
 * @brief  启动底盘标定桩
 * @param  reportCom: 上报串口号（不使用）
 * @retval 恒 1（成功）
 */
uint8_t Chassis_CalibStart(uint8_t reportCom) { (void)reportCom; return 1U; }
/**
 * @brief  中止底盘标定桩（空实现）
 * @param  无
 * @retval 无
 */
void    Chassis_CalibAbort(void) { }
/**
 * @brief  底盘停车桩（空实现）
 * @param  无
 * @retval 无
 */
void    Chassis_Stop(void)       { }

/**
 * @brief  读取每米计数桩
 * @retval 恒 5841.9
 */
float Chassis_GetCountsPerMeter(void) { return 5841.9f; }

/**
 * @brief  读取底盘控制源桩
 * @retval 恒 LOCAL
 */
ChassisSource_T Chassis_GetSource(void)         { return (ChassisSource_T)0; }
/**
 * @brief  读取 HOST 超时次数桩
 * @retval 恒 0
 */
uint32_t        Chassis_GetHostTimeoutCount(void) { return 0U; }
/**
 * @brief  读取 HOST 看门狗阈值桩
 * @retval 恒 700 ms
 */
uint32_t        Chassis_GetHostGuardMs(void)      { return 700U; }
/**
 * @brief  读取 HOST 静默时长桩
 * @retval 恒 0
 */
uint32_t        Chassis_GetHostSilenceMs(void)    { return 0U; }

/* ------------------------------------------------------------------ */
/* 电池 / 超声波                                                       */
/* ------------------------------------------------------------------ */

/**
 * @brief  读取电池电压桩
 * @retval 恒 11.51 V
 */
float Battery_GetVoltage(void) { return 11.51f; }
/**
 * @brief  读取电池 ADC 原始值桩
 * @param  channel: 通道号（不使用）
 * @retval 恒 1323
 */
uint16_t Battery_GetAdc(uint32_t channel)
{
    (void)channel;
    return 1323U;      /* 与 11.5 V 对应的典型原始值 */
}

/**
 * @brief  读取 VDDA 电压桩
 * @retval 恒 3241 mV
 */
uint16_t Battery_GetVddaMv(void) { return 3241U; }

/**
 * @brief  读取超声波距离桩（前 25.4 / 后 183.2 cm）
 * @param  id: 探头编号
 * @retval 距离厘米
 */
float Ultrasonic_GetDistanceCm(UltrasonicId_T id)
{
    return (id == ULTRASONIC_FRONT) ? 25.4f : 183.2f;
}

/**
 * @brief  超声波是否测量中桩
 * @param  id: 探头编号（不使用）
 * @retval 恒 0
 */
uint8_t Ultrasonic_IsMeasuring(UltrasonicId_T id) { (void)id; return 0U; }

/* ------------------------------------------------------------------ */
/* 安全                                                                */
/* ------------------------------------------------------------------ */

/**
 * @brief  急停状态桩
 * @retval 恒 0
 */
uint8_t  Safety_IsEstopped(void)          { return 0U; }
/**
 * @brief  电机安全使能桩
 * @retval 恒 1
 */
uint8_t  Safety_IsMotorEnabled(void)      { return 1U; }
/**
 * @brief  急停触发次数桩
 * @retval 恒 0
 */
uint32_t Safety_GetEstopTripCount(void)   { return 0U; }
/**
 * @brief  使能开关切换次数桩
 * @retval 恒 3
 */
uint32_t Safety_GetEnableSwitchCount(void) { return 3U; }
/**
 * @brief  使能开关电平桩
 * @retval 恒 1
 */
uint8_t  Safety_GetEnableLevel(void)      { return 1U; }
/**
 * @brief  急停长按时长桩
 * @retval 恒 0
 */
uint16_t Safety_GetEstopHoldMs(void)      { return 0U; }
/**
 * @brief  急停长按门限桩
 * @retval 恒 1500 ms
 */
uint16_t Safety_GetEstopHoldTargetMs(void) { return 1500U; }

/* ------------------------------------------------------------------ */
/* 舵机与机械臂                                                        */
/* ------------------------------------------------------------------ */

/**
 * @brief  全部舵机卸力桩（空实现）
 * @param  无
 * @retval 无
 */
void Servo_StopAll(void) { }
/**
 * @brief  舵机控制夹爪桩（空实现）
 * @param  percent: 开合度
 * @param  timeMs: 时间
 * @retval 无
 */
void Servo_SetGripper(uint8_t percent, uint16_t timeMs) { (void)percent; (void)timeMs; }
/**
 * @brief  舵机设角桩（空实现）
 * @param  joint: 关节编号
 * @param  angle: 角度
 * @param  timeMs: 时间
 * @retval 无
 */
void Servo_SetAngle(ServoJoint_T joint, float angle, uint16_t timeMs)
{
    (void)joint; (void)angle; (void)timeMs;
}

/**
 * @brief  机械臂回中桩（空实现）
 * @param  无
 * @retval 无
 */
void Arm_Home(void) { }

/**
 * @brief  读取机械臂末端位姿桩（固定 160/200/15）
 * @param  xMm: 输出 x
 * @param  zMm: 输出 z
 * @param  alphaDeg: 输出姿态角
 * @retval 无
 */
void Arm_GetPose(float *xMm, float *zMm, float *alphaDeg)
{
    if (xMm      != NULL) *xMm      = 160.0f;
    if (zMm      != NULL) *zMm      = 200.0f;
    if (alphaDeg != NULL) *alphaDeg =  15.0f;
}

/**
 * @brief  读取机械臂三关节角桩（与文档配图保持同一组值）
 * @param  s2: 输出肩角
 * @param  s3: 输出肘角
 * @param  s4: 输出腕角
 * @retval 无
 */
void Arm_GetAngles(float *s2, float *s3, float *s4)
{
    /* s4 是腕角（爪子旋转），文档的 ui-fig3 用的是 +30 度，
     * 这里保持同一组数值，导出的图与文档描述才对得上。 */
    if (s2 != NULL) *s2 =  30.9f;
    if (s3 != NULL) *s3 =  63.3f;
    if (s4 != NULL) *s4 =  30.0f;
}

/* 爪子旋转页直接读这个（腕关节角度），单位度 */
/**
 * @brief  读取腕关节角桩
 * @retval 恒 30 度
 */
float Arm_GetWrist(void) { return 30.0f; }

/**
 * @brief  机械臂移动桩
 * @param  xMm: 目标 x
 * @param  zMm: 目标 z
 * @retval 恒 ARM_OK
 */
ArmStatus_T Arm_MoveTo(float xMm, float zMm)
{
    (void)xMm; (void)zMm;
    return ARM_OK;
}

/**
 * @brief  机械臂可达性检查桩
 * @param  xMm: 目标 x
 * @param  zMm: 目标 z
 * @param  alphaDeg: 输出姿态角
 * @retval 恒 ARM_OK
 */
ArmStatus_T Arm_Check(float xMm, float zMm, float *alphaDeg)
{
    (void)xMm; (void)zMm;
    if (alphaDeg != NULL) *alphaDeg = 15.0f;
    return ARM_OK;
}

/**
 * @brief  机械臂设腕角桩
 * @param  angleDeg: 角度（不使用）
 * @retval 恒 ARM_OK
 */
ArmStatus_T Arm_SetWrist(float angleDeg) { (void)angleDeg; return ARM_OK; }
/**
 * @brief  机械臂设夹爪桩（空实现）
 * @param  percent: 开合度
 * @retval 无
 */
void        Arm_SetGripper(uint8_t percent) { (void)percent; }
/**
 * @brief  读取夹爪开合桩
 * @retval 恒 60 %
 */
uint8_t     Arm_GetGripper(void) { return 60U; }

/**
 * @brief  机械臂状态码文本桩
 * @param  status: 状态码（不使用）
 * @retval 恒 "OK"
 */
const char *Arm_StatusText(ArmStatus_T status) { (void)status; return "OK"; }

/* ------------------------------------------------------------------ */
/* 手柄 / 遥控                                                         */
/* ------------------------------------------------------------------ */

/**
 * @brief  读取手柄状态桩（清零并返回 0 = 未连接）
 * @param  state: 输出状态结构
 * @retval 恒 0
 */
uint8_t Gamepad_GetState(GamepadState_T *state)
{
    if (state != NULL) memset(state, 0, sizeof(*state));
    return 0U;      /* 0 = 无数据，界面显示"未连接" */
}

/**
 * @brief  读取手柄统计桩（清零）
 * @param  stats: 输出统计结构
 * @retval 无
 */
void Gamepad_GetStats(GamepadStats_T *stats)
{
    if (stats != NULL) memset(stats, 0, sizeof(*stats));
}

/**
 * @brief  手柄链路是否存活桩
 * @retval 恒 0
 */
uint8_t Gamepad_IsLinkAlive(void) { return 0U; }

/**
 * @brief  遥控禁用桩（空实现）
 * @param  无
 * @retval 无
 */
void AppPad_Disable(void) { }
/**
 * @brief  读取遥控模式桩
 * @retval 恒 NO_LINK
 */
AppPadMode_T AppPad_GetMode(void) { return (AppPadMode_T)0; }

/* ------------------------------------------------------------------ */
/* 网络链路                                                            */
/* ------------------------------------------------------------------ */

/**
 * @brief  读取 IP 桩
 * @retval 恒 "192.168.1.50"
 */
const char *NetLink_GetIp(void)  { return "192.168.1.50"; }
/**
 * @brief  是否有信号读数桩
 * @retval 恒 1
 */
uint8_t NetLink_HasRssi(void)        { return 1U; }
/**
 * @brief  信号格数桩
 * @retval 恒 3
 */
uint8_t NetLink_GetRssiLevel(void)   { return 3U; }   /* 0~4，3 格 */
/**
 * @brief  信号百分比桩
 * @retval 恒 62
 */
uint8_t NetLink_GetRssiPercent(void) { return 62U; }  /* -65 dBm 附近 */
/**
 * @brief  信号 dBm 桩
 * @retval 恒 -65
 */
int16_t NetLink_GetRssi(void)        { return -65; }

/* ------------------------------------------------------------------ */
/* 蜂鸣器                                                              */
/* ------------------------------------------------------------------ */

/**
 * @brief  蜂鸣器鸣叫桩（空实现）
 * @param  onMs: 响时长
 * @param  offMs: 停时长
 * @param  cycles: 次数
 * @retval 无
 */
void Beep_Play(uint32_t onMs, uint32_t offMs, uint32_t cycles)
{
    (void)onMs; (void)offMs; (void)cycles;
}

/**
 * @brief  蜂鸣器使能桩（空实现）
 * @param  无
 * @retval 无
 */
void Beep_Enable(void) { }
/**
 * @brief  蜂鸣器禁用桩（空实现）
 * @param  无
 * @retval 无
 */
void Beep_Disable(void) { }
