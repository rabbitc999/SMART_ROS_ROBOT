#include "bsp_system.h"
#include "cmd.h"
#include "script_bind.h"

/**
  * @brief  系统时钟配置函数（优先 HSE 8MHz -> PLL 168MHz，失败时回退 HSI 16MHz）
  * @note   HSE 8MHz 来自 L150Pro 参考工程；若用户板未焊接晶振或 HSE 未起振，
  *         自动回退到内部 HSI 16MHz，仍通过 PLL 得到 168MHz（USB 48MHz）。
  */
void System_ClockConfig(void)
{
    RCC_OscInitTypeDef rccOscInitStruct = { 0 };
    RCC_ClkInitTypeDef rccClkInitStruct = { 0 };

    /* 优先配置 HSE 与 PLL：8MHz / 8 * 336 / 2 = 168MHz，USB 时钟 336 / 7 = 48MHz */
    rccOscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    rccOscInitStruct.HSEState = RCC_HSE_ON;
    rccOscInitStruct.PLL.PLLState = RCC_PLL_ON;
    rccOscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    rccOscInitStruct.PLL.PLLM = 8;
    rccOscInitStruct.PLL.PLLN = 336;
    rccOscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
    rccOscInitStruct.PLL.PLLQ = 7;
    if (HAL_RCC_OscConfig(&rccOscInitStruct) != HAL_OK)
    {
        /* HSE 未起振时回退 HSI：16MHz / 16 * 336 / 2 = 168MHz */
        rccOscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSI;
        rccOscInitStruct.HSEState = RCC_HSE_OFF;
        rccOscInitStruct.HSIState = RCC_HSI_ON;
        rccOscInitStruct.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
        rccOscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSI;
        rccOscInitStruct.PLL.PLLM = 16;
        if (HAL_RCC_OscConfig(&rccOscInitStruct) != HAL_OK)
        {
            Assert_Failed(__FILE__, __LINE__);
        }
    }

    /* 配置系统时钟与总线分频 */
    rccClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                                 | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    rccClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    rccClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
    rccClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
    rccClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;
    if (HAL_RCC_ClockConfig(&rccClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
    {
        Assert_Failed(__FILE__, __LINE__);
    }

    /* 更新 SystemCoreClock 全局变量 */
    SystemCoreClockUpdate();
}

/* 断言失败现场记录，便于通过调试器读取定位 */
static volatile uint32_t s_AssertLine = 0U;
static volatile const char *s_AssertFile = NULL;

/**
  * @brief  断言失败处理函数
  * @param  file 发生断言失败的文件名，以字符串形式传入
  * @param  line 发生断言失败的代码行号，无符号32位整数
  * @note   不使用 printf，避免裸机无 semihosting 时卡在 C 库 _sys_open；
  *         失败现场保存在 s_AssertFile / s_AssertLine，可通过调试器读取。
  */
void Assert_Failed(char *file, uint32_t line)
{
    s_AssertFile = file;
    s_AssertLine = line;
    while (1)
    {
    }
}

/**
  * @brief  板级初始化（依次完成时钟、时基与全部板载外设初始化）
  * @note   裸机工程，不依赖 RTOS；各模块初始化函数内部完成时钟与引脚配置
  */
void Board_Init(void)
{
    /* 顶层初始化 */
    HAL_Init();           /* 初始化 HAL 库，SysTick 1ms */
    System_ClockConfig(); /* 配置系统时钟 168MHz */

    /* 板级组件初始化 */
    Timer_Init();    /* 毫秒/微秒时基 */
    DWT_Init();      /* Cycle counter 延时 */
    Param_Init();    /* 参数区：只读载入，无有效数据时用默认值填 RAM，不主动写 Flash */
    UART_Init();     /* 两路 USB 串口 + 蓝牙串口 + 雷达串口 */
#if BSP_CAN_ENABLE
    CAN_Init();       /* CAN1（板载 VP230 收发器），默认关闭，见 bsp_can.h 的 BSP_CAN_ENABLE */
#endif
    LED_Init();       /* LED */
    Beep_Init();      /* 蜂鸣器 PA8 */
    Beep_Enable();    /* 默认允许发声：Beep_On() 只有在 enable=1 时才输出高电平 */
    Key_Init();       /* 四路用户按键 PC1/PC2/PC3/PC5（状态机版，Key_Tick() 在主循环推） */
    Battery_Init();   /* 电池电压与电位器 ADC */
    WS2812_Init();    /* PB14 两颗 WS2812（TIM12_CH1 硬件 PWM） */
    RearLight_Init(); /* 尾灯逻辑：须在 WS2812_Init() 之后，参数由末尾 Param_Apply() 下发 */
    Headlight_Init(); /* PC8/PC9 前照灯 LED */
    Ultrasonic_Init(); /* 前后两路超声波 */
    SoftI2C_Init();   /* 软件 I2C（MPU6050/ICM20948） */
    Imu_Init();       /* 板载 IMU：自动识别 MPU6050/MPU9250/ICM20948 */
    OLED_Init();      /* OLED 显示屏 */
    PS2_Init();       /* PS2 手柄（默认禁用） */
    Encoder_Init();   /* 四路编码器 */
    Chassis_Init();   /* 差速底盘：清编码器计数、装载每米计数标定值 */
    Motor_Init();     /* 四路 TB6612 电机 */
    Safety_Init();    /* 使能开关 PD3 + 急停按钮 PE0，须在 Motor_Init() 之后：
                         上电时开关若在 OFF，这里会把软件使能标志一起清掉 */
    Servo_Init();     /* PC6 总线舵机机械臂 */
    Arm_Init();       /* 机械臂 x/z 坐标记录，须在 Servo_Init() 之后 */
    Param_Apply();    /* 把参数下发到各模块：电机方向表、蜂鸣使能；须在相关模块初始化之后 */

    /* 命令中间件：必须在 UART_Init() 之后。先初始化运行时（决定哪些串口开启命令接收），
       再按 receiveMode 注册串口接收回调，最后在主循环里周期调用 CMD_Task()。 */
    CMD_Init();       /* 初始化命令运行时（64 KiB 静态池）与业务命令表 */
    ScriptBind_Init(); /* 把硬件 C 函数注册给 Felis 脚本（须在 CMD_Init 之后，FL_Init 已在其中完成） */
    CMD_PortInit();   /* 为开启命令接收的串口注册接收回调 */

    /* 手柄接收：必须放在 CMD_PortInit() 之后。COM2 未开启命令解析，
       两者不会抢数据；BT10 模块插在 4P 蓝牙座上即接在 COM2。 */
    Gamepad_Init();

    /* 姿态解算：依赖 Imu_Init() 已经识别出芯片，先进入静止校准 */
    Attitude_Init();
}

/**
 * @brief  内存拷贝函数（优化：4字节对齐访问，处理重叠）
 * @param  dst  目标内存区域
 * @param  src  源内存区域
 * @param  size 拷贝大小（字节数）
 */
void Memory_Copy(void *dst, const void *src, size_t size)
{
    uint8_t  *pDst = (uint8_t *)dst;
    const uint8_t *pSrc = (const uint8_t *)src;

    if (size == 0) return;

    /* ---- 处理重叠：从后往前拷贝 ---- */
    if (pDst > pSrc && pDst < pSrc + size) {
        pDst += size;
        pSrc += size;
        while (size--) {
            *--pDst = *--pSrc;
        }
        return;
    }

    /* ---- 非重叠或正向拷贝，尝试 4 字节对齐 ---- */
    while (size && ((uintptr_t)pDst & 3)) {
        *pDst++ = *pSrc++;
        size--;
    }

    if (size >= 4 && ((uintptr_t)pSrc & 3) == 0) {
        uint32_t *pDst32 = (uint32_t *)pDst;
        const uint32_t *pSrc32 = (const uint32_t *)pSrc;
        size_t count = size / 4;
        while (count--) {
            *pDst32++ = *pSrc32++;
        }
        pDst = (uint8_t *)pDst32;
        pSrc = (const uint8_t *)pSrc;
        size %= 4;
    } else {
        while (size--) {
            *pDst++ = *pSrc++;
        }
        return;
    }

    while (size--) {
        *pDst++ = *pSrc++;
    }
}

/**
 * @brief  内存设置函数（优化：4字节对齐写入）
 * @param  dst   目标内存区域
 * @param  value 8位设置数值（低字节有效）
 * @param  size  设置大小（字节数）
 */
void Memory_Set(void *dst, uint8_t value, size_t size)
{
    uint8_t *pDst = (uint8_t *)dst;

    if (size == 0) return;

    while (size && ((uintptr_t)pDst & 3)) {
        *pDst++ = value;
        size--;
    }

    if (size >= 4) {
        uint32_t pattern = value | (value << 8) | (value << 16) | (value << 24);
        uint32_t *pDst32 = (uint32_t *)pDst;
        size_t count = size / 4;
        while (count--) {
            *pDst32++ = pattern;
        }
        pDst = (uint8_t *)pDst32;
        size %= 4;
    }

    while (size--) {
        *pDst++ = value;
    }
}

/**
 * @brief  比较两个字符串的大小，不区分大小写
 * @param  str1 第一个字符串
 * @param  str2 第二个字符串
 * @param  maxLen 最大比较长度
 * @retval <0-str1<str2，0-相等，>0-str1>str2
 * @note   移植自 H743 工程 bsp_memory.c，Command 中间件的字符串命令解析依赖本函数；
 *         字符比较用内联的大写转小写，避免依赖 ctype 的 locale 行为
 */
int32_t String_CompareWithoutCase(const char *str1, const char *str2, uint32_t maxLen)
{
    uint32_t i = 0U;
    char c1;
    char c2;

    if ((str1 == NULL) && (str2 == NULL))
    {
        return 0;
    }
    if (str1 == NULL)
    {
        return -1;
    }
    if (str2 == NULL)
    {
        return 1;
    }

    /* 逐字符比较，直到不同字符、任一字符串结束或达到 maxLen */
    while ((i < maxLen) && (str1[i] != '\0') && (str2[i] != '\0'))
    {
        c1 = str1[i];
        c2 = str2[i];

        if ((c1 >= 'A') && (c1 <= 'Z'))
        {
            c1 = (char)(c1 + ('a' - 'A'));
        }
        if ((c2 >= 'A') && (c2 <= 'Z'))
        {
            c2 = (char)(c2 + ('a' - 'A'));
        }

        if (c1 != c2)
        {
            return (int32_t)c1 - (int32_t)c2;
        }

        i++;
    }

    if (i >= maxLen)
    {
        return 0;
    }

    return (int32_t)(unsigned char)str1[i] - (int32_t)(unsigned char)str2[i];
}
