#include "bsp_ws2812.h"
#include "bsp_periph.h"

/* ======================= 数据线选择 ======================= */
/*
 * 0 = PC7 + DWT 软件时序（当前默认，不需要改线）
 *     168MHz 下 1 bit = 210 周期（1.25us），0 码高 67 周期（399ns），
 *     1 码高 134 周期（798ns），全部由 CYCCNT 绝对时刻对齐。
 *     精度取决于轮询粒度（几个周期，几十 ns），比硬件定时器差一个量级，
 *     但落在 WS2812 的 ±150ns 容差内。
 *
 * 1 = PB14 + TIM12_CH1（备选，需改线；该分支未在硬件上验证过）
 *     位周期由定时器硬件产生（ARR=104 @84MHz -> 精确 800kHz），
 *     软件只在每个 update 事件后改 CCR1，脉宽量化到 11.9ns。
 *     TIM12 在 F407 上没有 DMA 请求（RM0090 的 DMA 请求表里没有 TIM9~TIM14），
 *     所以做不成 "PWM + DMA" 的全硬件方案，只能这样：时间基准由硬件保证，
 *     CPU 只负责"来得及写下一个值"，代价是 60us 的临界区。
 *
 * 两版都要注意：GPIO 必须用 HIGH 速度输出。LOW(2MHz) 会把 800kHz 方波的
 * 边沿拉圆，示波器按 50% 阈值量出来的高电平会比设定值宽出几百 ns ——
 * 早期 0 码测到 1.15us 主要就是这个原因，不是延时算错了。
 *
 * PC7 版已用示波器实测达标（位周期 1.25us / 0 码高 0.40us / 1 码高 0.80us），
 * 纯红、纯白两颗灯珠颜色均正，不需要改线。
 *
 * 本文件默认按 -O1 编译（Keil 的 <Optim>2</Optim> 即 -O1，写 1 是 -O0）；
 * build_check.sh 与 Keil 两侧保持一致，便于比对尺寸与行为。
 */
#ifndef WS2812_USE_TIM12
#define WS2812_USE_TIM12 0
#endif

#if WS2812_USE_TIM12
  #define WS2812_GPIO_PORT GPIOB
  #define WS2812_GPIO_PIN  GPIO_PIN_14
  #define WS2812_GPIO_AF   GPIO_AF9_TIM12
  #define WS2812_TIM       TIM12
#else
  #define WS2812_GPIO_PORT GPIOC
  #define WS2812_GPIO_PIN  GPIO_PIN_7
#endif

/* 每颗灯 24bit，按 GRB 顺序发送，占 3 字节 */
#define WS2812_BYTES_PER_PIXEL 3U
#define WS2812_BUFFER_SIZE (WS2812_PIXEL_NUM * WS2812_BYTES_PER_PIXEL)

#if WS2812_USE_TIM12
/*
 * TIM12 时钟 = APB1 定时器时钟 = 84 MHz（APB1 42MHz，定时器倍频 x2）
 *   ARR       = 84MHz / 800kHz - 1 = 105 - 1 = 104   -> 1.25us 位周期
 *   0 码高电平 = 0.40us x 84MHz = 33.6 -> 取 34（404.8ns，偏 +4.8ns）
 *   1 码高电平 = 0.80us x 84MHz = 67.2 -> 取 67（797.6ns，偏 -2.4ns）
 * 1 tick = 11.9ns，远小于 WS2812 的 ±150ns 容差。
 */
#define WS2812_ARR_VAL   104U
#define WS2812_CCR_T0H   34U
#define WS2812_CCR_T1H   67U
#else
/*
 * 软件延时版本（168 MHz，1us = 168 ticks）
 *   位周期固定 1.25us = 210 ticks，只改高电平宽度：
 *   0 码高 67 ticks、1 码高 134 ticks。
 */
#define WS2812_BIT_TICKS ((DWT_CPU_FREQ_MHZ * 5U) / 4U)
#define WS2812_T0H_TICKS ((DWT_CPU_FREQ_MHZ * 2U) / 5U)
#define WS2812_T1H_TICKS ((DWT_CPU_FREQ_MHZ * 4U) / 5U)
#endif

/*
 * 复位（锁存）低电平宽度，us。
 * WS2812B 规格 >50us，取 80us 留余量。
 * 若换用老版 WS2812（非 B），要求 >280us，那时把这个值改到 300。
 */
#define WS2812_RESET_US 80U

/* 显示缓存：按像素顺序存放 GRB 三字节 */
static uint8_t s_WS2812_Buffer[WS2812_BUFFER_SIZE] = { 0 };

#if WS2812_USE_TIM12

/**
  * @brief  取第 n 个 bit 对应的 CCR 值
  * @param  bitIndex 位序号 0 ~ BUFFER_SIZE*8-1，MSB first
  * @retval WS2812_CCR_T0H 或 WS2812_CCR_T1H
  * @note   每次 update 事件后调用一次，窗口 1.25us（210 个 CPU 周期），
  *         函数调用加索引移位约 20 周期，余量充足。
  */
static uint16_t WS2812_CcrAt(uint16_t bitIndex)
{
    uint8_t byte = s_WS2812_Buffer[bitIndex >> 3U];
    uint8_t mask = (uint8_t)(0x80U >> (bitIndex & 0x07U));

    return ((byte & mask) != 0U) ? WS2812_CCR_T1H : WS2812_CCR_T0H;
}

#else

/**
  * @brief  确认 DWT 的 CYCCNT 正在走
  * @retval 1-在走，0-没走
  * @note   若 CYCCNT 不走，WriteAll 里的等待会死等把整机卡死。
  */
static uint8_t WS2812_DwtIsRunning(void)
{
    uint32_t first;
    uint32_t second;
    uint32_t i;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    first = DWT->CYCCNT;
    for (i = 0U; i < 64U; i++)
    {
        __NOP();
    }
    second = DWT->CYCCNT;

    return (first != second) ? 1U : 0U;
}

#endif

/**
  * @brief  发送复位信号（数据线保持低电平）
  * @param  无
  * @retval 无
  * @note   复位宽度需 >50us，本实现取 80us
  */
static void WS2812_SendReset(void)
{
#if WS2812_USE_TIM12
    WS2812_TIM->CCR1 = 0U;
#else
    BSP_GPIO_WritePin(WS2812_GPIO_PORT, WS2812_GPIO_PIN, 0);
#endif

    DWT_DelayUs(WS2812_RESET_US);
}

/**
  * @brief  初始化 WS2812 数据线并熄灭所有灯
  * @param  无
  * @retval 无
  * @note   初始化末尾会清空缓存并立即刷新显示
  */
void WS2812_Init(void)
{
#if WS2812_USE_TIM12
    /* PB14 复用为 TIM12_CH1（AF9），复用推挽 */
    BSP_GPIO_InitEx(WS2812_GPIO_PORT, WS2812_GPIO_PIN, OUT_AF_PP, WS2812_GPIO_AF);

    BSP_TIM_ClkEnable(WS2812_TIM);

    WS2812_TIM->CR1   = 0U;
    WS2812_TIM->PSC   = 0U;
    WS2812_TIM->ARR   = WS2812_ARR_VAL;
    WS2812_TIM->CCR1  = 0U;
    WS2812_TIM->CNT   = 0U;
    /* OC1M = 110 -> PWM 模式 1；并使能 OC1PE（CCR1 预装载）。
       开了预装载后写 CCR1 只进影子寄存器，要等 update 事件才搬到活动寄存器，
       "改写落在周期中途"就完全无害了，每个 bit 都有整整 1.25us 窗口准备下一位。 */
    WS2812_TIM->CCMR1 = (TIM_CCMR1_OC1M_1 | TIM_CCMR1_OC1M_2 | TIM_CCMR1_OC1PE);
    WS2812_TIM->CCER  = TIM_CCER_CC1E;
    WS2812_TIM->EGR   = TIM_EGR_UG;
    WS2812_TIM->SR    = 0U;
#else
    /* 必须走 FastModeInit：BSP_GPIO_Init 固定配 GPIO_SPEED_FREQ_LOW(2MHz)，
       800kHz 方波的边沿会被拉圆，时序直接不达标 */
    BSP_GPIO_FastModeInit(WS2812_GPIO_PORT, WS2812_GPIO_PIN, OUT_PP);
    BSP_GPIO_WritePin(WS2812_GPIO_PORT, WS2812_GPIO_PIN, 0);
#endif

    WS2812_Clear();
}

/**
  * @brief  设置单颗 WS2812 的 RGB 颜色（仅更新缓存）
  * @param  index 灯编号，范围 0 ~ WS2812_PIXEL_NUM-1
  * @param  r 红色亮度，0~255
  * @param  g 绿色亮度，0~255
  * @param  b 蓝色亮度，0~255
  * @retval 无
  * @note   WS2812 数据顺序为 GRB，缓存按 G、R、B 存放；
  *         本函数不立即发送，需调用 WS2812_WriteAll 生效；越界编号忽略
  */
void WS2812_SetPixel(uint8_t index, uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t offset;

    if (index >= WS2812_PIXEL_NUM)
    {
        return;
    }

    offset = (uint16_t)index * WS2812_BYTES_PER_PIXEL;
    s_WS2812_Buffer[offset] = g;
    s_WS2812_Buffer[offset + 1U] = r;
    s_WS2812_Buffer[offset + 2U] = b;
}

/**
  * @brief  将缓存中的全部像素数据发送到 WS2812 级联链
  * @param  无
  * @retval 无
  * @note   首尾各发一次复位信号，尾部复位用于锁存本次数据
  */
void WS2812_WriteAll(void)
{
#if WS2812_USE_TIM12
    uint16_t total;
    uint16_t k;
    uint32_t primask;

    total = (uint16_t)(WS2812_BUFFER_SIZE * 8U);

    /* 起始复位：CCR=0 让线保持低。清完 SR 再启动计数器，
       避免上一次运行残留的 UIF 让第一次判断直接通过。 */
    WS2812_TIM->CNT  = 0U;
    WS2812_TIM->SR   = 0U;
    WS2812_TIM->CR1 |= TIM_CR1_CEN;
    WS2812_SendReset();

    /* 这一段必须不间断：被 TIM7 的 5ms 节拍打断会连续错过几次 update，
       那几个 bit 就会重复输出旧值，整帧数据错位。
       48 bit 共 60us，关中断这个时长对 5ms/20ms 的控制节拍影响可忽略。
       这里用「保存-恢复 PRIMASK」而不是 BSP_DISABLE_INT/ENABLE_INT：
       后者的 ENABLE 是无条件 __set_PRIMASK(0)，而 WS2812_Init() 会先走一次
       Clear() -> WriteAll()，那时全局中断本来还没开，会被提前放出来。 */
    primask = __get_PRIMASK();
    __set_PRIMASK(1U);

    /* 相位对齐（关键，靠 OC1PE + UG 一步到位）：
       SendReset 那 80us 里 CNT 一直在跑，相位是任意的。若直接写 CCR1=
       CcrAt(0)，万一此刻 CNT 已接近 ARR，本周期马上就溢出结束，
       bit0 高电平会被截断成几十 ns，灯判成 0 码，整帧从此错位。

       有了 CCR1 预装载，就能这么干：先把首位的脉宽写进影子寄存器，
       再写 EGR=UG —— UG 会同时把影子寄存器搬进活动寄存器、并把 CNT 归零。
       一次操作完成"装载 + 对齐相位"，时间上零误差，bit0 宽度精确。

       对比一下之前试过的两种写法：
         · 写 CNT=0 再写 CCR1：反汇编看到两者之间隔着 BL WS2812_CcrAt 和几次
           地址装载，约 20 条指令（120~240ns），bit0 若为 1 码（797ns）
           会被削到 560ns 左右，直接掉进 0 码区间。
         · CCR1 保持 0 等一次溢出再写：能对齐，但仍要损失环路退出到写入的
           十几纳秒，不如 UG 干净。
       UG 会置 UIF，紧接着清掉，否则循环第一次判断会空转过去。 */
    WS2812_TIM->CCR1 = WS2812_CcrAt(0U);
    WS2812_TIM->EGR  = TIM_EGR_UG;
    WS2812_TIM->SR   = 0U;

    /* 循环里"先写下一位、再等本周期结束"：靠预装载，下一位会在下一个
       update 事件时自动接管，不需要跟 CNT 抢时间。 */
    for (k = 0U; k < total; k++)
    {
        if ((k + 1U) < total)
        {
            WS2812_TIM->CCR1 = WS2812_CcrAt((uint16_t)(k + 1U));
        }
        else
        {
            WS2812_TIM->CCR1 = 0U;
        }

        while ((WS2812_TIM->SR & TIM_SR_UIF) == 0U)
        {
        }
        WS2812_TIM->SR = (uint16_t)~TIM_SR_UIF;
    }

    __set_PRIMASK(primask);

    /* 尾部复位：SendReset 先把 CCR 清 0（线保持低）再等够锁存时间。
       不关中断——线是低的，被谁打断都不影响。 */
    WS2812_SendReset();

#else
    uint32_t base;
    uint32_t high;
    uint32_t primask;
    uint16_t i;
    uint8_t  j;
    uint8_t  byte;

    /* CYCCNT 不走就什么也别发：下面的等待会死循环，而且是在关中断状态下
       死等，整机会直接卡死。灯不亮远好过整机挂掉。 */
    if (WS2812_DwtIsRunning() == 0U)
    {
        return;
    }

    WS2812_SendReset();

    primask = __get_PRIMASK();
    __set_PRIMASK(1U);

    base = DWT->CYCCNT;

    /* 位时序全部展平在这里，刻意不拆成子函数：
       拆成 SendByte/SendBit 后每 bit 一次 BL 往返（PUSH/POP/RET）
       要 20~40 个周期，几十 bit 累下来周期就偏了。

       三条硬规则（改之前先看）：
       1. 上升沿对齐到 base，而不是"先拉高再等这么久"。后者把循环体
          自身开销算进高电平里，而且误差逐位累积，48 bit 之后早就飘了。
       2. 直接写 BSRR。BSP_GPIO_WritePin 本来就是这个宏，这里展开写，
          省掉宏里那次三元运算和重复的地址装载。
       3. 每位开头检查一次落后量：中断虽然关了，但调试器暂停、CYCCNT
          跳变都可能发生。落后超过 4 个位周期就重同步 —— 宁可这一帧抖
          一下，也不能让后面所有位都在追一个永远追不上的基准。 */
    for (i = 0U; i < WS2812_BUFFER_SIZE; i++)
    {
        byte = s_WS2812_Buffer[i];

        for (j = 0U; j < 8U; j++)
        {
            if ((int32_t)(DWT->CYCCNT - base) > (int32_t)(WS2812_BIT_TICKS * 4U))
            {
                base = DWT->CYCCNT;
            }

            /* 先算好这一位的脉宽、把 byte 移位，再去对齐时刻。
               顺序反过来（先拉高再算）的话，计算那几条指令会被夹在
               上升沿和高电平结束之间，把高电平吃掉 60~120 ns（-O0 下），
               1 码（798 ns）削完就掉进 0 码区间，整帧错位。 */
// 先算出本位高电平周期数再对齐时刻：计算开销不能夹进高电平里，否则 1 码被削成 0 码
            high = ((byte & 0x80U) != 0U) ? WS2812_T1H_TICKS : WS2812_T0H_TICKS;
            byte = (uint8_t)(byte << 1U);

            /* 空转到 base 时刻再拉高，跳动只剩轮询粒度（几个周期） */
            while ((int32_t)(DWT->CYCCNT - base) < 0)
            {
            }

            WS2812_GPIO_PORT->BSRR = (uint32_t)WS2812_GPIO_PIN;

            while ((int32_t)(DWT->CYCCNT - base) < (int32_t)high)
            {
            }

// 高半字写 1 = 复位该引脚（BSRR 低半字置位/高半字清零），一次写完成拉低
            WS2812_GPIO_PORT->BSRR = ((uint32_t)WS2812_GPIO_PIN << 16U);

// 基准按固定位周期累加，而非读取当前 CYCCNT——避免逐位累积误差
            base += WS2812_BIT_TICKS;
        }
    }

    __set_PRIMASK(primask);

    WS2812_SendReset();
#endif
}

/**
  * @brief  熄灭所有 WS2812 并立即刷新显示
  * @param  无
  * @retval 无
  */
void WS2812_Clear(void)
{
    Memory_Set(s_WS2812_Buffer, 0U, sizeof(s_WS2812_Buffer));
    WS2812_WriteAll();
}

/**
  * @brief  设置所有 WS2812 为同一 RGB 颜色（仅更新缓存）
  * @param  r 红色亮度，0~255
  * @param  g 绿色亮度，0~255
  * @param  b 蓝色亮度，0~255
  * @retval 无
  * @note   需调用 WS2812_WriteAll 后才能点亮
  */
void WS2812_SetAll(uint8_t r, uint8_t g, uint8_t b)
{
    uint8_t index;

    for (index = 0U; index < WS2812_PIXEL_NUM; index++)
    {
        WS2812_SetPixel(index, r, g, b);
    }
}
