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

void Param_Init(void)  { }
void Param_Apply(void) { }
void Param_ResetDefaults(void) { }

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

Param_T *Param_Working(void)  { return &s_Param; }
uint8_t  Param_Save(void)     { return 0U; }
uint8_t  Param_Load(void)     { return 0U; }
uint8_t  Param_IsStored(void) { return 1U; }

uint32_t Param_Crc32(const uint8_t *data, uint32_t length)
{
    (void)data; (void)length;
    return 0U;
}

/* ------------------------------------------------------------------ */
/* 姿态                                                                */
/* ------------------------------------------------------------------ */

void Attitude_Reset(void) { }

AttitudeMode_T Attitude_GetMode(void)          { return (AttitudeMode_T)0; }  /* 6 轴 */
/* 注意：枚举里 ATTITUDE_STATUS_NO_IMU = 0，写 (AttitudeStatus_T)0 会变成
 * "IMU 不可用"，主页姿态行显示 R=-- P=-- Y=--。必须显式给 RUNNING。 */
AttitudeStatus_T Attitude_GetStatus(void)      { return ATTITUDE_STATUS_RUNNING; }
int8_t   Attitude_ProbeMag(void)               { return 0; }
uint8_t  Attitude_IsMagUsable(void)            { return 0U; }
float    Attitude_GetCalibProgress(void)       { return 0.0f; }
uint16_t Attitude_GetSeedCount(void)           { return 0U; }

float Attitude_GetGyroBias(uint8_t axis)
{
    /* 0=X 1=Y 2=Z，给接近零的偏置，检查符号位与小数位 */
    return (axis == 0U) ? 0.012f : ((axis == 1U) ? -0.021f : 0.003f);
}

/* 固件返回指向内部静态结构的 const 指针 */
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

uint8_t Chassis_IsCalibrating(void) { return 0U; }
uint8_t Chassis_IsCalibrated(void)  { return 1U; }
uint8_t Chassis_IsActive(void)      { return 1U; }

uint8_t Chassis_CalibStart(uint8_t reportCom) { (void)reportCom; return 1U; }
void    Chassis_CalibAbort(void) { }
void    Chassis_Stop(void)       { }

float Chassis_GetCountsPerMeter(void) { return 5841.9f; }

ChassisSource_T Chassis_GetSource(void)         { return (ChassisSource_T)0; }
uint32_t        Chassis_GetHostTimeoutCount(void) { return 0U; }
uint32_t        Chassis_GetHostGuardMs(void)      { return 700U; }
uint32_t        Chassis_GetHostSilenceMs(void)    { return 0U; }

/* ------------------------------------------------------------------ */
/* 电池 / 超声波                                                       */
/* ------------------------------------------------------------------ */

float Battery_GetVoltage(void) { return 11.51f; }
uint16_t Battery_GetAdc(uint32_t channel)
{
    (void)channel;
    return 1323U;      /* 与 11.5 V 对应的典型原始值 */
}

uint16_t Battery_GetVddaMv(void) { return 3241U; }

float Ultrasonic_GetDistanceCm(UltrasonicId_T id)
{
    return (id == ULTRASONIC_FRONT) ? 25.4f : 183.2f;
}

uint8_t Ultrasonic_IsMeasuring(UltrasonicId_T id) { (void)id; return 0U; }

/* ------------------------------------------------------------------ */
/* 安全                                                                */
/* ------------------------------------------------------------------ */

uint8_t  Safety_IsEstopped(void)          { return 0U; }
uint8_t  Safety_IsMotorEnabled(void)      { return 1U; }
uint32_t Safety_GetEstopTripCount(void)   { return 0U; }
uint32_t Safety_GetEnableSwitchCount(void) { return 3U; }
uint8_t  Safety_GetEnableLevel(void)      { return 1U; }
uint16_t Safety_GetEstopHoldMs(void)      { return 0U; }
uint16_t Safety_GetEstopHoldTargetMs(void) { return 1500U; }

/* ------------------------------------------------------------------ */
/* 舵机与机械臂                                                        */
/* ------------------------------------------------------------------ */

void Servo_StopAll(void) { }
void Servo_SetGripper(uint8_t percent, uint16_t timeMs) { (void)percent; (void)timeMs; }
void Servo_SetAngle(ServoJoint_T joint, float angle, uint16_t timeMs)
{
    (void)joint; (void)angle; (void)timeMs;
}

void Arm_Home(void) { }

void Arm_GetPose(float *xMm, float *zMm, float *alphaDeg)
{
    if (xMm      != NULL) *xMm      = 160.0f;
    if (zMm      != NULL) *zMm      = 200.0f;
    if (alphaDeg != NULL) *alphaDeg =  15.0f;
}

void Arm_GetAngles(float *s2, float *s3, float *s4)
{
    /* s4 是腕角（爪子旋转），文档的 ui-fig3 用的是 +30 度，
     * 这里保持同一组数值，导出的图与文档描述才对得上。 */
    if (s2 != NULL) *s2 =  30.9f;
    if (s3 != NULL) *s3 =  63.3f;
    if (s4 != NULL) *s4 =  30.0f;
}

/* 爪子旋转页直接读这个（腕关节角度），单位度 */
float Arm_GetWrist(void) { return 30.0f; }

ArmStatus_T Arm_MoveTo(float xMm, float zMm)
{
    (void)xMm; (void)zMm;
    return ARM_OK;
}

ArmStatus_T Arm_Check(float xMm, float zMm, float *alphaDeg)
{
    (void)xMm; (void)zMm;
    if (alphaDeg != NULL) *alphaDeg = 15.0f;
    return ARM_OK;
}

ArmStatus_T Arm_SetWrist(float angleDeg) { (void)angleDeg; return ARM_OK; }
void        Arm_SetGripper(uint8_t percent) { (void)percent; }
uint8_t     Arm_GetGripper(void) { return 60U; }

const char *Arm_StatusText(ArmStatus_T status) { (void)status; return "OK"; }

/* ------------------------------------------------------------------ */
/* 手柄 / 遥控                                                         */
/* ------------------------------------------------------------------ */

uint8_t Gamepad_GetState(GamepadState_T *state)
{
    if (state != NULL) memset(state, 0, sizeof(*state));
    return 0U;      /* 0 = 无数据，界面显示"未连接" */
}

void Gamepad_GetStats(GamepadStats_T *stats)
{
    if (stats != NULL) memset(stats, 0, sizeof(*stats));
}

uint8_t Gamepad_IsLinkAlive(void) { return 0U; }

void AppPad_Disable(void) { }
AppPadMode_T AppPad_GetMode(void) { return (AppPadMode_T)0; }

/* ------------------------------------------------------------------ */
/* 网络链路                                                            */
/* ------------------------------------------------------------------ */

const char *NetLink_GetIp(void)  { return "192.168.1.50"; }
uint8_t NetLink_HasRssi(void)        { return 1U; }
uint8_t NetLink_GetRssiLevel(void)   { return 3U; }   /* 0~4，3 格 */
uint8_t NetLink_GetRssiPercent(void) { return 62U; }  /* -65 dBm 附近 */
int16_t NetLink_GetRssi(void)        { return -65; }

/* ------------------------------------------------------------------ */
/* 蜂鸣器                                                              */
/* ------------------------------------------------------------------ */

void Beep_Play(uint32_t onMs, uint32_t offMs, uint32_t cycles)
{
    (void)onMs; (void)offMs; (void)cycles;
}

void Beep_Enable(void) { }
void Beep_Disable(void) { }
