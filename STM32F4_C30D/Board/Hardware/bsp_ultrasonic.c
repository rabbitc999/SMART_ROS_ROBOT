#include "bsp_ultrasonic.h"
#include "bsp_periph.h"

/**
  * @brief  单路超声波的测量状态
  * @note   IDLE 表示尚未测量；WAIT_ECHO 表示已发触发脉冲、等待回波结束；
  *         DONE 表示本次测量成功并已写入缓存；TIMEOUT 表示等待超时、无有效回波
  */
typedef enum __UltrasonicState_T
{
    US_STATE_IDLE = 0,
    US_STATE_WAIT_ECHO,
    US_STATE_DONE,
    US_STATE_TIMEOUT
} UltrasonicState_T;

/**
  * @brief  超声波 GPIO 配置表
  * @note   每一项对应一个 UltrasonicId_T 枚举值，索引顺序与枚举定义保持一致
  */
typedef struct __UltrasonicGpioConfig_T
{
    GPIO_TypeDef *trigPort; /* TRIG 引脚端口 */
    uint16_t trigPin;       /* TRIG 引脚号 */
    GPIO_TypeDef *echoPort; /* ECHO 引脚端口 */
    uint16_t echoPin;       /* ECHO 引脚号，同时用作 EXTI 挂起位掩码 */
} UltrasonicGpioConfig_T;

/* 两路超声波的引脚配置表，前后顺序与 BSP 层修正后的实物一致 */
static const UltrasonicGpioConfig_T s_UltrasonicGpioConfig[ULTRASONIC_COUNT] = {
    /* 前超声波（车头）：TRIG=PC10，ECHO=PD15 */
    { ULTRASONIC_FRONT_TRIG_GPIO_PORT, ULTRASONIC_FRONT_TRIG_GPIO_PIN,
      ULTRASONIC_FRONT_ECHO_GPIO_PORT, ULTRASONIC_FRONT_ECHO_GPIO_PIN },
    /* 后超声波（车尾）：TRIG=PC11，ECHO=PA7 */
    { ULTRASONIC_BACK_TRIG_GPIO_PORT, ULTRASONIC_BACK_TRIG_GPIO_PIN,
      ULTRASONIC_BACK_ECHO_GPIO_PORT, ULTRASONIC_BACK_ECHO_GPIO_PIN }
};

/* TIM6 句柄，仅作 1MHz 自由运行时基，不开启更新中断 */
static TIM_HandleTypeDef s_UltrasonicTimHandle;

/* 模块初始化完成标志，未初始化时所有接口直接返回，避免访问未配置的外设 */
static uint8_t s_UltrasonicInitFlag = 0U;

/* 每路测量状态与结果缓存，均在中断/主循环之间共享，故使用 volatile */
static volatile uint8_t s_EchoRising[ULTRASONIC_COUNT];  /* 已捕获上升沿，等待下降沿 */
static volatile uint32_t s_RiseCnt[ULTRASONIC_COUNT];    /* 上升沿时刻的 TIM6 计数值 */
static volatile uint32_t s_EchoUs[ULTRASONIC_COUNT];     /* 最近一次回波高电平宽度（us，未滤波） */
static volatile uint8_t s_MeasureState[ULTRASONIC_COUNT]; /* 当前测量状态 UltrasonicState_T */
static volatile uint32_t s_TriggerTick[ULTRASONIC_COUNT]; /* 触发时刻（ms），用于超时判断 */
static volatile uint32_t s_OkCount[ULTRASONIC_COUNT];     /* 成功测量次数，供调试观察 */
static volatile uint32_t s_TimeoutCount[ULTRASONIC_COUNT]; /* 超时次数，供调试观察 */

/* 3 次中值滤波窗口：每路保存最近 3 次有效回波宽度，[0] 最旧、[count-1] 最新 */
static volatile uint32_t s_EchoUsHistory[ULTRASONIC_COUNT][ULTRASONIC_MEDIAN_WINDOW];
static volatile uint8_t s_EchoHistoryCount[ULTRASONIC_COUNT];

/* 自动轮询开关与轮询游标 */
static uint8_t s_AutoPoll = 1U;
static uint8_t s_PollIndex = 0U;
static uint32_t s_LastPollTick = 0U;

/**
  * @brief  三点取中值
  * @param  a 样本 1
  * @param  b 样本 2
  * @param  c 样本 3
  * @retval 三者中位数
  * @note   三次比较交换实现，无分支跳转表，便于在中断内联调用
  */
static uint32_t Ultrasonic_Median3(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t tmp;

    if (a > b)
    {
        tmp = a;
        a = b;
        b = tmp;
    }
    if (b > c)
    {
        tmp = b;
        b = c;
        c = tmp;
    }
    if (a > b)
    {
        tmp = a;
        a = b;
        b = tmp;
    }

    return b;
}

/**
  * @brief  把一次有效测量写入中值滤波窗口
  * @param  id 超声波模块编号，调用方已保证合法
  * @param  echoUs 本次回波宽度（us）
  * @retval 无
  * @note   窗口未满时顺序追加；已满时整体左移一位、丢弃最旧样本。
  *         该函数会在 EXTI 中断中被调用，只做几次赋值，执行时间极短
  */
static void Ultrasonic_PushHistory(uint8_t id, uint32_t echoUs)
{
    uint8_t count = s_EchoHistoryCount[id];
    uint8_t i;

    if (count < ULTRASONIC_MEDIAN_WINDOW)
    {
        s_EchoUsHistory[id][count] = echoUs;
        s_EchoHistoryCount[id] = (uint8_t)(count + 1U);
        return;
    }

    /* 窗口已满：整体左移，最旧样本被移出 */
    for (i = 0U; i < (ULTRASONIC_MEDIAN_WINDOW - 1U); i++)
    {
        s_EchoUsHistory[id][i] = s_EchoUsHistory[id][i + 1U];
    }
    s_EchoUsHistory[id][ULTRASONIC_MEDIAN_WINDOW - 1U] = echoUs;
}

/**
  * @brief  取中值滤波后的回波宽度
  * @param  id 超声波模块编号，调用方已保证合法
  * @retval 最近 3 次有效测量的中位数；无样本返回 0，样本不足 3 个时返回最新值
  * @note   样本不足时直接返回最新值，避免上电初期输出 0 或做无意义的插值；
  *         中值滤波可抑制单次多径/干扰造成的跳变，又不会像均值那样被极值拖偏
  */
static uint32_t Ultrasonic_GetFilteredUs(uint8_t id)
{
    uint8_t count = s_EchoHistoryCount[id];

    if (count == 0U)
    {
        return 0U;
    }

    if (count < ULTRASONIC_MEDIAN_WINDOW)
    {
        return s_EchoUsHistory[id][count - 1U];
    }

    return Ultrasonic_Median3(s_EchoUsHistory[id][0],
                              s_EchoUsHistory[id][1],
                              s_EchoUsHistory[id][2]);
}

/**
  * @brief  产生不小于指定微秒数的忙等延时
  * @param  us 延时长度，单位 us
  * @retval 无
  * @note   基于 TIM6 的 1MHz 计数，16 位无符号差值可自动吸收计数器回绕；
  *         仅用于 10us 级短延时，不要用于毫秒级等待
  */
static void Ultrasonic_DelayUs(uint32_t us)
{
    uint16_t start = (uint16_t)ULTRASONIC_TIM->CNT;

    while ((uint16_t)((uint16_t)ULTRASONIC_TIM->CNT - start) < (uint16_t)us)
    {
    }
}

/**
  * @brief  初始化 TIM6 为 1MHz 自由运行计数器
  * @param  无
  * @retval 无
  * @note   定时器时钟按 APB1 预分频推导（168MHz 主频下 APB1 定时器时钟为 84MHz），
  *         预分频到 1MHz 后 Period 取满量程 0xFFFF，溢出由差值运算自然处理；
  *         不使能更新中断，也不占用 TIM6_DAC 中断向量
  */
static void Ultrasonic_TimerInit(void)
{
    uint32_t pclk1;
    uint32_t timClock;
    uint32_t prescaler;

    BSP_TIM_ClkEnable(ULTRASONIC_TIM);

    /* APB1 预分频不为 1 时，定时器时钟 = 2 × PCLK1 */
    pclk1 = HAL_RCC_GetPCLK1Freq();
    if ((RCC->CFGR & RCC_CFGR_PPRE1) != RCC_CFGR_PPRE1_DIV1)
    {
        timClock = pclk1 * 2U;
    }
    else
    {
        timClock = pclk1;
    }

    prescaler = timClock / 1000000U;
    if (prescaler == 0U)
    {
        prescaler = 1U;
    }

    s_UltrasonicTimHandle.Instance = ULTRASONIC_TIM;
    s_UltrasonicTimHandle.Init.Prescaler = prescaler - 1U;
    s_UltrasonicTimHandle.Init.CounterMode = TIM_COUNTERMODE_UP;
    s_UltrasonicTimHandle.Init.Period = 0xFFFFU;
    s_UltrasonicTimHandle.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    s_UltrasonicTimHandle.Init.RepetitionCounter = 0U;
    s_UltrasonicTimHandle.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;

    if (HAL_TIM_Base_Init(&s_UltrasonicTimHandle) != HAL_OK)
    {
        return;
    }

    (void)HAL_TIM_Base_Start(&s_UltrasonicTimHandle);
}

/**
  * @brief  超声波模块硬件初始化
  * @param  无
  * @retval 无
  * @note   TRIG 配置为推挽输出并默认拉低；ECHO 配置为双边沿 EXTI 输入并启用内部下拉，
  *         模块未接时引脚不会因浮空噪声误触发；最后使能两个 EXTI 中断向量
  */
void Ultrasonic_Init(void)
{
    GPIO_InitTypeDef gpioInit = { 0 };
    uint8_t i;
    uint8_t j;

    Ultrasonic_TimerInit();

    for (i = 0U; i < ULTRASONIC_COUNT; i++)
    {
        /* TRIG：推挽输出，初始低电平 */
        BSP_GPIO_Init(s_UltrasonicGpioConfig[i].trigPort,
                      s_UltrasonicGpioConfig[i].trigPin, OUT_PP);
        BSP_GPIO_WritePin(s_UltrasonicGpioConfig[i].trigPort,
                          s_UltrasonicGpioConfig[i].trigPin, 0U);

        /* ECHO：上升沿 + 下降沿中断，内部下拉。HAL_GPIO_Init 会自动使能
           SYSCFG 时钟并写入 EXTICR，无需在此手动配置复用关系 */
        BSP_GPIO_ClkEnable(s_UltrasonicGpioConfig[i].echoPort);
        gpioInit.Pin = s_UltrasonicGpioConfig[i].echoPin;
        gpioInit.Mode = GPIO_MODE_IT_RISING_FALLING;
        gpioInit.Pull = GPIO_PULLDOWN;
        gpioInit.Speed = GPIO_SPEED_FREQ_HIGH;
        HAL_GPIO_Init(s_UltrasonicGpioConfig[i].echoPort, &gpioInit);

        s_EchoRising[i] = 0U;
        s_RiseCnt[i] = 0U;
        s_EchoUs[i] = 0U;
        s_MeasureState[i] = (uint8_t)US_STATE_IDLE;
        s_TriggerTick[i] = 0U;
        s_OkCount[i] = 0U;
        s_TimeoutCount[i] = 0U;

        /* 清空中值滤波窗口 */
        s_EchoHistoryCount[i] = 0U;
        for (j = 0U; j < ULTRASONIC_MEDIAN_WINDOW; j++)
        {
            s_EchoUsHistory[i][j] = 0U;
        }
    }

    /* 清除上电期间可能残留的边沿挂起标志 */
    EXTI->PR = (uint32_t)ULTRASONIC_FRONT_ECHO_GPIO_PIN
             | (uint32_t)ULTRASONIC_BACK_ECHO_GPIO_PIN;

    /* 测距对边沿时刻敏感，EXTI 与串口同抢占级（1）但子优先级更高，
       同时挂起时优先响应，尽量减小读计数器的延迟误差 */
    BSP_NVIC_Init(EXTI9_5_IRQn, 1U, 0U);
    BSP_NVIC_Init(EXTI15_10_IRQn, 1U, 0U);

    s_LastPollTick = HAL_GetTick();
    s_PollIndex = 0U;

    s_UltrasonicInitFlag = 1U;
}

/**
  * @brief  向指定超声波模块发送一次触发脉冲
  * @param  id 超声波模块编号，取值范围 UltrasonicId_T
  * @retval 无
  * @note   TRIG 拉高 10us 后拉低，同时把该路状态置为「等待回波」；
  *         若上一轮仍在等待回波，会先计入一次超时再重新开始，避免状态机卡死
  */
void Ultrasonic_Trigger(UltrasonicId_T id)
{
    const UltrasonicGpioConfig_T *config;

    /* 参数检查：未初始化或编号越界直接返回 */
    if ((s_UltrasonicInitFlag == 0U) || (id >= ULTRASONIC_COUNT))
    {
        return;
    }

    config = &s_UltrasonicGpioConfig[id];

    /* 上一轮未结束就被重新触发，按超时统计后强制复位 */
    if (s_MeasureState[id] == (uint8_t)US_STATE_WAIT_ECHO)
    {
        s_TimeoutCount[id]++;
    }

    s_EchoRising[id] = 0U;
    s_EchoUs[id] = 0U;
    s_MeasureState[id] = (uint8_t)US_STATE_WAIT_ECHO;
    s_TriggerTick[id] = HAL_GetTick();

    /* 清掉该路可能残留的边沿挂起位，防止旧事件被误算进本次脉宽 */
    EXTI->PR = (uint32_t)config->echoPin;

    /* 10us 高电平触发脉冲 */
    BSP_GPIO_WritePin(config->trigPort, config->trigPin, 1U);
    Ultrasonic_DelayUs(ULTRASONIC_TRIG_PULSE_US);
    BSP_GPIO_WritePin(config->trigPort, config->trigPin, 0U);
}

/**
  * @brief  超声波后台任务
  * @param  无
  * @retval 无
  * @note   需在主循环中高频调用。先处理两路超时，再在「无测量进行中」且距上次触发
  *         超过 ULTRASONIC_POLL_PERIOD_MS 时交替触发下一路；全程无阻塞等待
  */
void Ultrasonic_Process(void)
{
    uint32_t now;
    uint8_t i;
    uint8_t busy = 0U;

    if (s_UltrasonicInitFlag == 0U)
    {
        return;
    }

    now = HAL_GetTick();

    /* 超时检查：ECHO 迟迟不结束说明无回波或模块未接 */
    for (i = 0U; i < ULTRASONIC_COUNT; i++)
    {
        if (s_MeasureState[i] != (uint8_t)US_STATE_WAIT_ECHO)
        {
            continue;
        }

        if ((now - s_TriggerTick[i]) >= ULTRASONIC_ECHO_TIMEOUT_MS)
        {
            s_EchoRising[i] = 0U;
            s_EchoUs[i] = 0U;
            s_MeasureState[i] = (uint8_t)US_STATE_TIMEOUT;
            s_TimeoutCount[i]++;
        }
        else
        {
            busy = 1U;
        }
    }

    /* 自动轮询：同一时刻只允许一路在测，避免两路声波互相串扰 */
    if ((s_AutoPoll == 0U) || (busy != 0U))
    {
        return;
    }

    if ((now - s_LastPollTick) < ULTRASONIC_POLL_PERIOD_MS)
    {
        return;
    }

    s_LastPollTick = now;
    Ultrasonic_Trigger((UltrasonicId_T)s_PollIndex);
    s_PollIndex = (uint8_t)((s_PollIndex + 1U) % ULTRASONIC_COUNT);
}

/**
  * @brief  使能或关闭自动轮询
  * @param  enable 1-开启（默认），0-关闭，只保留手动触发
  * @retval 无
  */
void Ultrasonic_SetAutoPoll(uint8_t enable)
{
    s_AutoPoll = (enable != 0U) ? 1U : 0U;
}

/**
  * @brief  查询指定模块是否正在等待回波
  * @param  id 超声波模块编号，取值范围 UltrasonicId_T
  * @retval 1-测量进行中；0-空闲、已完成或编号非法
  */
uint8_t Ultrasonic_IsMeasuring(UltrasonicId_T id)
{
    if ((s_UltrasonicInitFlag == 0U) || (id >= ULTRASONIC_COUNT))
    {
        return 0U;
    }

    return (s_MeasureState[id] == (uint8_t)US_STATE_WAIT_ECHO) ? 1U : 0U;
}

/**
  * @brief  读取中值滤波后的回波高电平宽度
  * @param  id 超声波模块编号，取值范围 UltrasonicId_T
  * @retval 最近 3 次有效测量的中位数，单位 us；超时、无样本或编号非法返回 0
  * @note   非阻塞接口，只读取中断缓存，不会发起新的测量；
  *         测量进行中（WAIT_ECHO）沿用窗口内的历史滤波值，避免刷新瞬间闪 "--"；
  *         原始最新值保留在 s_EchoUs[] 中，便于 SWD 调试时对比滤波前后
  */
uint32_t Ultrasonic_GetEchoUs(UltrasonicId_T id)
{
    if ((s_UltrasonicInitFlag == 0U) || (id >= ULTRASONIC_COUNT))
    {
        return 0U;
    }

    /* 超时表示当前确实无有效回波，返回 0 让上层显示 "--"；
       测量进行中不返回 0，否则 OLED 每 300ms 刷新时若撞上测量窗口就会闪 "--" */
    if (s_MeasureState[id] == (uint8_t)US_STATE_TIMEOUT)
    {
        return 0U;
    }

    return Ultrasonic_GetFilteredUs((uint8_t)id);
}

/**
  * @brief  读取中值滤波后的距离
  * @param  id 超声波模块编号，取值范围 UltrasonicId_T
  * @retval 距离值，单位 cm；超时、未测量或编号非法返回 0.0f
  * @note   非阻塞接口，数据由 Ultrasonic_Process() 在后台刷新；
  *         换算关系为 距离 = 滤波后回波宽度(us) / 58
  */
float Ultrasonic_GetDistanceCm(UltrasonicId_T id)
{
    uint32_t echoUs = Ultrasonic_GetEchoUs(id);

    if (echoUs == 0U)
    {
        return 0.0f;
    }

    return (float)echoUs / ULTRASONIC_US_PER_CM;
}

/**
  * @brief  ECHO 双边沿中断统一入口
  * @param  无
  * @retval 无
  * @note   由 EXTI9_5_IRQHandler（PA7）与 EXTI15_10_IRQHandler（PD15）共同调用。
  *         上升沿记录 TIM6 计数值，下降沿做 16 位差值得到脉宽、写入中值滤波窗口
  *         并置完成标志。中断内只做寄存器读取和少量赋值，执行时间在微秒级
  */
void Ultrasonic_EXTI_IRQHandler(void)
{
    uint32_t pending;
    uint8_t i;

    if (s_UltrasonicInitFlag == 0U)
    {
        return;
    }

    pending = EXTI->PR;

    /* 写 1 清除全部挂起位。当前板级只有这两路 ECHO 使用 EXTI；
       若后续新增其他 EXTI 外设，此处需改为按中断线分派，避免误清他人标志 */
    EXTI->PR = pending;

    for (i = 0U; i < ULTRASONIC_COUNT; i++)
    {
        if ((pending & (uint32_t)s_UltrasonicGpioConfig[i].echoPin) == 0U)
        {
            continue;
        }

        if (BSP_GPIO_ReadPin(s_UltrasonicGpioConfig[i].echoPort,
                             s_UltrasonicGpioConfig[i].echoPin) != 0U)
        {
            /* 上升沿：只有正在等待回波时才记录起点，丢弃无关毛刺 */
            if (s_MeasureState[i] == (uint8_t)US_STATE_WAIT_ECHO)
            {
                s_RiseCnt[i] = (uint32_t)ULTRASONIC_TIM->CNT;
                s_EchoRising[i] = 1U;
            }
        }
        else if (s_EchoRising[i] != 0U)
        {
            /* 下降沿：16 位无符号差值即为脉宽，跨越 0xFFFF 回绕也正确 */
            s_EchoUs[i] = (uint32_t)(uint16_t)((uint16_t)ULTRASONIC_TIM->CNT
                                               - (uint16_t)s_RiseCnt[i]);
            s_EchoRising[i] = 0U;
            s_MeasureState[i] = (uint8_t)US_STATE_DONE;
            s_OkCount[i]++;

            /* 有效样本写入 3 次中值滤波窗口 */
            Ultrasonic_PushHistory(i, s_EchoUs[i]);
        }
        else
        {
            /* 没有对应上升沿的下降沿（如模块上电毛刺），忽略 */
        }
    }
}
