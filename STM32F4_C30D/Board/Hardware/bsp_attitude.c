#include <math.h>

#include "bsp_attitude.h"

/* Mahony 互补滤波参数 */
#define ATTITUDE_KP            2.0f    /* 误差反馈比例，越大收敛越快，也越容易把噪声放大 */
#define ATTITUDE_KI            0.05f   /* 误差积分，用来吃掉残余的陀螺零偏 */
#define ATTITUDE_MAG_WEIGHT    0.5f    /* 磁力计误差权重，给得比加速度计轻一些更稳 */
#define ATTITUDE_MAX_DT        0.10f   /* 单拍 dt 上限，超过说明这一拍被别的任务插队了 */

#define ATTITUDE_DPS2RPS       (3.14159265f / 180.0f)

/* 姿态四元数，s_Q0 是实部 */
static float s_Q0 = 1.0f;
static float s_Q1;
static float s_Q2;
static float s_Q3;

/* PI 误差积分 */
static float s_ExInt;
static float s_EyInt;
static float s_EzInt;

/* 陀螺零偏，单位度每秒 */
static float s_GyroBias[3];

/* 安装角对应的 cos/sin，初始化时算一次，输出欧拉角时用 */
static float s_MountCos = 1.0f;
static float s_MountSin = 0.0f;

/* 校准累加缓冲 */
static float    s_CalibSum[3];
static uint16_t s_CalibCount;

/* 磁力计降频计数 */
static uint8_t s_MagDiv;

/* 无 IMU 时每 2 秒重试一次识别的计数 */
static uint8_t s_RetryDiv;

/* 1-待用磁力计播种 yaw（刚切 9 轴或刚校准完） */
static uint8_t s_SeedYawPending;

static AttitudeAngle_T  s_Angle;
static AttitudeMode_T   s_Mode = ATTITUDE_MODE_6AXIS;
static AttitudeStatus_T s_Status = ATTITUDE_STATUS_NO_IMU;
static uint8_t          s_MagUsable;
static uint64_t         s_LastTickUs;

/* ---------------- 内部函数声明 ---------------- */

static void  Attitude_QuatNormalize(void);
static void  Attitude_QuatToEuler(void);
static void  Attitude_CalibStep(const ImuData_T *imu);
static void  Attitude_MahonyUpdate(const ImuData_T *imu, const ImuMagData_T *mag,
                                   uint8_t useMag, float dt);
static void  Attitude_SeedYaw(const ImuMagData_T *mag);
static uint8_t Attitude_TryStart(void);

/**
  * @brief  四元数归一化
  * @param  无
  * @retval 无
  * @note  一阶积分每拍都会让模长慢慢偏离 1，不归一化的话姿态会越算越歪。
  *        模长小到接近 0 时直接退回单位四元数，避免除零。
  */
static void Attitude_QuatNormalize(void)
{
    float norm = sqrtf((s_Q0 * s_Q0) + (s_Q1 * s_Q1) + (s_Q2 * s_Q2) + (s_Q3 * s_Q3));

    if (norm < 1e-6f)
    {
        s_Q0 = 1.0f;
        s_Q1 = 0.0f;
        s_Q2 = 0.0f;
        s_Q3 = 0.0f;
        return;
    }

    norm = 1.0f / norm;
    s_Q0 *= norm;
    s_Q1 *= norm;
    s_Q2 *= norm;
    s_Q3 *= norm;
}

/**
  * @brief  四元数转欧拉角（ZYX 顺序），结果写入 s_Angle
  * @param  无
  * @retval 无
  * @note  roll/pitch 用 atan2/asin 取，pitch 的 asin 入参先限幅到正负 1，
  *        否则浮点误差会让 asinf 返回 NaN。
  *        输出前先绕 z 轴合成安装角，把 IMU 的机体坐标系转成车体坐标系，
  *        这样三个角都是在「车头朝前、左正、上正」这套轴下的。
  */
static void Attitude_QuatToEuler(void)
{
    float sinPitch;
    float roll;
    float pitch;
    float yaw;
    float q0;
    float q1;
    float q2;
    float q3;

    /* q_out = q_est 乘以 q_mount，q_mount 是绕 z 轴转安装角的四元数。
       估计器内部照旧按 IMU 自己的轴工作，只在输出时换成车头朝向。 */
    q0 = (s_Q0 * s_MountCos) - (s_Q3 * s_MountSin);
    q1 = (s_Q1 * s_MountCos) + (s_Q2 * s_MountSin);
    q2 = (s_Q2 * s_MountCos) - (s_Q1 * s_MountSin);
    q3 = (s_Q3 * s_MountCos) + (s_Q0 * s_MountSin);

    roll = atan2f(2.0f * ((q0 * q1) + (q2 * q3)),
                  1.0f - 2.0f * ((q1 * q1) + (q2 * q2)));

    sinPitch = 2.0f * ((q0 * q2) - (q3 * q1));
    if (sinPitch > 1.0f)
    {
        sinPitch = 1.0f;
    }
    else if (sinPitch < -1.0f)
    {
        sinPitch = -1.0f;
    }
    pitch = asinf(sinPitch);

    yaw = atan2f(2.0f * ((q0 * q3) + (q1 * q2)),
                 1.0f - 2.0f * ((q2 * q2) + (q3 * q3)));

    s_Angle.roll  = roll / ATTITUDE_DPS2RPS;
    s_Angle.pitch = pitch / ATTITUDE_DPS2RPS;
    s_Angle.yaw   = yaw / ATTITUDE_DPS2RPS;
}

/**
  * @brief  上电静止校准：累加陀螺求零偏
  * @param  imu 最近一帧 IMU 数据
  * @retval 无
  * @note  校准期间只要检测到明显角速度（车被推动、有人碰桌子），
  *        本次累加全部作废重新开始，避免把运动当成零偏。
  */
static void Attitude_CalibStep(const ImuData_T *imu)
{
    if ((fabsf(imu->gyroX) > ATTITUDE_CALIB_MAX_DPS) ||
        (fabsf(imu->gyroY) > ATTITUDE_CALIB_MAX_DPS) ||
        (fabsf(imu->gyroZ) > ATTITUDE_CALIB_MAX_DPS))
    {
        s_CalibSum[0] = 0.0f;
        s_CalibSum[1] = 0.0f;
        s_CalibSum[2] = 0.0f;
        s_CalibCount  = 0U;
        return;
    }

    s_CalibSum[0] += imu->gyroX;
    s_CalibSum[1] += imu->gyroY;
    s_CalibSum[2] += imu->gyroZ;
    s_CalibCount++;

    if (s_CalibCount >= ATTITUDE_CALIB_SAMPLES)
    {
        s_GyroBias[0] = s_CalibSum[0] / (float)s_CalibCount;
        s_GyroBias[1] = s_CalibSum[1] / (float)s_CalibCount;
        s_GyroBias[2] = s_CalibSum[2] / (float)s_CalibCount;

        /* 校准完成后姿态解算从零开始，走一个单位四元数 */
        s_Q0    = 1.0f;
        s_Q1    = 0.0f;
        s_Q2    = 0.0f;
        s_Q3    = 0.0f;
        s_ExInt = 0.0f;
        s_EyInt = 0.0f;
        s_EzInt = 0.0f;

        /* 9 轴模式下校准一结束就把 yaw 交给磁力计，别让 PI 从零慢慢纠 */
        if (s_Mode == ATTITUDE_MODE_9AXIS)
        {
            s_SeedYawPending = 1U;
        }

        s_Status = ATTITUDE_STATUS_RUNNING;
    }
}

/**
  * @brief  Mahony 互补滤波一拍
  * @param  imu 加速度与角速度
  * @param  mag 磁力计数据，6 轴模式下可为空
  * @param  useMag 1-启用磁力计修正
  * @param  dt 距上一拍的间隔，单位秒
  * @retval 无
  * @note  加速度提供重力方向、磁力计提供水平指向，两者与当前四元数推出的
  *        期望方向做叉积得到误差，再经 PI 反馈回角速度上，最后积分四元数。
  *        注意磁力计那段的 wx/wy/wz 与 x-io MahonyAHRS 完全一致，其中 wy 的
  *        两个括号项符号和直觉相反，但与本文件里 vx/vy/vz 那套约定是配套的，
  *        不要「修正」它，改反了 roll/pitch 会单调发散。
  */
static void Attitude_MahonyUpdate(const ImuData_T *imu, const ImuMagData_T *mag,
                                  uint8_t useMag, float dt)
{
    float gx = (imu->gyroX - s_GyroBias[0]) * ATTITUDE_DPS2RPS;
    float gy = (imu->gyroY - s_GyroBias[1]) * ATTITUDE_DPS2RPS;
    float gz = (imu->gyroZ - s_GyroBias[2]) * ATTITUDE_DPS2RPS;

    float ax = imu->accelX;
    float ay = imu->accelY;
    float az = imu->accelZ;
    float norm;
    float ex = 0.0f;
    float ey = 0.0f;
    float ez = 0.0f;

    /* ---- 加速度计：用重力方向修正俯仰与横滚 ---- */
    norm = sqrtf((ax * ax) + (ay * ay) + (az * az));
    if (norm > 0.1f)
    {
        float vx;
        float vy;
        float vz;

        ax /= norm;
        ay /= norm;
        az /= norm;

        vx = 2.0f * ((s_Q1 * s_Q3) - (s_Q0 * s_Q2));
        vy = 2.0f * ((s_Q0 * s_Q1) + (s_Q2 * s_Q3));
        vz = (s_Q0 * s_Q0) - (s_Q1 * s_Q1) - (s_Q2 * s_Q2) + (s_Q3 * s_Q3);

        ex += (ay * vz) - (az * vy);
        ey += (az * vx) - (ax * vz);
        ez += (ax * vy) - (ay * vx);
    }

    /* ---- 磁力计：用无干扰的水平指向修正航向 ---- */
    if ((useMag != 0U) && (mag != NULL) && (mag->valid != 0U))
    {
        float mx = mag->magX;
        float my = mag->magY;
        float mz = mag->magZ;
        float mnorm = sqrtf((mx * mx) + (my * my) + (mz * mz));

        /* 地磁总场约 25~65 uT，偏离太多说明是干扰，丢掉这一帧 */
        if ((mnorm > (ATTITUDE_MAG_FIELD_UT * 0.4f)) &&
            (mnorm < (ATTITUDE_MAG_FIELD_UT * 2.2f)))
        {
            float hx;
            float hy;
            float bx;
            float bz;
            float wx;
            float wy;
            float wz;

            mx /= mnorm;
            my /= mnorm;
            mz /= mnorm;

            /* 把磁向量转到地理系，只取水平分量作为北向参考 */
            hx = 2.0f * ((mx * (0.5f - (s_Q2 * s_Q2) - (s_Q3 * s_Q3))) +
                         (my * ((s_Q1 * s_Q2) - (s_Q0 * s_Q3))) +
                         (mz * ((s_Q1 * s_Q3) + (s_Q0 * s_Q2))));
            hy = 2.0f * ((mx * ((s_Q1 * s_Q2) + (s_Q0 * s_Q3))) +
                         (my * (0.5f - (s_Q1 * s_Q1) - (s_Q3 * s_Q3))) +
                         (mz * ((s_Q2 * s_Q3) - (s_Q0 * s_Q1))));
            bx = sqrtf((hx * hx) + (hy * hy));
            bz = 2.0f * ((mx * ((s_Q1 * s_Q3) - (s_Q0 * s_Q2))) +
                         (my * ((s_Q2 * s_Q3) + (s_Q0 * s_Q1))) +
                         (mz * (0.5f - (s_Q1 * s_Q1) - (s_Q2 * s_Q2))));

            /* 由北向参考推出「本应在机体系看到的磁场方向」 */
            wx = 2.0f * ((bx * (0.5f - (s_Q2 * s_Q2) - (s_Q3 * s_Q3))) +
                         (bz * ((s_Q1 * s_Q3) - (s_Q0 * s_Q2))));
            wy = 2.0f * ((bx * ((s_Q1 * s_Q2) - (s_Q0 * s_Q3))) +
                         (bz * ((s_Q2 * s_Q3) + (s_Q0 * s_Q1))));
            wz = 2.0f * ((bx * ((s_Q1 * s_Q3) + (s_Q0 * s_Q2))) +
                         (bz * (0.5f - (s_Q1 * s_Q1) - (s_Q2 * s_Q2))));

            ex += ATTITUDE_MAG_WEIGHT * ((my * wz) - (mz * wy));
            ey += ATTITUDE_MAG_WEIGHT * ((mz * wx) - (mx * wz));
            ez += ATTITUDE_MAG_WEIGHT * ((mx * wy) - (my * wx));
        }
    }

    /* ---- PI 反馈：比例项纠姿态，积分项吃掉残余陀螺零偏 ---- */
    if (ATTITUDE_KI > 0.0f)
    {
        s_ExInt += ATTITUDE_KI * ex * dt;
        s_EyInt += ATTITUDE_KI * ey * dt;
        s_EzInt += ATTITUDE_KI * ez * dt;
    }

    gx += (ATTITUDE_KP * ex) + s_ExInt;
    gy += (ATTITUDE_KP * ey) + s_EyInt;
    gz += (ATTITUDE_KP * ez) + s_EzInt;

    /* ---- 一阶积分四元数 ---- */
    {
        float q0 = s_Q0;
        float q1 = s_Q1;
        float q2 = s_Q2;
        float q3 = s_Q3;
        float halfDt = 0.5f * dt;

        s_Q0 += ((-q1 * gx) - (q2 * gy) - (q3 * gz)) * halfDt;
        s_Q1 += ((q0 * gx) + (q2 * gz) - (q3 * gy)) * halfDt;
        s_Q2 += ((q0 * gy) - (q1 * gz) + (q3 * gx)) * halfDt;
        s_Q3 += ((q0 * gz) + (q1 * gy) - (q2 * gx)) * halfDt;
    }

    Attitude_QuatNormalize();
    Attitude_QuatToEuler();
}

/**
  * @brief  保留当前横滚和俯仰，用磁力计重算 yaw 并直接写回四元数
  * @param  mag 磁力计一帧数据
  * @retval 无
  * @note  切换解算模式或校准结束时，6 轴积分出来的 yaw 与真实航向可能差上百度。
  *        地磁有垂直分量，Mahony 用叉积求误差时会把这么大的 yaw 误差串成
  *        俯仰和横滚误差，姿态先被顶偏十几度再慢慢收回。这里一次性对齐，
  *        初始误差接近 0，就没有那段过渡了。
  *        航向用与 Attitude_MahonyUpdate 完全相同的旋转式子算，不引入第二套约定。
  */
static void Attitude_SeedYaw(const ImuMagData_T *mag)
{
    float roll;
    float pitch;
    float sinPitch;
    float cr;
    float sr;
    float cp;
    float sp;
    float cyw;
    float syw;
    float hx;
    float hy;
    float yaw;

    if ((mag == NULL) || (mag->valid == 0U))
    {
        return;
    }

    /* 从当前四元数取横滚与俯仰，取法与 Attitude_QuatToEuler 保持一致 */
    roll = atan2f(2.0f * ((s_Q0 * s_Q1) + (s_Q2 * s_Q3)),
                  1.0f - 2.0f * ((s_Q1 * s_Q1) + (s_Q2 * s_Q2)));

    sinPitch = 2.0f * ((s_Q0 * s_Q2) - (s_Q3 * s_Q1));
    if (sinPitch > 1.0f)
    {
        sinPitch = 1.0f;
    }
    else if (sinPitch < -1.0f)
    {
        sinPitch = -1.0f;
    }
    pitch = asinf(sinPitch);

    cr = cosf(roll * 0.5f);
    sr = sinf(roll * 0.5f);
    cp = cosf(pitch * 0.5f);
    sp = sinf(pitch * 0.5f);

    /* 先把磁向量按 yaw=0 的姿态转到地理系，只取水平两轴 */
    {
        float q0 = cp * cr;
        float q1 = cp * sr;
        float q2 = sp * cr;
        float q3 = -sp * sr;

        hx = (mag->magX * (1.0f - 2.0f * ((q2 * q2) + (q3 * q3)))) +
             (mag->magY * 2.0f * ((q1 * q2) - (q0 * q3))) +
             (mag->magZ * 2.0f * ((q1 * q3) + (q0 * q2)));
        hy = (mag->magX * 2.0f * ((q1 * q2) + (q0 * q3))) +
             (mag->magY * (1.0f - 2.0f * ((q1 * q1) + (q3 * q3)))) +
             (mag->magZ * 2.0f * ((q2 * q3) - (q0 * q1)));
    }

    /* 平衡条件是转到地理系后水平 y 分量为零：sin(psi)*hx + cos(psi)*hy = 0，
       解出 psi = atan2(-hy, hx)。符号不能少，否则种出来的航向和滤波器自己
       收敛到的平衡点差 180 度，反而把姿态推得更偏。 */
    yaw = atan2f(-hy, hx);
    cyw = cosf(yaw * 0.5f);
    syw = sinf(yaw * 0.5f);

    /* 按 ZYX 顺序重新合成四元数，横滚俯仰不变、只换掉 yaw */
    s_Q0 = (cyw * cp * cr) + (syw * sp * sr);
    s_Q1 = (cyw * cp * sr) - (syw * sp * cr);
    s_Q2 = (cyw * sp * cr) + (syw * cp * sr);
    s_Q3 = (syw * cp * cr) - (cyw * sp * sr);

    /* 换姿态会改变误差的含义，积分项必须清掉，否则会带着旧误差继续拧 */
    s_ExInt = 0.0f;
    s_EyInt = 0.0f;
    s_EzInt = 0.0f;

    Attitude_QuatNormalize();
}

/**
  * @brief  确认 IMU 可用并把磁力计准备好
  * @param  无
  * @retval 1-可用，0-仍然识别不到
  * @note  冷启动时 bsp_system 里那次 Imu_Init() 的第一笔 I2C 事务偶发 NACK
  *        （ICM20948 上电时序比 MCU 长），一次失败不足以判定没有 IMU，
  *        这里补几次重试；模块是后插的也能靠这个救回来。
  */
static uint8_t Attitude_TryStart(void)
{
    uint8_t retry;

    for (retry = 0U; retry < 3U; retry++)
    {
        if ((Imu_GetChip() != IMU_CHIP_NONE) && (Imu_GetChip() != IMU_CHIP_UNKNOWN))
        {
            break;
        }

        HAL_Delay(20U);
        (void)Imu_Init();
    }

    if ((Imu_GetChip() == IMU_CHIP_NONE) || (Imu_GetChip() == IMU_CHIP_UNKNOWN))
    {
        return 0U;
    }

    /* ICM20948 才有片内磁力计，先试开一下；失败不影响 6 轴 */
    s_MagUsable = 0U;
    if (Imu_GetChip() == IMU_CHIP_ICM20948)
    {
        s_MagUsable = (Imu_MagInit() == 0) ? 1U : 0U;
    }

    /* 配置成 9 轴但磁力计不可用时退回 6 轴，不留下一个名义 9 轴的状态 */
    if ((s_Mode == ATTITUDE_MODE_9AXIS) && (s_MagUsable == 0U))
    {
        s_Mode = ATTITUDE_MODE_6AXIS;
    }

    return 1U;
}

/**
  * @brief  姿态模块初始化
  * @param  无
  * @retval 无
  * @note  IMU 硬件已在 bsp_system 里初始化过，这里只判断芯片是否可用，
  *        并把磁力计的情况记下来。默认走 6 轴：电机一开磁场就被污染，
  *        9 轴要人工切过去，车停着时才有意义。
  */
void Attitude_Init(void)
{
    float half;

    s_Q0    = 1.0f;
    s_Q1    = 0.0f;
    s_Q2    = 0.0f;
    s_Q3    = 0.0f;
    s_ExInt = 0.0f;
    s_EyInt = 0.0f;
    s_EzInt = 0.0f;

    s_GyroBias[0] = 0.0f;
    s_GyroBias[1] = 0.0f;
    s_GyroBias[2] = 0.0f;

    s_CalibSum[0] = 0.0f;
    s_CalibSum[1] = 0.0f;
    s_CalibSum[2] = 0.0f;
    s_CalibCount  = 0U;

    s_MagDiv         = 0U;
    s_MagUsable      = 0U;
    s_SeedYawPending = 0U;
    s_Mode           = ATTITUDE_MODE_6AXIS;
    s_LastTickUs     = Timer_GetUsTicks();

    s_Angle.roll  = 0.0f;
    s_Angle.pitch = 0.0f;
    s_Angle.yaw   = 0.0f;

    /* 安装角只在初始化时换算一次 */
    half = ATTITUDE_MOUNT_YAW_DEG * ATTITUDE_DPS2RPS * 0.5f;
    s_MountCos = cosf(half);
    s_MountSin = sinf(half);

    if (Attitude_TryStart() == 0U)
    {
        s_Status = ATTITUDE_STATUS_NO_IMU;
        return;
    }

    s_Status = ATTITUDE_STATUS_CALIBRATING;
}

/**
  * @brief  姿态解算任务：读 IMU、校准或解算
  * @param  无
  * @retval 无
  * @note  由普通任务每 20 ms 调用。软件 I2C 读一帧 14 字节约 2 ms，
  *        不能放进中断或硬实时任务里，否则会挤坏电机控制节拍。
  */
void Attitude_Step(void)
{
    const ImuData_T    *imu;
    const ImuMagData_T *mag;
    uint64_t            nowUs;
    float               dt;
    uint8_t             useMag = 0U;

    if (s_Status == ATTITUDE_STATUS_NO_IMU)
    {
        /* 模块可能是后插的：每 2 秒重新识别一次，成功后正常进入校准 */
        s_RetryDiv++;
        if (s_RetryDiv >= 100U)
        {
            s_RetryDiv = 0U;
            if (Attitude_TryStart() != 0U)
            {
                s_CalibSum[0] = 0.0f;
                s_CalibSum[1] = 0.0f;
                s_CalibSum[2] = 0.0f;
                s_CalibCount  = 0U;
                s_LastTickUs  = Timer_GetUsTicks();
                s_Status      = ATTITUDE_STATUS_CALIBRATING;
            }
        }
        return;
    }

    nowUs = Timer_GetUsTicks();
    dt = (float)Timer_GetDiffUs(s_LastTickUs) * 1e-6f;
    s_LastTickUs = nowUs;

    if (Imu_Update() != 0)
    {
        return;
    }

    imu = Imu_GetData();
    if (imu->valid == 0U)
    {
        return;
    }

    if (s_Status == ATTITUDE_STATUS_CALIBRATING)
    {
        Attitude_CalibStep(imu);
        return;
    }

    /* dt 异常（读失败、被长时间占用、时基回绕）时退回标称周期 */
    if ((dt <= 0.0f) || (dt > ATTITUDE_MAX_DT))
    {
        dt = (float)ATTITUDE_TASK_PERIOD_MS * 0.001f;
    }

    /* 磁力计 100 Hz 就够，这里降频到 12.5 Hz，省软件 I2C 的耗时占用。
       标定采集期间例外：每拍都读（50 Hz），否则转两圈也采不到几点；
       同时把磁力计从姿态修正里摘出去，因为这会儿手正把车转来转去，
       磁场方向本身没有意义，喂进滤波器只会把姿态拽乱。 */
    if (s_Mode == ATTITUDE_MODE_9AXIS)
    {
        s_MagDiv++;
        if ((s_MagDiv >= ATTITUDE_MAG_DIV) || (Imu_IsMagCalRunning() != 0U))
        {
            s_MagDiv = 0U;
            (void)Imu_UpdateMag();
        }

        useMag = (Imu_IsMagCalRunning() != 0U) ? 0U : s_MagUsable;
    }

    mag = Imu_GetMag();

    /* 刚切到 9 轴或刚校准完，先把 yaw 用磁力计对齐一次。
       磁力计是降频读的，切过来第一拍 valid 还是 0，这时候必须保留待办标志，
       否则播种窗口只有一拍，错过就再也不会执行了。 */
    if ((s_SeedYawPending != 0U) && (useMag != 0U) &&
        (mag != NULL) && (mag->valid != 0U))
    {
        Attitude_SeedYaw(mag);
        s_SeedYawPending = 0U;
    }

    Attitude_MahonyUpdate(imu, mag, useMag, dt);
}

/**
  * @brief  复位姿态：四元数归零、重新校准
  * @param  无
  * @retval 无
  * @note  换位置重装或发现 yaw 漂太多时用，需要车保持静止。
  *        9 轴模式下校准结束后会用磁力计重新播种 yaw。
  */
void Attitude_Reset(void)
{
    if (s_Status == ATTITUDE_STATUS_NO_IMU)
    {
        return;
    }

    s_Q0    = 1.0f;
    s_Q1    = 0.0f;
    s_Q2    = 0.0f;
    s_Q3    = 0.0f;
    s_ExInt = 0.0f;
    s_EyInt = 0.0f;
    s_EzInt = 0.0f;

    s_CalibSum[0] = 0.0f;
    s_CalibSum[1] = 0.0f;
    s_CalibSum[2] = 0.0f;
    s_CalibCount  = 0U;

    s_Angle.roll  = 0.0f;
    s_Angle.pitch = 0.0f;
    s_Angle.yaw   = 0.0f;

    s_LastTickUs = Timer_GetUsTicks();
    s_Status     = ATTITUDE_STATUS_CALIBRATING;
}

/**
  * @brief  现场探测磁力计并缓存结果
  * @param  无
  * @retval Imu_MagInit() 的返回码：0 成功，-1 通信失败，-2 型号不符，
  *         -3 非 ICM20948，-4 旁路没生效
  * @note  探测过程会软复位 AK09916，磁场会短暂失真，已经稳定下来的 yaw 会被拉偏，
  *        所以只在切换模式时调用一次。把结果存进 s_MagUsable 也一并让
  *        Attitude_SetMode() 不必再探一遍。
  */
int8_t Attitude_ProbeMag(void)
{
    int8_t rc = Imu_MagInit();

    s_MagUsable = (rc == 0) ? 1U : 0U;
    return rc;
}

/**
  * @brief  设置解算模式
  * @param  mode ATTITUDE_MODE_6AXIS 或 ATTITUDE_MODE_9AXIS
  * @retval 无
  * @note  切到 9 轴时先现场探测磁力计，探测失败则保持 6 轴不变，
  *        调用方用 Attitude_GetMode() 确认实际生效的模式。
  */
void Attitude_SetMode(AttitudeMode_T mode)
{
    if (mode == ATTITUDE_MODE_9AXIS)
    {
        if (s_MagUsable == 0U)
        {
            s_MagUsable = (Imu_MagInit() == 0) ? 1U : 0U;
        }

        if (s_MagUsable == 0U)
        {
            return;
        }
    }

    if ((mode == ATTITUDE_MODE_9AXIS) && (s_Mode != ATTITUDE_MODE_9AXIS))
    {
        s_SeedYawPending = 1U;
    }

    s_Mode = mode;
}

/**
  * @brief  查询当前解算模式
  * @param  无
  * @retval 实际生效的模式
  */
AttitudeMode_T Attitude_GetMode(void)
{
    return s_Mode;
}

/**
  * @brief  按名字设置解算模式
  * @param  name "6" 或 "9"，首字符匹配即可，也接受 6axis/9axis
  * @retval 1-已切换，0-名字不识别或磁力计不可用
  */
uint8_t Attitude_SetModeByName(const char *name)
{
    if ((name == NULL) || (name[0] == '\0'))
    {
        return 0U;
    }

    if (name[0] == '6')
    {
        s_Mode = ATTITUDE_MODE_6AXIS;
        return 1U;
    }

    if (name[0] == '9')
    {
        Attitude_SetMode(ATTITUDE_MODE_9AXIS);
        return (uint8_t)((s_Mode == ATTITUDE_MODE_9AXIS) ? 1U : 0U);
    }

    return 0U;
}

/**
  * @brief  取最新欧拉角
  * @param  无
  * @retval 角度结构体指针（只读），单位度
  */
const AttitudeAngle_T *Attitude_GetAngle(void)
{
    return &s_Angle;
}

/**
  * @brief  查询运行状态
  * @param  无
  * @retval 状态枚举
  */
AttitudeStatus_T Attitude_GetStatus(void)
{
    return s_Status;
}

/**
  * @brief  查询磁力计是否可用
  * @param  无
  * @retval 1-可用，0-不可用
  */
uint8_t Attitude_IsMagUsable(void)
{
    return s_MagUsable;
}

/**
  * @brief  查询静止校准进度
  * @param  无
  * @retval 0.0~1.0
  */
float Attitude_GetCalibProgress(void)
{
    if (s_Status == ATTITUDE_STATUS_RUNNING)
    {
        return 1.0f;
    }

    if (s_Status == ATTITUDE_STATUS_NO_IMU)
    {
        return 0.0f;
    }

    return (float)s_CalibCount / (float)ATTITUDE_CALIB_SAMPLES;
}

/**
  * @brief  取陀螺零偏
  * @param  axis 0-X 1-Y 2-Z
  * @retval 零偏，单位度每秒；axis 越界返回 0
  */
float Attitude_GetGyroBias(uint8_t axis)
{
    if (axis >= 3U)
    {
        return 0.0f;
    }

    return s_GyroBias[axis];
}
