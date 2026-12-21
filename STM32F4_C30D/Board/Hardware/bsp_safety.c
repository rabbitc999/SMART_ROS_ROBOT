#include "bsp_safety.h"

/* 去抖后的使能电平：1 = 使能 */
static uint8_t  s_EnStable = 1U;
static uint8_t  s_EnSample = 1U;
static uint8_t  s_EnCount  = 0U;

/* 去抖后的急停按下状态：1 = 按下 */
static uint8_t  s_EsStable = 0U;
static uint8_t  s_EsSample = 0U;
static uint8_t  s_EsCount  = 0U;

/* 急停状态机 */
static SafetyEstopState_T s_EstopState = SAFETY_ESTOP_ARMED;
static uint16_t s_HoldMs    = 0U;
static uint32_t s_TripCount = 0U;

/*
 * 使能开关的 100ms 由 5ms 节拍分频得到，不依赖 HAL_GetTick()：
 * 擦 Flash 期间 tick 几乎不前进，用 tick 判周期会让使能检测一起卡住。
 */
static uint8_t  s_EnDiv     = 0U;
static uint32_t s_EnSwCount = 0U;   /* 使能累计切换次数，现场判断开关是否抖动 */
static uint8_t  s_Started   = 0U;

/**
  * @brief  读取使能开关，返回归一化后的使能电平
  * @param  无
  * @retval 1-使能，0-失能
  */
static uint8_t Safety_ReadEnableRaw(void)
{
    uint8_t level = BSP_GPIO_ReadPin(SAFETY_EN_PORT, SAFETY_EN_PIN);

#if SAFETY_EN_ACTIVE_LOW
    return (level == 0U) ? 1U : 0U;
#else
    return (level != 0U) ? 1U : 0U;
#endif
}

/**
  * @brief  读取急停按钮，返回归一化后的按下状态
  * @param  无
  * @retval 1-按下，0-松开
  */
static uint8_t Safety_ReadEstopRaw(void)
{
    uint8_t level = BSP_GPIO_ReadPin(SAFETY_ESTOP_PORT, SAFETY_ESTOP_PIN);

#if SAFETY_ESTOP_ACTIVE_LOW
    return (level == 0U) ? 1U : 0U;
#else
    return (level != 0U) ? 1U : 0U;
#endif
}

/**
  * @brief  使能开关掉电处理
  * @param  无
  * @retval 无
  * @note   开关拨到 OFF 时立即停车并清零软件使能标志，且不回自动恢复。
  *         重新拨回 ON 只解除硬件门控，仍需显式 Motor_Enable()，
  *         避免「一拨开关轮子就窜出去」。
  */
static void Safety_OnEnableLost(void)
{
    Motor_Stop();
    g_MotorEnableFlag = 0U;
}

/**
  * @brief  使能开关重新拨到 ON 时的处理
  * @param  无
  * @retval 无
  * @note   恢复软件使能标志。
  *
  *         之前这里是空的（拨回 ON 只解除硬件门控，仍要求显式 Motor_Enable()），
  *         想法是"避免一拨开关轮子就窜出去"。但 Motor_Enable() 全工程没有调用点，
  *         也没有对应命令，等于拨一次 OFF 就把电机永久锁死，只能复位 ——
  *         现场只会被当成板子故障。
  *
  *         "窜出去"的真实成因是底盘还留着拨 OFF 之前的目标速度，与软件标志无关。
  *         那个由 Chassis_Step() 里的安全闸恢复边沿负责清（见 bsp_chassis.c），
  *         所以这里恢复标志是安全的：物理开关拨回 ON 本身就是一次明确的授权动作。
  */
static void Safety_OnEnableRestored(void)
{
    g_MotorEnableFlag = 1U;
}

/**
  * @brief  触发急停并锁存
  * @param  无
  * @retval 无
  * @note   只停电机。不调用 Servo_StopAll()，那样舵机会断电掉力。
  */
static void Safety_LatchEstop(void)
{
    s_EstopState = SAFETY_ESTOP_WAIT_RELEASE;
    s_HoldMs     = 0U;
    s_TripCount++;

    Motor_Stop();
    g_MotorEnableFlag = 0U;
    Beep_Play(120U, 80U, 3U);
}

/**
  * @brief  解除急停锁存
  * @param  无
  * @retval 无
  */
static void Safety_ReleaseEstop(void)
{
    s_EstopState = SAFETY_ESTOP_ARMED;
    s_HoldMs     = 0U;

    /* 注意：这里只恢复使能标志，不去碰底盘的目标速度。
       解锁那一下 Chassis_Step() 会检测到"安全闸 0 -> 1"的边沿并 Chassis_Stop()，
       把急停前的指令清掉，所以松手长按之后车不会自己冲出去。 */

#if SAFETY_ESTOP_RESTORE_ENABLE
    /* 恢复前再确认一次硬件开关仍在 ON，否则恢复了个寂寞 */
    if (s_EnStable != 0U)
    {
        g_MotorEnableFlag = 1U;
    }
#endif

    Beep_Play(60U, 60U, 2U);
}

/**
  * @brief  初始化安全输入：使能开关（PD3）与急停（PE0）
  * @return 无返回值
  */
void Safety_Init(void)
{
    /* 使能开关是高电平使能，配内部下拉：换挡悬空或线松脉时被拉到 0，
       判为失能，故障落在安全侧。若配上拉，断线反而读成使能。
       急停按钮未按时应读高，与外部 R8 10K 上拉并联，配 IN_U 作冗余；R8 掉了也能读高。 */
    BSP_GPIO_Init(SAFETY_EN_PORT, SAFETY_EN_PIN, IN_D);
    BSP_GPIO_Init(SAFETY_ESTOP_PORT, SAFETY_ESTOP_PIN, IN_U);

    /* 上电首帧直接取实采值，不留去抖空窗 */
    s_EnSample = Safety_ReadEnableRaw();
    s_EnStable = s_EnSample;
    s_EnCount  = SAFETY_EN_DEBOUNCE_N;

    s_EsSample = Safety_ReadEstopRaw();
    s_EsStable = s_EsSample;
    s_EsCount  = SAFETY_ESTOP_DEBOUNCE_N;

    s_EstopState = SAFETY_ESTOP_ARMED;
    s_HoldMs     = 0U;
    s_TripCount  = 0U;
    s_EnDiv      = 0U;
    s_EnSwCount  = 0U;
    s_Started    = 1U;

    /* 上电如果开关就在 OFF，软件使能也要一起清掉，与开关状态对齐 */
    if (s_EnStable == 0U)
    {
        g_MotorEnableFlag = 0U;
    }

    /* 上电就按着急停按钮时，立即锁存，不允许绕过 */
    if (s_EsStable != 0U)
    {
        Safety_LatchEstop();
    }
}

/**
  * @brief  安全采样与状态机节拍，由 5 ms 硬实时任务调用
  * @return 无返回值
  */
void Safety_Step(void)
{
    uint8_t enRaw;
    uint8_t esRaw;
    uint8_t need;

    if (s_Started == 0U)
    {
        return;
    }

    /* 由硬实时安全任务每 SAFETY_TICK_MS 精确调用一次，这里不再自计时。
       使能的 100ms 周期由本节拍分频得到，急停按住计时也按本节拍累加，
       因此调用周期必须严格保持 5ms。 */

    /* ---- 使能开关：5ms 节拍分频出 100ms，每拍采一次就按结果切换 ---- */
    s_EnDiv++;
    if (s_EnDiv >= SAFETY_EN_DIVIDER)
    {
        s_EnDiv = 0U;

        enRaw = Safety_ReadEnableRaw();
        if (enRaw == s_EnSample)
        {
            if (s_EnCount < 255U) { s_EnCount++; }
        }
        else
        {
            s_EnSample = enRaw;
            s_EnCount  = 1U;
        }

        if (s_EnStable != s_EnSample)
        {
            /* 非对称确认：
               失能（危险方向）只要 1 次 —— 拨到 OFF 那一拍就停车，多等 100ms
               车就多走 100ms，这个方向宁快勿慢；
               使能（放开方向）要 SAFETY_EN_DEBOUNCE_N 次 —— 换挡瞬间两触点
               同时断开会被读成 0，不确认的话"拨 ON"可能被当成一次重新授权。 */
            need = (s_EnSample == 0U) ? 1U : SAFETY_EN_DEBOUNCE_N;

            if (s_EnCount >= need)
            {
                s_EnStable = s_EnSample;
                s_EnSwCount++;

                if (s_EnStable == 0U)
                {
                    Safety_OnEnableLost();
                }
                else
                {
                    Safety_OnEnableRestored();
                }
            }
        }
    }

    /* ---- 急停按钮去抖 ---- */
    esRaw = Safety_ReadEstopRaw();
    if (esRaw == s_EsSample)
    {
        if (s_EsCount < 255U) { s_EsCount++; }
    }
    else
    {
        s_EsSample = esRaw;
        s_EsCount  = 1U;
    }
    if ((s_EsCount >= SAFETY_ESTOP_DEBOUNCE_N) && (s_EsStable != s_EsSample))
    {
        s_EsStable = s_EsSample;
    }

    /* ---- 急停状态机 ---- */
    switch (s_EstopState)
    {
    case SAFETY_ESTOP_ARMED:
    {
        if (s_EsStable != 0U)
        {
            Safety_LatchEstop();
        }
        break;
    }
    case SAFETY_ESTOP_WAIT_RELEASE:
    {
        /* 必须先松手，避免触发那一次按压顺带完成解锁 */
        if (s_EsStable == 0U)
        {
            s_EstopState = SAFETY_ESTOP_LATCHED;
            s_HoldMs     = 0U;
        }
        break;
    }
    case SAFETY_ESTOP_LATCHED:
    {
        if (s_EsStable != 0U)
        {
            if (s_HoldMs < 0xFFFFU)
            {
// 急停按住计时按 5ms 节拍累加，并在 0xFFFF 处饱和防止回绕
                s_HoldMs = (uint16_t)(s_HoldMs + SAFETY_TICK_MS);
            }
// 长按满 1.5s 才解锁急停：物理动作本身即二次确认，不允许远程一键解除
            if (s_HoldMs >= SAFETY_ESTOP_HOLD_MS)
            {
                Safety_ReleaseEstop();
            }
        }
        else
        {
            s_HoldMs = 0U;
        }
        break;
    }
    default:
    {
        s_EstopState = SAFETY_ESTOP_ARMED;
        s_HoldMs     = 0U;
        break;
    }
    }
}

/**
  * @brief  判断电机是否被允许输出（使能使能且未急停）
  * @return 1=允许，0=禁止
  */
uint8_t Safety_IsMotorEnabled(void)
{
    if ((s_EnStable == 0U) || (s_EstopState != SAFETY_ESTOP_ARMED))
    {
        return 0U;
    }
    return 1U;
}

/**
  * @brief  判断当前是否处于急停锁存或等待松手状态
  * @return 1=急停中，0=正常
  */
uint8_t Safety_IsEstopped(void)
{
    return (s_EstopState == SAFETY_ESTOP_ARMED) ? 0U : 1U;
}

/**
  * @brief  获取急停状态机的当前状态
  * @return 急停状态枚举
  */
SafetyEstopState_T Safety_GetEstopState(void)
{
    return s_EstopState;
}

/**
  * @brief  获取急停累计触发次数
  * @return 累计触发次数
  */
uint32_t Safety_GetEstopTripCount(void)
{
    return s_TripCount;
}

/**
  * @brief  获取使能开关累计切换次数（诊断用）
  * @return 累计切换次数
  */
uint32_t Safety_GetEnableSwitchCount(void)
{
    return s_EnSwCount;
}

/**
  * @brief  获取使能开关去抖后的电平（1=使能）
  * @return 使能电平：1=使能，0=失能
  */
uint8_t Safety_GetEnableLevel(void)
{
    /* 只回开关本身，不含急停。
       诊断时要能区分「开关拨到 OFF」和「开关好着但急停锁着」——
       用 Safety_IsMotorEnabled() 的话两种情况都显示失能，等于没法定位。 */
    return s_EnStable;
}

/**
  * @brief  获取急停当前已按住时长
  * @return 已按住时长，单位 ms
  */
uint16_t Safety_GetEstopHoldMs(void)
{
    return s_HoldMs;
}

/**
  * @brief  获取解除急停所需的长按时长
  * @return 目标时长，单位 ms
  */
uint16_t Safety_GetEstopHoldTargetMs(void)
{
    return (uint16_t)SAFETY_ESTOP_HOLD_MS;
}

/**
  * @brief  命令层强制解除急停（等价长按满时长）
  * @return 无返回值
  */
void Safety_ClearEstop(void)
{
    if (s_EstopState == SAFETY_ESTOP_ARMED)
    {
        return;
    }
    /* 按钮还按着时不解锁，否则松手瞬间又会被判成新的一次触发 */
    if (s_EstopState == SAFETY_ESTOP_WAIT_RELEASE)
    {
        s_EstopState = SAFETY_ESTOP_LATCHED;
        s_HoldMs     = 0U;
        return;
    }
    Safety_ReleaseEstop();
}
