#include "bsp_key.h"
#include "bsp_key_sm.h"
#include "bsp_periph.h"

/*
 * 四路按键引脚定义（2026-11-28 用户第二次更正：名称与实际按键位置对调）
 *
 * 最终对应关系（名称 -> 引脚）：
 *   MODE  -> PC3
 *   ENTER -> PC5
 *   UP    -> PC2
 *   DOWN  -> PC1
 * 起因是初次按 PC1/PC2/PC3/PC5 的顺序硬套 MODE/ENTER/UP/DOWN，而实物丝印并不是那个顺序：
 * 用户反馈"UP 其实是 MODE、DOWN 其实是 ENTER、MODE 其实是 DOWN"，剩下 ENTER 位置即 UP。
 * 逻辑层（状态机、事件、回调）完全不用改，只调这张引脚对应关系。
 *
 * 四路都是上拉输入、低电平有效，因此 activeLevel 统一为 0。
 * H743 工程里 UP 键是下拉高有效（IN_D / activeLevel 1），本板不是那样；
 * 保留 activeLevel 字段只是让这张表能兼容两种接法，将来换板不用改逻辑。
 */
#define KEY_MODE_PORT          GPIOC
#define KEY_MODE_PIN           GPIO_PIN_3
#define KEY_ENTER_PORT         GPIOC
#define KEY_ENTER_PIN          GPIO_PIN_5
#define KEY_UP_PORT            GPIOC
#define KEY_UP_PIN             GPIO_PIN_2
#define KEY_DOWN_PORT          GPIOC
#define KEY_DOWN_PIN           GPIO_PIN_1

#define KEY_PULL_MODE          IN_U
#define KEY_ACTIVE_LEVEL_LOW   0

/**
 * @brief 按键GPIO配置结构体
 * @details 每个键的端口、引脚、上下拉配置与有效电平
 */
typedef struct
{
    GPIO_TypeDef *port;  /* GPIO端口 */
    uint16_t pin;        /* GPIO引脚 */
    uint32_t mode;       /* 上下拉配置 */
    uint8_t activeLevel; /* 有效电平：0 低有效，1 高有效 */
} KeyGpioConfig_T;

/* 按键配置表，顺序必须与 KeyEnum_T 一致 */
static const KeyGpioConfig_T s_KeyGpioConfig[KEY_NUMBER] = {
    /* MODE 按键 PC3 */
    { KEY_MODE_PORT, KEY_MODE_PIN, KEY_PULL_MODE, KEY_ACTIVE_LEVEL_LOW },
    /* ENTER 按键 PC5 */
    { KEY_ENTER_PORT, KEY_ENTER_PIN, KEY_PULL_MODE, KEY_ACTIVE_LEVEL_LOW },
    /* UP 按键 PC2 */
    { KEY_UP_PORT, KEY_UP_PIN, KEY_PULL_MODE, KEY_ACTIVE_LEVEL_LOW },
    /* DOWN 按键 PC1 */
    { KEY_DOWN_PORT, KEY_DOWN_PIN, KEY_PULL_MODE, KEY_ACTIVE_LEVEL_LOW }
};

/* 每路按键一个状态机 */
static KeySM_T s_KeySm[KEY_NUMBER];

/* 事件累计：Key_Tick() 里“偷看” event 位做增量统计，不清标志，
   所以不影响 Key_Is*() 的读后清零语义（显示与消费互不干扰） */
static KeyStat_T s_KeyStat[KEY_NUMBER];
static uint8_t   s_EventSeen[KEY_NUMBER];

/**
  * @brief  累计一路按键新产生的事件
  * @param  key 按键枚举
  * @note   双击会在第二次释放时同时置 CLICK 位，按优先级只计一次，
  *         与 Key_IsDoubleClicked() 清双位的口径保持一致。
  */
static void Key_AccumulateStat(KeyEnum_T key)
{
    uint8_t nowBits = (uint8_t)s_KeySm[key].event;
    uint8_t fresh   = (uint8_t)(nowBits & (uint8_t)(~s_EventSeen[key]));

    if ((fresh & (uint8_t)KEY_EVENT_DOUBLE_CLICK) != 0U)
    {
        s_KeyStat[key].dblClick++;
    }
    else if ((fresh & (uint8_t)KEY_EVENT_LONG_PRESS) != 0U)
    {
        s_KeyStat[key].longPress++;
    }
    else if ((fresh & (uint8_t)KEY_EVENT_REPEAT) != 0U)
    {
        s_KeyStat[key].repeat++;
    }
    else if ((fresh & (uint8_t)KEY_EVENT_CLICK) != 0U)
    {
        s_KeyStat[key].click++;
    }

    s_EventSeen[key] = nowBits;
}

/**
  * @brief  读取一路按键的事件累计
  * @param  key  按键枚举
  * @param  stat 输出缓冲，空指针直接返回；越界写全 0
  */
void Key_GetStat(KeyEnum_T key, KeyStat_T *stat)
{
    if (stat == NULL) { return; }

    if (key >= KEY_NUMBER)
    {
        stat->click = 0U;
        stat->dblClick = 0U;
        stat->longPress = 0U;
        stat->repeat = 0U;
        return;
    }

    *stat = s_KeyStat[key];
}

/**
  * @brief  清零四路按键的事件累计
  */
void Key_ResetStat(void)
{
    uint8_t i;

    for (i = 0U; i < (uint8_t)KEY_NUMBER; i++)
    {
        s_KeyStat[i].click = 0U;
        s_KeyStat[i].dblClick = 0U;
        s_KeyStat[i].longPress = 0U;
        s_KeyStat[i].repeat = 0U;
        s_EventSeen[i] = 0U;
    }
}

/**
  * @brief  MODE 键输入函数
  * @retval 1 按下；0 释放
  */
static uint8_t Key_ModeInput(void)
{
    return (Key_GetVoltage(KEY_MODE) == KEY_VOLATGE_PRESSED) ? 1U : 0U;
}

/**
  * @brief  ENTER 键输入函数
  * @retval 1 按下；0 释放
  */
static uint8_t Key_EnterInput(void)
{
    return (Key_GetVoltage(KEY_ENTER) == KEY_VOLATGE_PRESSED) ? 1U : 0U;
}

/**
  * @brief  UP 键输入函数
  * @retval 1 按下；0 释放
  */
static uint8_t Key_UpInput(void)
{
    return (Key_GetVoltage(KEY_UP) == KEY_VOLATGE_PRESSED) ? 1U : 0U;
}

/**
  * @brief  DOWN 键输入函数
  * @retval 1 按下；0 释放
  */
static uint8_t Key_DownInput(void)
{
    return (Key_GetVoltage(KEY_DOWN) == KEY_VOLATGE_PRESSED) ? 1U : 0U;
}

/**
  * @brief  按键硬件初始化
  * @note   四路同属 GPIOC，只需使能一次时钟；配置为上拉输入后逐个初始化状态机，
  *         并按原工程设定打开 MODE 的双击、UP/DOWN 的连击（ENTER 只保留单击与长按）。
  */
void Key_Init(void)
{
    uint8_t i;

    BSP_GPIO_ClkEnable(GPIOC);

    for (i = 0U; i < (uint8_t)KEY_NUMBER; i++)
    {
        BSP_GPIO_Init(s_KeyGpioConfig[i].port, s_KeyGpioConfig[i].pin, s_KeyGpioConfig[i].mode);
    }

    KeySM_Init(&s_KeySm[KEY_MODE], Key_ModeInput);
    KeySM_Init(&s_KeySm[KEY_ENTER], Key_EnterInput);
    KeySM_Init(&s_KeySm[KEY_UP], Key_UpInput);
    KeySM_Init(&s_KeySm[KEY_DOWN], Key_DownInput);

    /* 与原工程一致的功能开关 */
    s_KeySm[KEY_MODE].doubleEnable = 1U;
    s_KeySm[KEY_UP].repeatEnable = 1U;
    s_KeySm[KEY_DOWN].repeatEnable = 1U;
}

/**
  * @brief  读取按键电平状态
  * @param  key 按键枚举
  * @retval KEY_VOLATGE_PRESSED 按下；KEY_VOLATGE_RELEASED 释放
  * @note   按配置表里的 activeLevel 判断，低有效时读到 0 即按下
  */
KeyVolatge_T Key_GetVoltage(KeyEnum_T key)
{
    const KeyGpioConfig_T *config;
    uint8_t pinState;

    if (key >= KEY_NUMBER)
    {
        return KEY_VOLATGE_RELEASED;
    }

    config = &s_KeyGpioConfig[key];
    pinState = BSP_GPIO_ReadPin(config->port, config->pin);

    if (config->activeLevel != 0U)
    {
        return (pinState != 0U) ? KEY_VOLATGE_PRESSED : KEY_VOLATGE_RELEASED;
    }

    return (pinState == 0U) ? KEY_VOLATGE_PRESSED : KEY_VOLATGE_RELEASED;
}

/**
  * @brief  按键状态机处理，主循环周期调用（不阻塞、单次执行微秒级）
  * @note   四路顺序处理；状态机内部自带 20ms 消抖计时，
  *         因此调用频率只要高于 50Hz 就不会漏事件。
  */
void Key_Tick(void)
{
    KeySM_Process(&s_KeySm[KEY_MODE]);
    Key_AccumulateStat(KEY_MODE);
    KeySM_Process(&s_KeySm[KEY_ENTER]);
    Key_AccumulateStat(KEY_ENTER);
    KeySM_Process(&s_KeySm[KEY_UP]);
    Key_AccumulateStat(KEY_UP);
    KeySM_Process(&s_KeySm[KEY_DOWN]);
    Key_AccumulateStat(KEY_DOWN);
}

/**
  * @brief  获取按键状态机指针（需要直接操作状态机时用）
  * @param  key 按键枚举
  * @retval 状态机指针，越界返回 NULL
  */
KeySM_T *Key_GetSm(KeyEnum_T key)
{
    if (key >= KEY_NUMBER)
    {
        return NULL;
    }

    return &s_KeySm[key];
}

/**
  * @brief  设置按键释放回调
  */
void Key_SetUpCallback(KeyEnum_T key, void (*callback)(void))
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_SetUpCallback(&s_KeySm[key], callback);
}

/**
  * @brief  设置按键按下回调
  */
void Key_SetDownCallback(KeyEnum_T key, void (*callback)(void))
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_SetDownCallback(&s_KeySm[key], callback);
}

/**
  * @brief  设置单击回调
  */
void Key_SetClickCallback(KeyEnum_T key, void (*callback)(void))
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_SetClickCallback(&s_KeySm[key], callback);
}

/**
  * @brief  设置长按回调
  */
void Key_SetLongCallback(KeyEnum_T key, void (*callback)(void))
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_SetLongCallback(&s_KeySm[key], callback);
}

/**
  * @brief  设置双击回调
  */
void Key_SetDoubleClickCallback(KeyEnum_T key, void (*callback)(void))
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_SetDoubleClickCallback(&s_KeySm[key], callback);
}

/**
  * @brief  设置连击回调
  */
void Key_SetRepeatCallback(KeyEnum_T key, void (*callback)(void))
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_SetRepeatCallback(&s_KeySm[key], callback);
}

/**
  * @brief  设置空闲回调
  */
void Key_SetIdleCallback(KeyEnum_T key, void (*callback)(void))
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_SetIdleCallback(&s_KeySm[key], callback);
}

/**
  * @brief  检测单击事件（读取后自动清除）
  */
uint8_t Key_IsClicked(KeyEnum_T key)
{
    if (key >= KEY_NUMBER) { return 0U; }
    return KeySM_IsClicked(&s_KeySm[key]);
}

/**
  * @brief  检测双击事件（读取后自动清除，需先使能 doubleEnable）
  */
uint8_t Key_IsDoubleClicked(KeyEnum_T key)
{
    if (key >= KEY_NUMBER) { return 0U; }
    return KeySM_IsDoubleClicked(&s_KeySm[key]);
}

/**
  * @brief  检测长按事件（读取后自动清除）
  */
uint8_t Key_IsLongPressed(KeyEnum_T key)
{
    if (key >= KEY_NUMBER) { return 0U; }
    return KeySM_IsLongPressed(&s_KeySm[key]);
}

/**
  * @brief  检测连击事件（读取后自动清除，需先使能 repeatEnable）
  */
uint8_t Key_IsRepeated(KeyEnum_T key)
{
    if (key >= KEY_NUMBER) { return 0U; }
    return KeySM_IsRepeated(&s_KeySm[key]);
}

/**
  * @brief  检测指定事件（读取后自动清除）
  */
uint8_t Key_HasEvent(KeyEnum_T key, KeyEvent_T event)
{
    if (key >= KEY_NUMBER) { return 0U; }
    return KeySM_HasEvent(&s_KeySm[key], event);
}

/**
  * @brief  检测是否有任一动作事件，并清空事件标志
  */
uint8_t Key_IsAction(KeyEnum_T key)
{
    if (key >= KEY_NUMBER) { return 0U; }
    return KeySM_IsAction(&s_KeySm[key]);
}

/**
  * @brief  清除指定事件
  */
void Key_ClearEvent(KeyEnum_T key, KeyEvent_T event)
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_ClearEvent(&s_KeySm[key], event);
}

/**
  * @brief  重置状态机到空闲态并清空事件
  */
void Key_ResetState(KeyEnum_T key)
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_ResetState(&s_KeySm[key]);
}

/**
  * @brief  人工设置事件（虚拟按键 / 自动化测试用）
  */
void Key_SetEvent(KeyEnum_T key, KeyEvent_T event)
{
    if (key >= KEY_NUMBER) { return; }
    KeySM_SetEvent(&s_KeySm[key], event);
}

/**
  * @brief  检测任意按键是否有动作，并清空全部事件
  */
uint8_t Key_IsAnyKeyPressed(void)
{
    uint8_t flag = 0U;
    uint8_t i;

    for (i = 0U; i < (uint8_t)KEY_NUMBER; i++)
    {
        flag |= Key_IsAction((KeyEnum_T)i);
        Key_ClearEvent((KeyEnum_T)i, KEY_EVENT_ALL);
    }

    return flag;
}

/**
  * @brief  清空全部按键事件并复位状态机
  */
void Key_ClearAll(void)
{
    uint8_t i;

    for (i = 0U; i < (uint8_t)KEY_NUMBER; i++)
    {
        Key_ResetState((KeyEnum_T)i);
    }
}
