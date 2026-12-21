#ifndef __BSP_OLED_CN_H
#define __BSP_OLED_CN_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 16x16 汉字字模单元
 *
 * 数据格式与 ASCII 字模保持一致：纵向 8 点、低位在上、先左后右。
 *   Data[0..15]  上半页的 16 列，每字节 bit0 是该列最上面的像素
 *   Data[16..31] 下半页的 16 列
 * 整个 32 字节可以直接交给 OLED_ShowImage(x, y, 16, 16, Data) 显示。
 *
 * Index 是 GB2312 双字节索引加结束符；数组末尾放一项空索引，
 * 既作为查找结束标记，也作为未收录汉字时的默认图形（空心方框）。
 *
 * 本表由 Project/CMake/gen_cn_font.py 自动生成，不要手改。
 * 增删字不需要改脚本：它扫 User 目录下的 .c / .h 双引号字面量，
 * 外加 EXTRA_SCAN 里列的驱动层文件（当前是 bsp_arm.c），
 * 只收 ord(ch) > 0x7F 的字符。改完上屏文案重跑脚本即可。
 */

/**
  * @brief  中文点阵字模结构：字符编码与字模数据
  */
typedef struct
{
    uint8_t Data[32];
    char    Index[3];
} ChineseCell_t;

extern const ChineseCell_t g_OledCnFont[];
extern const uint16_t      g_OledCnFontCount;

#ifdef __cplusplus
}
#endif

#endif /* __BSP_OLED_CN_H */
