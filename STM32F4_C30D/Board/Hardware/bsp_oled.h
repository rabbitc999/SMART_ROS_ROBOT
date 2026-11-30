#ifndef __BSP_OLED_H
#define __BSP_OLED_H

#include "bsp_system.h"

#ifdef __cplusplus
extern "C" {
#endif

/* OLED 屏幕参数（SSD1306，128x64） */
#define OLED_WIDTH  128U
#define OLED_HEIGHT 64U

/* 写入类型：命令 / 数据 */
#define OLED_CMD    0U
#define OLED_DATA   1U

/* 字号：参数值同时作为字符横向步进宽度 */
#define OLED_FONT_8X16 8U
#define OLED_FONT_6X8  6U

/* 显示模式：正常 / 反白 */
#define OLED_MODE_NORMAL  1U
#define OLED_MODE_REVERSE 0U

/* 初始化与显示控制 */
void OLED_Init(void);
void OLED_Update(void);
void OLED_UpdateArea(int16_t x, int16_t y, uint8_t width, uint8_t height);
void OLED_RefreshGram(void); /* 兼容旧接口，等价于 OLED_Update */
void OLED_DisplayOn(void);
void OLED_DisplayOff(void);

/* 底层时序与光标位置 */
void OLED_WR_Byte(uint8_t dat, uint8_t cmd);
void OLED_WriteData(uint8_t *data, uint16_t length);
void OLED_SetPos(uint8_t x, uint8_t y);

/* 显存控制 */
void OLED_Clear(void);
void OLED_ClearArea(int16_t x, int16_t y, uint8_t width, uint8_t height);
void OLED_Reverse(void);
void OLED_ReverseArea(int16_t x, int16_t y, uint8_t width, uint8_t height);

/* 绘图接口 */
void OLED_DrawPoint(int16_t x, int16_t y, uint8_t fill);
uint8_t OLED_GetPoint(int16_t x, int16_t y);
void OLED_DrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t fill);
void OLED_DrawRectangle(int16_t x, int16_t y, uint8_t width, uint8_t height, uint8_t fill);
void OLED_DrawCircle(int16_t x, int16_t y, uint8_t radius, uint8_t fill);
void OLED_DrawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                       int16_t x2, int16_t y2, uint8_t fill);
void OLED_DrawEllipse(int16_t cx, int16_t cy, uint8_t a, uint8_t b, uint8_t fill);
void OLED_DrawArc(int16_t cx, int16_t cy, uint8_t radius,
                  int16_t startAngle, int16_t endAngle, uint8_t fill);
void OLED_ShowImage(int16_t x, int16_t y, uint8_t width, uint8_t height, const uint8_t *image);

/* 字符与字符串显示 */
void OLED_ShowChar(uint8_t x, uint8_t y, char chr, uint8_t mode); /* 兼容旧接口：固定 8x16 */
void OLED_ShowCharEx(int16_t x, int16_t y, char chr, uint8_t fontSize, uint8_t mode);
void OLED_ShowString(uint8_t x, uint8_t y, const char *str); /* 兼容旧接口：固定 8x16 */
void OLED_ShowStringEx(int16_t x, int16_t y, const char *str, uint8_t fontSize);
void OLED_ShowNum(uint8_t x, uint8_t y, uint32_t num, uint8_t len); /* 兼容旧接口：固定 8x16 */
void OLED_ShowNumEx(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize);
void OLED_ShowSignedNum(int16_t x, int16_t y, int32_t num, uint8_t len, uint8_t fontSize);
void OLED_ShowHexNum(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize);
void OLED_ShowBinNum(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize);
void OLED_ShowFloatNum(int16_t x, int16_t y, float num, uint8_t intLen, uint8_t fraLen, uint8_t fontSize);
void OLED_Printf(int16_t x, int16_t y, uint8_t fontSize, const char *format, ...);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_OLED_H */
