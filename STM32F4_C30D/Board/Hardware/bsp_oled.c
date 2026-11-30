#include "bsp_oled.h"
#include "bsp_oled_font.h"
#include "bsp_oled_cn.h"
#include "bsp_dwt.h"
#include "bsp_periph.h"
#include <math.h>

/* OLED 软件 SPI 引脚：RST=PD12，DC=PD11，SCLK=PD14，SDIN=PD13 */
#define OLED_RST_PORT   GPIOD
#define OLED_RST_PIN    GPIO_PIN_12
#define OLED_DC_PORT    GPIOD
#define OLED_DC_PIN     GPIO_PIN_11
#define OLED_SCLK_PORT  GPIOD
#define OLED_SCLK_PIN   GPIO_PIN_14
#define OLED_SDIN_PORT  GPIOD
#define OLED_SDIN_PIN   GPIO_PIN_13

/* 显示 GRAM：8 页 x 128 列，与 SSD1306 页地址模式一一对应 */
/* 屏幕方向开关：0 = 正常，1 = 旋转 180 度（2026-11-28 用户要求） */
#ifndef OLED_ROTATE_180
#define OLED_ROTATE_180 1
#endif

static uint8_t s_OledGram[OLED_HEIGHT / 8U][OLED_WIDTH];

/**
  * @brief  向 SSD1306 发送一个字节（软件 SPI，高位先发）
  * @param  dat 待发送的字节
  * @retval 无
  * @note   本函数不操作 DC，调用者需先设置命令/数据状态。
  */
static void OLED_SendByte(uint8_t dat)
{
    uint8_t i;

    for (i = 0U; i < 8U; i++)
    {
        BSP_GPIO_WritePin(OLED_SCLK_PORT, OLED_SCLK_PIN, 0);
        DWT_DelayUs(1);
        BSP_GPIO_WritePin(OLED_SDIN_PORT, OLED_SDIN_PIN, (dat & 0x80U) != 0U ? 1U : 0U);
        dat <<= 1;
        BSP_GPIO_WritePin(OLED_SCLK_PORT, OLED_SCLK_PIN, 1);
        DWT_DelayUs(1);
    }
}

/**
  * @brief  向 OLED 写入一个命令或数据字节
  * @param  dat 要写入的数据/命令
  * @param  cmd 类型：OLED_CMD-命令，OLED_DATA-数据
  * @retval 无
  * @note   兼容原有单字节接口；写完后 DC 恢复为数据状态。
  */
void OLED_WR_Byte(uint8_t dat, uint8_t cmd)
{
    BSP_GPIO_WritePin(OLED_DC_PORT, OLED_DC_PIN, (cmd == OLED_DATA) ? 1U : 0U);
    OLED_SendByte(dat);
    BSP_GPIO_WritePin(OLED_DC_PORT, OLED_DC_PIN, 1U);
}

/**
  * @brief  连续写入 OLED 数据
  * @param  data 数据缓冲区首地址
  * @param  length 数据字节数
  * @retval 无
  * @note   相比逐字节调用 OLED_WR_Byte，本函数只切换一次 DC，刷新整屏更快。
  */
void OLED_WriteData(uint8_t *data, uint16_t length)
{
    uint16_t i;

    if ((data == NULL) || (length == 0U))
    {
        return;
    }

    BSP_GPIO_WritePin(OLED_DC_PORT, OLED_DC_PIN, 1U);
    for (i = 0U; i < length; i++)
    {
        OLED_SendByte(data[i]);
    }
}

/**
  * @brief  设置 OLED 显示起始位置（页寻址模式）
  * @param  x 列地址（0~127）
  * @param  y 页地址（0~7）
  * @retval 无
  */
void OLED_SetPos(uint8_t x, uint8_t y)
{
    OLED_WR_Byte((uint8_t)(0xB0U + y), OLED_CMD);
    OLED_WR_Byte((uint8_t)(0x10U | ((x & 0xF0U) >> 4)), OLED_CMD);
    OLED_WR_Byte((uint8_t)(0x00U | (x & 0x0FU)), OLED_CMD);
}

/**
  * @brief  对 8 整除向下取整（支持负数坐标）
  * @param  value 输入坐标
  * @retval value / 8 的向下取整结果
  * @note   C 语言整数除法向零截断，负数时需额外修正。
  */
static int16_t OLED_DivFloor8(int16_t value)
{
    if (value >= 0)
    {
        return (int16_t)(value / 8);
    }

    return (int16_t)(-((-value + 7) / 8));
}

/**
  * @brief  在 GRAM 上绘制或清除一个点
  * @param  x 横坐标（0~127）
  * @param  y 纵坐标（0~63）
  * @param  fill 1-点亮，0-熄灭
  * @retval 无
  * @note   超出屏幕范围直接忽略；低 3 位为页内行号，bit0 对应页顶行。
  */
void OLED_DrawPoint(int16_t x, int16_t y, uint8_t fill)
{
    uint8_t page;
    uint8_t mask;

    if ((x < 0) || (x >= OLED_WIDTH) || (y < 0) || (y >= OLED_HEIGHT))
    {
        return;
    }

    page = (uint8_t)(y / 8);
    mask = (uint8_t)(1U << (y % 8));

    if (fill != 0U)
    {
        s_OledGram[page][x] |= mask;
    }
    else
    {
        s_OledGram[page][x] &= (uint8_t)~mask;
    }
}

/**
  * @brief  读取 GRAM 中指定点的状态
  * @param  x 横坐标（0~127）
  * @param  y 纵坐标（0~63）
  * @retval 1-点亮，0-熄灭或坐标越界
  */
uint8_t OLED_GetPoint(int16_t x, int16_t y)
{
    if ((x < 0) || (x >= OLED_WIDTH) || (y < 0) || (y >= OLED_HEIGHT))
    {
        return 0U;
    }

    return ((s_OledGram[y / 8][x] & (1U << (y % 8))) != 0U) ? 1U : 0U;
}

/**
  * @brief  将整屏 GRAM 刷新到 OLED 屏幕
  * @param  无
  * @retval 无
  * @note   参考江协科技 OLED V2.0 的显存架构，按页连续写 128 字节。
  */
void OLED_Update(void)
{
    uint8_t page;

    for (page = 0U; page < (OLED_HEIGHT / 8U); page++)
    {
        OLED_SetPos(0U, page);
        OLED_WriteData(s_OledGram[page], OLED_WIDTH);
    }
}

/**
  * @brief  将指定区域的 GRAM 刷新到 OLED 屏幕
  * @param  x 区域左上角横坐标，允许负数
  * @param  y 区域左上角纵坐标，允许负数
  * @param  width 区域宽度
  * @param  height 区域高度
  * @retval 无
  * @note   超出屏幕的部分自动裁剪；若只覆盖页的一部分，整页对应列会一起刷新。
  */
void OLED_UpdateArea(int16_t x, int16_t y, uint8_t width, uint8_t height)
{
    int16_t xStart;
    int16_t xEnd;
    int16_t pageStart;
    int16_t pageEnd;
    int16_t page;

    if ((width == 0U) || (height == 0U))
    {
        return;
    }

    xStart = x;
    xEnd = (int16_t)(x + width - 1U);
    pageStart = OLED_DivFloor8(y);
    pageEnd = OLED_DivFloor8((int16_t)(y + height - 1U));

    if (xStart < 0) { xStart = 0; }
    if (xEnd >= OLED_WIDTH) { xEnd = OLED_WIDTH - 1; }
    if (pageStart < 0) { pageStart = 0; }
    if (pageEnd >= (OLED_HEIGHT / 8U)) { pageEnd = (OLED_HEIGHT / 8U) - 1U; }
    if ((xStart > xEnd) || (pageStart > pageEnd))
    {
        return;
    }

    for (page = pageStart; page <= pageEnd; page++)
    {
        OLED_SetPos((uint8_t)xStart, (uint8_t)page);
        OLED_WriteData(&s_OledGram[page][xStart], (uint16_t)(xEnd - xStart + 1));
    }
}

/**
  * @brief  刷新整屏 GRAM（兼容旧接口）
  * @param  无
  * @retval 无
  * @note   等价于 OLED_Update。
  */
void OLED_RefreshGram(void)
{
    OLED_Update();
}

/**
  * @brief  清空整屏 GRAM
  * @param  无
  * @retval 无
  * @note   调用 OLED_Update 后屏幕才会真正清空。
  */
void OLED_Clear(void)
{
    Memory_Set(s_OledGram, 0U, sizeof(s_OledGram));
}

/**
  * @brief  清空指定区域的 GRAM
  * @param  x 区域左上角横坐标，允许负数
  * @param  y 区域左上角纵坐标，允许负数
  * @param  width 区域宽度
  * @param  height 区域高度
  * @retval 无
  * @note   超出屏幕的坐标会被忽略。
  */
void OLED_ClearArea(int16_t x, int16_t y, uint8_t width, uint8_t height)
{
    int16_t i;
    int16_t j;

    for (j = y; j < (int16_t)(y + height); j++)
    {
        for (i = x; i < (int16_t)(x + width); i++)
        {
            OLED_DrawPoint(i, j, 0U);
        }
    }
}

/**
  * @brief  反转整屏 GRAM
  * @param  无
  * @retval 无
  * @note   调用 OLED_Update 后生效。
  */
void OLED_Reverse(void)
{
    uint8_t page;
    uint8_t column;

    for (page = 0U; page < (OLED_HEIGHT / 8U); page++)
    {
        for (column = 0U; column < OLED_WIDTH; column++)
        {
            s_OledGram[page][column] = (uint8_t)~s_OledGram[page][column];
        }
    }
}

/**
  * @brief  反转指定区域的 GRAM
  * @param  x 区域左上角横坐标，允许负数
  * @param  y 区域左上角纵坐标，允许负数
  * @param  width 区域宽度
  * @param  height 区域高度
  * @retval 无
  * @note   逐点反转，越界坐标忽略。
  */
void OLED_ReverseArea(int16_t x, int16_t y, uint8_t width, uint8_t height)
{
    int16_t i;
    int16_t j;

    for (j = y; j < (int16_t)(y + height); j++)
    {
        for (i = x; i < (int16_t)(x + width); i++)
        {
            OLED_DrawPoint(i, j, (OLED_GetPoint(i, j) == 0U) ? 1U : 0U);
        }
    }
}

/**
  * @brief  开启 OLED 显示
  * @param  无
  * @retval 无
  */
void OLED_DisplayOn(void)
{
    OLED_WR_Byte(0x8DU, OLED_CMD);
    OLED_WR_Byte(0x14U, OLED_CMD);
    OLED_WR_Byte(0xAFU, OLED_CMD);
}

/**
  * @brief  关闭 OLED 显示
  * @param  无
  * @retval 无
  */
void OLED_DisplayOff(void)
{
    OLED_WR_Byte(0x8DU, OLED_CMD);
    OLED_WR_Byte(0x10U, OLED_CMD);
    OLED_WR_Byte(0xAEU, OLED_CMD);
}

/**
  * @brief  初始化 OLED 模块
  * @param  无
  * @retval 无
  * @note   PD11~PD14 为软件 SPI；初始化命令序列参考江协科技 OLED V2.0，
  *         方向由 OLED_ROTATE_180 决定：0 用 0xA1+0xC8，1 用 0xA0+0xC0（旋转 180）；
 *         GRAM 低位对应页顶行这一点不受方向影响。
  */
void OLED_Init(void)
{
    /* 初始化软件 SPI 引脚 */
    BSP_GPIO_Init(OLED_RST_PORT, OLED_RST_PIN, OUT_PP);
    BSP_GPIO_Init(OLED_DC_PORT, OLED_DC_PIN, OUT_PP);
    BSP_GPIO_Init(OLED_SCLK_PORT, OLED_SCLK_PIN, OUT_PP);
    BSP_GPIO_Init(OLED_SDIN_PORT, OLED_SDIN_PIN, OUT_PP);

    BSP_GPIO_WritePin(OLED_SCLK_PORT, OLED_SCLK_PIN, 1U);
    BSP_GPIO_WritePin(OLED_DC_PORT, OLED_DC_PIN, 1U);

    /* 复位：拉低 100ms 后释放 */
    BSP_GPIO_WritePin(OLED_RST_PORT, OLED_RST_PIN, 0U);
    DWT_DelayMs(100);
    BSP_GPIO_WritePin(OLED_RST_PORT, OLED_RST_PIN, 1U);
    DWT_DelayMs(100);

    /* SSD1306 初始化命令序列 */
    OLED_WR_Byte(0xAEU, OLED_CMD); /* 关闭显示 */
    OLED_WR_Byte(0xD5U, OLED_CMD); /* 时钟分频 */
    OLED_WR_Byte(0x80U, OLED_CMD);
    OLED_WR_Byte(0xA8U, OLED_CMD); /* 多路复用率 */
    OLED_WR_Byte(0x3FU, OLED_CMD);
    OLED_WR_Byte(0xD3U, OLED_CMD); /* 显示偏移 */
    OLED_WR_Byte(0x00U, OLED_CMD);
    OLED_WR_Byte(0x40U, OLED_CMD); /* 起始行 */

    /* 屏幕方向：A0/A1 决定左右，C0/C8 决定上下；两个都翻转即旋转 180 度。
       2026-11-28 用户要求整屏旋转 180 度，因此改用 0xA0 + 0xC0。
       注意这只是显示方向的映射，GRAM 里的像素排列不受影响。 */
#if OLED_ROTATE_180
    OLED_WR_Byte(0xA0U, OLED_CMD); /* 段重映射反向 -> 左右翻转 */
    OLED_WR_Byte(0xC0U, OLED_CMD); /* COM 扫描反向 -> 上下翻转 */
#else
    OLED_WR_Byte(0xA1U, OLED_CMD); /* 左右方向正常 */
    OLED_WR_Byte(0xC8U, OLED_CMD); /* 上下方向正常 */
#endif
    OLED_WR_Byte(0xDAU, OLED_CMD); /* COM 引脚配置 */
    OLED_WR_Byte(0x12U, OLED_CMD);

    OLED_WR_Byte(0x81U, OLED_CMD); /* 对比度 */
    OLED_WR_Byte(0xCFU, OLED_CMD);
    OLED_WR_Byte(0xD9U, OLED_CMD); /* 预充电周期 */
    OLED_WR_Byte(0xF1U, OLED_CMD);
    OLED_WR_Byte(0xDBU, OLED_CMD); /* VCOMH */
    OLED_WR_Byte(0x30U, OLED_CMD);

    OLED_WR_Byte(0xA4U, OLED_CMD); /* 全局显示开启 */
    OLED_WR_Byte(0xA6U, OLED_CMD); /* 正常显示 */
    OLED_WR_Byte(0x8DU, OLED_CMD); /* 电荷泵 */
    OLED_WR_Byte(0x14U, OLED_CMD);
    OLED_WR_Byte(0xAFU, OLED_CMD); /* 开启显示 */

    OLED_Clear();
    OLED_Update();
}

/**
  * @brief  显示一幅位图
  * @param  x 图像左上角横坐标，允许负数
  * @param  y 图像左上角纵坐标，允许负数
  * @param  width 图像宽度
  * @param  height 图像高度
  * @param  image 图像数据首地址，按列存放、每字节纵向 8 点
  * @retval 无
  * @note   支持非 8 对齐的 Y 偏移，先清空目标区域再按位或写入。
  */
void OLED_ShowImage(int16_t x, int16_t y, uint8_t width, uint8_t height, const uint8_t *image)
{
    uint8_t i;
    uint8_t j;
    uint8_t byteData;
    int16_t pageBase;
    int16_t shift;
    int16_t page;
    int16_t column;

    if ((image == NULL) || (width == 0U) || (height == 0U))
    {
        return;
    }

    OLED_ClearArea(x, y, width, height);

    pageBase = OLED_DivFloor8(y);
    shift = (int16_t)(y - pageBase * 8);

    for (j = 0U; j < (uint8_t)(((height - 1U) / 8U) + 1U); j++)
    {
        for (i = 0U; i < width; i++)
        {
            column = (int16_t)(x + i);
            if ((column < 0) || (column >= OLED_WIDTH))
            {
                continue;
            }

            byteData = image[j * width + i];
            page = (int16_t)(pageBase + j);
            if ((page >= 0) && (page < (OLED_HEIGHT / 8U)))
            {
                s_OledGram[page][column] |= (uint8_t)(byteData << shift);
            }
            if ((shift != 0) && ((page + 1) >= 0) && ((page + 1) < (OLED_HEIGHT / 8U)))
            {
                s_OledGram[page + 1][column] |= (uint8_t)(byteData >> (8 - shift));
            }
        }
    }
}

/**
  * @brief  显示一个 ASCII 字符
  * @param  x 左上角横坐标，允许负数
  * @param  y 左上角纵坐标，允许负数
  * @param  chr 字符，支持 0x20~0x7E
  * @param  fontSize 字号：OLED_FONT_8X16 或 OLED_FONT_6X8
  * @param  mode OLED_MODE_NORMAL-正常，OLED_MODE_REVERSE-反白
  * @retval 无
  * @note   非法字号或字符直接忽略；反白通过区域反转实现。
  */
void OLED_ShowCharEx(int16_t x, int16_t y, char chr, uint8_t fontSize, uint8_t mode)
{
    uint8_t index;
    uint8_t height;
    const uint8_t *font;

    index = (uint8_t)((uint8_t)chr - 0x20U);
    if (index >= 95U)
    {
        return;
    }

    if (fontSize == OLED_FONT_8X16)
    {
        font = s_OledFont8x16[index];
        height = 16U;
    }
    else if (fontSize == OLED_FONT_6X8)
    {
        font = s_OledFont6x8[index];
        height = 8U;
    }
    else
    {
        return;
    }

    OLED_ShowImage(x, y, fontSize, height, font);
    if (mode == OLED_MODE_REVERSE)
    {
        OLED_ReverseArea(x, y, fontSize, height);
    }
}

/**
  * @brief  显示一个 8x16 ASCII 字符（兼容旧接口）
  * @param  x 起始列坐标
  * @param  y 起始行坐标
  * @param  chr 字符
  * @param  mode 1-正常，0-反白
  * @retval 无
  */
void OLED_ShowChar(uint8_t x, uint8_t y, char chr, uint8_t mode)
{
    OLED_ShowCharEx((int16_t)x, (int16_t)y, chr, OLED_FONT_8X16, mode);
}

/**
  * @brief  在中文点阵表中查找一个 GB2312 双字节字符
  * @param  index 指向该汉字的首字节（调用方保证后面还有一字节）
  * @retval 32 字节字模首地址
  * @note   表尾一项的 Index 为空字符串，循环到此停止；
  *         此时返回的正是默认方框图形，长度不足时不会越界。
  */
static const uint8_t *OLED_CnFind(const char *index)
{
    uint16_t i = 0U;

    while (g_OledCnFont[i].Index[0] != '\0')
    {
        if ((g_OledCnFont[i].Index[0] == index[0]) &&
            (g_OledCnFont[i].Index[1] == index[1]))
        {
            return g_OledCnFont[i].Data;
        }

        i++;
    }

    return g_OledCnFont[i].Data;
}

/**
  * @brief  显示字符串，ASCII 与 GB2312 汉字混排
  * @param  x 起始横坐标，允许负数
  * @param  y 起始纵坐标，允许负数
  * @param  str 字符串首地址，源文件必须以 GBK 保存
  * @param  fontSize 字号：OLED_FONT_8X16 或 OLED_FONT_6X8
  * @retval 无
  * @note   8x16 字号下汉字占 16x16 像素并推进 16 列，ASCII 推进 8 列；
  *         6x8 字号放不下汉字，退化为 '?' 但保留 6 列字距。
  *         不在字库中的汉字显示为空心方框。不自动换行，调用者控制布局。
  */
void OLED_ShowStringEx(int16_t x, int16_t y, const char *str, uint8_t fontSize)
{
    int16_t offset = 0;
    uint8_t ch;

    if (str == NULL)
    {
        return;
    }

    while (*str != '\0')
    {
        ch = (uint8_t)*str;

        if (ch < 0x80U)
        {
            /* ASCII：0x20~0x7E 有字模，其余控制字符按空白推进字距 */
            if ((ch >= 0x20U) && (ch <= 0x7EU))
            {
                OLED_ShowCharEx((int16_t)(x + offset), y, (char)ch, fontSize,
                                OLED_MODE_NORMAL);
            }

            offset = (int16_t)(offset + fontSize);
            str++;
        }
        else
        {
            /* GB2312 双字节汉字：第二字节缺失说明字符串被截断 */
            if (*(str + 1) == '\0')
            {
                break;
            }

            if (fontSize == OLED_FONT_8X16)
            {
                OLED_ShowImage((int16_t)(x + offset), y, 16U, 16U, OLED_CnFind(str));
                offset = (int16_t)(offset + 16);
            }
            else
            {
                /* 6x8 字号塞不下 16x16 汉字，用 ? 占位保持字距 */
                OLED_ShowCharEx((int16_t)(x + offset), y, '?', fontSize,
                                OLED_MODE_NORMAL);
                offset = (int16_t)(offset + fontSize);
            }

            str += 2;
        }
    }
}

/**
  * @brief  显示 8x16 ASCII 字符串（兼容旧接口）
  * @param  x 起始列坐标
  * @param  y 起始行坐标
  * @param  str 字符串首地址
  * @retval 无
  */
void OLED_ShowString(uint8_t x, uint8_t y, const char *str)
{
    OLED_ShowStringEx((int16_t)x, (int16_t)y, str, OLED_FONT_8X16);
}

/**
  * @brief  计算整数次幂
  * @param  base 底数
  * @param  exponent 指数
  * @retval base 的 exponent 次方
  */
static uint32_t OLED_Pow(uint8_t base, uint8_t exponent)
{
    uint32_t result = 1U;

    while (exponent-- > 0U)
    {
        result *= base;
    }

    return result;
}

/**
  * @brief  显示无符号十进制整数（高位补 0）
  * @param  x 起始横坐标，允许负数
  * @param  y 起始纵坐标，允许负数
  * @param  num 待显示数字
  * @param  len 显示位数
  * @param  fontSize 字号
  * @retval 无
  */
void OLED_ShowNumEx(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize)
{
    uint8_t i;
    uint8_t digit;

    for (i = 0U; i < len; i++)
    {
        digit = (uint8_t)((num / OLED_Pow(10U, (uint8_t)(len - i - 1U))) % 10U);
        OLED_ShowCharEx((int16_t)(x + i * fontSize), y, (char)(digit + '0'), fontSize,
                        OLED_MODE_NORMAL);
    }
}

/**
  * @brief  显示 8x16 无符号整数（兼容旧接口）
  * @param  x 起始列坐标
  * @param  y 起始行坐标
  * @param  num 待显示数字
  * @param  len 显示位数
  * @retval 无
  */
void OLED_ShowNum(uint8_t x, uint8_t y, uint32_t num, uint8_t len)
{
    OLED_ShowNumEx((int16_t)x, (int16_t)y, num, len, OLED_FONT_8X16);
}

/**
  * @brief  显示有符号十进制整数
  * @param  x 起始横坐标
  * @param  y 起始纵坐标
  * @param  num 待显示数字
  * @param  len 数字位数（不含符号）
  * @param  fontSize 字号
  * @retval 无
  */
void OLED_ShowSignedNum(int16_t x, int16_t y, int32_t num, uint8_t len, uint8_t fontSize)
{
    uint32_t value;

    if (num >= 0)
    {
        OLED_ShowCharEx(x, y, '+', fontSize, OLED_MODE_NORMAL);
        value = (uint32_t)num;
    }
    else
    {
        OLED_ShowCharEx(x, y, '-', fontSize, OLED_MODE_NORMAL);
        value = (uint32_t)(-num);
    }

    OLED_ShowNumEx((int16_t)(x + fontSize), y, value, len, fontSize);
}

/**
  * @brief  显示十六进制无符号整数
  * @param  x 起始横坐标
  * @param  y 起始纵坐标
  * @param  num 待显示数字
  * @param  len 显示位数
  * @param  fontSize 字号
  * @retval 无
  */
void OLED_ShowHexNum(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize)
{
    uint8_t i;
    uint8_t digit;

    for (i = 0U; i < len; i++)
    {
        digit = (uint8_t)((num / OLED_Pow(16U, (uint8_t)(len - i - 1U))) % 16U);
        if (digit < 10U)
        {
            OLED_ShowCharEx((int16_t)(x + i * fontSize), y, (char)(digit + '0'), fontSize,
                            OLED_MODE_NORMAL);
        }
        else
        {
            OLED_ShowCharEx((int16_t)(x + i * fontSize), y, (char)(digit - 10U + 'A'), fontSize,
                            OLED_MODE_NORMAL);
        }
    }
}

/**
  * @brief  显示二进制无符号整数
  * @param  x 起始横坐标
  * @param  y 起始纵坐标
  * @param  num 待显示数字
  * @param  len 显示位数
  * @param  fontSize 字号
  * @retval 无
  */
void OLED_ShowBinNum(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize)
{
    uint8_t i;
    uint8_t digit;

    for (i = 0U; i < len; i++)
    {
        digit = (uint8_t)((num / OLED_Pow(2U, (uint8_t)(len - i - 1U))) % 2U);
        OLED_ShowCharEx((int16_t)(x + i * fontSize), y, (char)(digit + '0'), fontSize,
                        OLED_MODE_NORMAL);
    }
}

/**
  * @brief  显示浮点数
  * @param  x 起始横坐标
  * @param  y 起始纵坐标
  * @param  num 待显示数字
  * @param  intLen 整数位数
  * @param  fraLen 小数位数（四舍五入）
  * @param  fontSize 字号
  * @retval 无
  * @note   符号位单独占一个字符宽度，整数和小数均高位补 0。
  */
void OLED_ShowFloatNum(int16_t x, int16_t y, float num, uint8_t intLen, uint8_t fraLen,
                       uint8_t fontSize)
{
    uint32_t scale;
    uint32_t intPart;
    uint32_t fraPart;

    if (num >= 0.0f)
    {
        OLED_ShowCharEx(x, y, '+', fontSize, OLED_MODE_NORMAL);
    }
    else
    {
        OLED_ShowCharEx(x, y, '-', fontSize, OLED_MODE_NORMAL);
        num = -num;
    }

    intPart = (uint32_t)num;
    num -= (float)intPart;
    scale = OLED_Pow(10U, fraLen);
    fraPart = (uint32_t)(num * (float)scale + 0.5f);
    intPart += fraPart / scale;

    OLED_ShowNumEx((int16_t)(x + fontSize), y, intPart, intLen, fontSize);
    OLED_ShowCharEx((int16_t)(x + (int16_t)(intLen + 1U) * (int16_t)fontSize), y, '.', fontSize,
                    OLED_MODE_NORMAL);
    OLED_ShowNumEx((int16_t)(x + (int16_t)(intLen + 2U) * (int16_t)fontSize), y, fraPart,
                   fraLen, fontSize);
}

/**
  * @brief  格式化打印字符串到 OLED
  * @param  x 起始横坐标
  * @param  y 起始纵坐标
  * @param  fontSize 字号
  * @param  format printf 风格格式串
  * @param  ... 可变参数
  * @retval 无
  * @note   内部缓冲 128 字节，使用 vsnprintf 防止溢出。
  */
void OLED_Printf(int16_t x, int16_t y, uint8_t fontSize, const char *format, ...)
{
    char buffer[128];
    va_list args;

    if (format == NULL)
    {
        return;
    }

    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    OLED_ShowStringEx(x, y, buffer, fontSize);
}

/**
  * @brief  返回整数绝对值
  * @param  value 输入值
  * @retval 绝对值
  */
static int16_t OLED_Abs(int16_t value)
{
    return (value >= 0) ? value : (int16_t)(-value);
}

/**
  * @brief  绘制直线
  * @param  x0 起点横坐标
  * @param  y0 起点纵坐标
  * @param  x1 终点横坐标
  * @param  y1 终点纵坐标
  * @param  fill 1-点亮，0-熄灭
  * @retval 无
  * @note   使用 Bresenham 算法，避免浮点运算。
  */
void OLED_DrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t fill)
{
    int16_t dx = OLED_Abs((int16_t)(x1 - x0));
    int16_t dy = OLED_Abs((int16_t)(y1 - y0));
    int16_t sx = (x0 < x1) ? 1 : -1;
    int16_t sy = (y0 < y1) ? 1 : -1;
    int16_t err = dx - dy;
    int16_t err2;

    while (1)
    {
        OLED_DrawPoint(x0, y0, fill);
        if ((x0 == x1) && (y0 == y1))
        {
            break;
        }

        err2 = (int16_t)(2 * err);
        if (err2 > -dy)
        {
            err = (int16_t)(err - dy);
            x0 = (int16_t)(x0 + sx);
        }
        if (err2 < dx)
        {
            err = (int16_t)(err + dx);
            y0 = (int16_t)(y0 + sy);
        }
    }
}

/**
  * @brief  绘制矩形
  * @param  x 左上角横坐标
  * @param  y 左上角纵坐标
  * @param  width 宽度
  * @param  height 高度
  * @param  fill 1-填充，0-仅边框
  * @retval 无
  */
void OLED_DrawRectangle(int16_t x, int16_t y, uint8_t width, uint8_t height, uint8_t fill)
{
    int16_t right = (int16_t)(x + width - 1U);
    int16_t bottom = (int16_t)(y + height - 1U);
    int16_t row;

    if ((width == 0U) || (height == 0U))
    {
        return;
    }

    if (fill != 0U)
    {
        for (row = y; row <= bottom; row++)
        {
            OLED_DrawLine(x, row, right, row, fill);
        }
    }
    else
    {
        OLED_DrawLine(x, y, right, y, fill);
        OLED_DrawLine(x, bottom, right, bottom, fill);
        OLED_DrawLine(x, y, x, bottom, fill);
        OLED_DrawLine(right, y, right, bottom, fill);
    }
}

/**
  * @brief  绘制圆
  * @param  x 圆心横坐标
  * @param  y 圆心纵坐标
  * @param  radius 半径
  * @param  fill 1-填充，0-仅轮廓
  * @retval 无
  * @note   使用中点画圆算法；填充模式按扫描线绘制。
  */
void OLED_DrawCircle(int16_t x, int16_t y, uint8_t radius, uint8_t fill)
{
    int16_t cx = 0;
    int16_t cy = (int16_t)radius;
    int16_t d = (int16_t)(1U - radius);

    while (cx <= cy)
    {
        if (fill != 0U)
        {
            OLED_DrawLine((int16_t)(x - cx), (int16_t)(y - cy), (int16_t)(x + cx),
                          (int16_t)(y - cy), fill);
            OLED_DrawLine((int16_t)(x - cx), (int16_t)(y + cy), (int16_t)(x + cx),
                          (int16_t)(y + cy), fill);
            OLED_DrawLine((int16_t)(x - cy), (int16_t)(y - cx), (int16_t)(x - cy),
                          (int16_t)(y + cx), fill);
            OLED_DrawLine((int16_t)(x + cy), (int16_t)(y - cx), (int16_t)(x + cy),
                          (int16_t)(y + cx), fill);
        }
        else
        {
            OLED_DrawPoint((int16_t)(x + cx), (int16_t)(y + cy), fill);
            OLED_DrawPoint((int16_t)(x - cx), (int16_t)(y + cy), fill);
            OLED_DrawPoint((int16_t)(x + cx), (int16_t)(y - cy), fill);
            OLED_DrawPoint((int16_t)(x - cx), (int16_t)(y - cy), fill);
            OLED_DrawPoint((int16_t)(x + cy), (int16_t)(y + cx), fill);
            OLED_DrawPoint((int16_t)(x - cy), (int16_t)(y + cx), fill);
            OLED_DrawPoint((int16_t)(x + cy), (int16_t)(y - cx), fill);
            OLED_DrawPoint((int16_t)(x - cy), (int16_t)(y - cx), fill);
        }

        if (d < 0)
        {
            d = (int16_t)(d + 2 * cx + 3);
        }
        else
        {
            d = (int16_t)(d + 2 * (cx - cy) + 5);
            cy--;
        }
        cx++;
    }
}


/**
  * @brief  判断点是否在多边形内部（射线法）
  * @param  nvert 顶点个数
  * @param  vertx verty 顶点坐标数组
  * @param  testx testy 待判定的点
  * @retval 1 在内部，0 在外部
  * @note   算法由 W. Randolph Franklin 提出。调用方需保证相邻顶点纵坐标不同，
  *         否则 (verty[j] - verty[i]) 会除零；三角形填充时由 pnpoly 的
  *         前置条件天然满足。
  */
static uint8_t OLED_Pnpoly(uint8_t nvert, const int16_t *vertx, const int16_t *verty,
                           int16_t testx, int16_t testy)
{
    uint8_t i;
    uint8_t j;
    uint8_t c = 0U;

    for (i = 0U, j = (uint8_t)(nvert - 1U); i < nvert; j = i++)
    {
        if (((verty[i] > testy) != (verty[j] > testy)) &&
            (testx < (int16_t)((vertx[j] - vertx[i]) * (testy - verty[i]) /
                               (verty[j] - verty[i]) + vertx[i])))
        {
            c = (uint8_t)((c == 0U) ? 1U : 0U);
        }
    }

    return c;
}

/**
  * @brief  判断相对圆心的偏移是否落在角度扇区内
  * @param  dx dy 相对圆心的偏移，屏幕坐标 y 向下为正
  * @param  startAngle endAngle 起止角，范围 -180~180，
  *         水平向右为 0 度，顺时针为正，向上为负
  * @retval 1 在扇区内，0 不在
  */
static uint8_t OLED_IsInAngle(int16_t dx, int16_t dy, int16_t startAngle, int16_t endAngle)
{
    int16_t pointAngle;

    if ((dx == 0) && (dy == 0))
    {
        return 1U;
    }

    pointAngle = (int16_t)(atan2f((float)dy, (float)dx) * 57.29578f);

    if (startAngle < endAngle)
    {
        return ((pointAngle >= startAngle) && (pointAngle <= endAngle)) ? 1U : 0U;
    }

    return ((pointAngle >= startAngle) || (pointAngle <= endAngle)) ? 1U : 0U;
}

/**
  * @brief  画三角形
  * @param  x0 y0 x1 y1 x2 y2 三个顶点
  * @param  fill 1-填充，0-只画轮廓
  * @retval 无
  * @note   填充用外接矩形逐点做点在多边形内判定，坐标先裁剪到屏幕范围，
  *         避免顶点在屏幕外时做无意义的大范围扫描。
  */
void OLED_DrawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                       int16_t x2, int16_t y2, uint8_t fill)
{
    int16_t minx = x0;
    int16_t miny = y0;
    int16_t maxx = x0;
    int16_t maxy = y0;
    int16_t i;
    int16_t j;
    int16_t vx[3];
    int16_t vy[3];

    vx[0] = x0;
    vx[1] = x1;
    vx[2] = x2;
    vy[0] = y0;
    vy[1] = y1;
    vy[2] = y2;

    if (fill == 0U)
    {
        OLED_DrawLine(x0, y0, x1, y1, 1U);
        OLED_DrawLine(x0, y0, x2, y2, 1U);
        OLED_DrawLine(x1, y1, x2, y2, 1U);
        return;
    }

    if (x1 < minx) { minx = x1; }
    if (x2 < minx) { minx = x2; }
    if (y1 < miny) { miny = y1; }
    if (y2 < miny) { miny = y2; }
    if (x1 > maxx) { maxx = x1; }
    if (x2 > maxx) { maxx = x2; }
    if (y1 > maxy) { maxy = y1; }
    if (y2 > maxy) { maxy = y2; }

    if (minx < 0) { minx = 0; }
    if (miny < 0) { miny = 0; }
    if (maxx > (int16_t)(OLED_WIDTH - 1U)) { maxx = (int16_t)(OLED_WIDTH - 1U); }
    if (maxy > (int16_t)(OLED_HEIGHT - 1U)) { maxy = (int16_t)(OLED_HEIGHT - 1U); }

    for (i = minx; i <= maxx; i++)
    {
        for (j = miny; j <= maxy; j++)
        {
            if (OLED_Pnpoly(3U, vx, vy, i, j) != 0U)
            {
                OLED_DrawPoint(i, j, 1U);
            }
        }
    }
}

/**
  * @brief  画椭圆
  * @param  cx cy 圆心
  * @param  a b 横半轴与纵半轴长度
  * @param  fill 1-填充，0-只画轮廓
  * @retval 无
  * @note   中点椭圆算法，分上下两段推进。半轴为 0 时直接返回，避免除零。
  */
void OLED_DrawEllipse(int16_t cx, int16_t cy, uint8_t a, uint8_t b, uint8_t fill)
{
    int16_t x = 0;
    int16_t y = (int16_t)b;
    int16_t j;
    float   d1;
    float   d2;
    float   fa;
    float   fb;

    if ((a == 0U) || (b == 0U))
    {
        return;
    }

    fa = (float)a;
    fb = (float)b;

    d1 = (fb * fb) + (fa * fa * (0.5f - fb));

    if (fill != 0U)
    {
        for (j = (int16_t)(-y); j <= y; j++)
        {
            OLED_DrawPoint(cx, (int16_t)(cy + j), 1U);
        }
    }

    OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy + y), 1U);
    OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy + y), 1U);
    OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy - y), 1U);
    OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy - y), 1U);

    while ((fb * fb * (float)(x + 1)) < (fa * fa * ((float)y - 0.5f)))
    {
        if (d1 <= 0.0f)
        {
            d1 += fb * fb * (2.0f * (float)x + 3.0f);
        }
        else
        {
            d1 += (fb * fb * (2.0f * (float)x + 3.0f)) +
                  (fa * fa * (-2.0f * (float)y + 2.0f));
            y--;
        }
        x++;

        if (fill != 0U)
        {
            for (j = (int16_t)(-y); j <= y; j++)
            {
                OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy + j), 1U);
                OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy + j), 1U);
            }
        }

        OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy + y), 1U);
        OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy + y), 1U);
        OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy - y), 1U);
        OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy - y), 1U);
    }

    d2 = (fb * fb * ((float)x + 0.5f) * ((float)x + 0.5f)) +
         (fa * fa * ((float)y - 1.0f) * ((float)y - 1.0f)) - (fa * fa * fb * fb);

    while (y > 0)
    {
        if (d2 <= 0.0f)
        {
            d2 += (fb * fb * (2.0f * (float)x + 2.0f)) +
                  (fa * fa * (-2.0f * (float)y + 3.0f));
            x++;
        }
        else
        {
            d2 += fa * fa * (-2.0f * (float)y + 3.0f);
        }
        y--;

        if (fill != 0U)
        {
            for (j = (int16_t)(-y); j <= y; j++)
            {
                OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy + j), 1U);
                OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy + j), 1U);
            }
        }

        OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy + y), 1U);
        OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy + y), 1U);
        OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy - y), 1U);
        OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy - y), 1U);
    }
}

/**
  * @brief  画圆弧或扇形
  * @param  cx cy 圆心
  * @param  radius 半径
  * @param  startAngle endAngle 起止角，范围 -180~180，
  *         水平向右为 0 度，顺时针为正，向上为负
  * @param  fill 1-填充成扇形，0-只画弧线
  * @retval 无
  * @note   在画圆的中点算法基础上，对每个候选点先做角度判定再落点。
  *         填充时用竖线扫描，比逐点判定快。
  */
void OLED_DrawArc(int16_t cx, int16_t cy, uint8_t radius,
                  int16_t startAngle, int16_t endAngle, uint8_t fill)
{
    int16_t x = 0;
    int16_t y = (int16_t)radius;
    int16_t d = (int16_t)(1 - (int16_t)radius);
    int16_t j;

    if (radius == 0U)
    {
        return;
    }

    while (x <= y)
    {
        if (fill != 0U)
        {
            for (j = (int16_t)(-y); j <= y; j++)
            {
                if (OLED_IsInAngle(x, j, startAngle, endAngle) != 0U)
                {
                    OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy + j), 1U);
                }
                if (OLED_IsInAngle((int16_t)(-x), j, startAngle, endAngle) != 0U)
                {
                    OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy + j), 1U);
                }
            }

            for (j = (int16_t)(-x); j <= x; j++)
            {
                if (OLED_IsInAngle(y, j, startAngle, endAngle) != 0U)
                {
                    OLED_DrawPoint((int16_t)(cx + y), (int16_t)(cy + j), 1U);
                }
                if (OLED_IsInAngle((int16_t)(-y), j, startAngle, endAngle) != 0U)
                {
                    OLED_DrawPoint((int16_t)(cx - y), (int16_t)(cy + j), 1U);
                }
            }
        }
        else
        {
            if (OLED_IsInAngle(x, y, startAngle, endAngle) != 0U)
            {
                OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy + y), 1U);
            }
            if (OLED_IsInAngle((int16_t)(-x), y, startAngle, endAngle) != 0U)
            {
                OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy + y), 1U);
            }
            if (OLED_IsInAngle(x, (int16_t)(-y), startAngle, endAngle) != 0U)
            {
                OLED_DrawPoint((int16_t)(cx + x), (int16_t)(cy - y), 1U);
            }
            if (OLED_IsInAngle((int16_t)(-x), (int16_t)(-y), startAngle, endAngle) != 0U)
            {
                OLED_DrawPoint((int16_t)(cx - x), (int16_t)(cy - y), 1U);
            }
            if (OLED_IsInAngle(y, x, startAngle, endAngle) != 0U)
            {
                OLED_DrawPoint((int16_t)(cx + y), (int16_t)(cy + x), 1U);
            }
            if (OLED_IsInAngle((int16_t)(-y), x, startAngle, endAngle) != 0U)
            {
                OLED_DrawPoint((int16_t)(cx - y), (int16_t)(cy + x), 1U);
            }
            if (OLED_IsInAngle(y, (int16_t)(-x), startAngle, endAngle) != 0U)
            {
                OLED_DrawPoint((int16_t)(cx + y), (int16_t)(cy - x), 1U);
            }
            if (OLED_IsInAngle((int16_t)(-y), (int16_t)(-x), startAngle, endAngle) != 0U)
            {
                OLED_DrawPoint((int16_t)(cx - y), (int16_t)(cy - x), 1U);
            }
        }

        if (d < 0)
        {
            d = (int16_t)(d + 2 * x + 3);
        }
        else
        {
            d = (int16_t)(d + 2 * (x - y) + 5);
            y--;
        }
        x++;
    }
}
