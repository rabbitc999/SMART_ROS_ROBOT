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
/**
  * @brief  初始化 OLED 显示屏（I2C/SPI 与显存）
  * @return 无返回值
  */
void OLED_Init(void);
/**
  * @brief  把显存刷新到屏幕
  * @return 无返回值
  */
void OLED_Update(void);
/**
  * @brief  只刷新显存的指定矩形区域
  * @param  x 区域左上角 x
  * @param  y 区域左上角 y
  * @param  width 宽度
  * @param  height 高度
  * @return 无返回值
  */
void OLED_UpdateArea(int16_t x, int16_t y, uint8_t width, uint8_t height);
/**
  * @brief  刷新整屏显存（兼容旧接口，等价 OLED_Update）
  * @return 无返回值
  */
void OLED_RefreshGram(void); /* 兼容旧接口，等价于 OLED_Update */
/**
  * @brief  打开 OLED 显示
  * @return 无返回值
  */
void OLED_DisplayOn(void);
/**
  * @brief  关闭 OLED 显示
  * @return 无返回值
  */
void OLED_DisplayOff(void);

/* 底层时序与光标位置 */
/**
  * @brief  向 OLED 写一个字节（dat=数据/cmd=命令）
  * @param  dat 数据字节
  * @param  cmd 0=命令，1=数据
  * @return 无返回值
  */
void OLED_WR_Byte(uint8_t dat, uint8_t cmd);
/**
  * @brief  向 OLED 连续写入数据
  * @param  data 数据缓冲区
  * @param  length 字节数
  * @return 无返回值
  */
void OLED_WriteData(uint8_t *data, uint16_t length);
/**
  * @brief  设置后续写显存的起始页/列位置
  * @param  x 列地址
  * @param  y 页地址
  * @return 无返回值
  */
void OLED_SetPos(uint8_t x, uint8_t y);

/* 显存控制 */
/**
  * @brief  清空整屏显存
  * @return 无返回值
  */
void OLED_Clear(void);
/**
  * @brief  清空显存指定矩形区域
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  width 宽度
  * @param  height 高度
  * @return 无返回值
  */
void OLED_ClearArea(int16_t x, int16_t y, uint8_t width, uint8_t height);
/**
  * @brief  整屏反白显示
  * @return 无返回值
  */
void OLED_Reverse(void);
/**
  * @brief  对显存指定矩形区域反白
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  width 宽度
  * @param  height 高度
  * @return 无返回值
  */
void OLED_ReverseArea(int16_t x, int16_t y, uint8_t width, uint8_t height);

/* 绘图接口 */
/**
  * @brief  在显存画一个点
  * @param  x x 坐标
  * @param  y y 坐标
  * @param  fill 1=点亮，0=熄灭
  * @return 无返回值
  */
void OLED_DrawPoint(int16_t x, int16_t y, uint8_t fill);
/**
  * @brief  读取显存某点的亮灭状态
  * @param  x x 坐标
  * @param  y y 坐标
  * @return 1=点亮，0=熄灭
  */
uint8_t OLED_GetPoint(int16_t x, int16_t y);
/**
  * @brief  用 Bresenham 算法画一条线段
  * @param  x0 起点 x
  * @param  y0 起点 y
  * @param  x1 终点 x
  * @param  y1 终点 y
  * @param  fill 1=点亮，0=熄灭
  * @return 无返回值
  */
void OLED_DrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t fill);
/**
  * @brief  画矩形框或填充矩形
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  width 宽度
  * @param  height 高度
  * @param  fill 1=填充，0=仅边框
  * @return 无返回值
  */
void OLED_DrawRectangle(int16_t x, int16_t y, uint8_t width, uint8_t height, uint8_t fill);
/**
  * @brief  画圆或填充圆
  * @param  x 圆心 x
  * @param  y 圆心 y
  * @param  radius 半径
  * @param  fill 1=填充，0=仅边框
  * @return 无返回值
  */
void OLED_DrawCircle(int16_t x, int16_t y, uint8_t radius, uint8_t fill);
/**
  * @brief  画三角形或填充三角形
  * @param  x0 顶点0 x
  * @param  y0 顶点0 y
  * @param  x1 顶点1 x
  * @param  y1 顶点1 y
  * @param  x2 顶点2 x
  * @param  y2 顶点2 y
  * @param  fill 1=填充，0=仅边框
  * @return 无返回值
  */
void OLED_DrawTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1,
                       int16_t x2, int16_t y2, uint8_t fill);
/**
  * @brief  画椭圆或填充椭圆
  * @param  cx 圆心 x
  * @param  cy 圆心 y
  * @param  a 长半轴
  * @param  b 短半轴
  * @param  fill 1=填充，0=仅边框
  * @return 无返回值
  */
void OLED_DrawEllipse(int16_t cx, int16_t cy, uint8_t a, uint8_t b, uint8_t fill);
/**
  * @brief  画圆弧
  * @param  cx 圆心 x
  * @param  cy 圆心 y
  * @param  radius 半径
  * @param  startAngle 起始角
  * @param  endAngle 结束角
  * @param  fill 1=点亮，0=熄灭
  * @return 无返回值
  */
void OLED_DrawArc(int16_t cx, int16_t cy, uint8_t radius,
                  int16_t startAngle, int16_t endAngle, uint8_t fill);
/**
  * @brief  在指定位置显示一幅点阵图像
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  width 宽度
  * @param  height 高度
  * @param  image 点阵数据
  * @return 无返回值
  */
void OLED_ShowImage(int16_t x, int16_t y, uint8_t width, uint8_t height, const uint8_t *image);

/* 字符与字符串显示 */
/**
  * @brief  显示单个 ASCII 字符（兼容旧接口，固定字号）
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  chr 待显示字符
  * @param  mode 1=反白，0=正常
  * @return 无返回值
  */
void OLED_ShowChar(uint8_t x, uint8_t y, char chr, uint8_t mode); /* 兼容旧接口：固定 8x16 */
/**
  * @brief  以指定字号显示单个字符
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  chr 待显示字符
  * @param  fontSize 字号
  * @param  mode 1=反白，0=正常
  * @return 无返回值
  */
void OLED_ShowCharEx(int16_t x, int16_t y, char chr, uint8_t fontSize, uint8_t mode);
/**
  * @brief  显示 ASCII 字符串（兼容旧接口，固定字号）
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  str 待显示字符串
  * @return 无返回值
  */
void OLED_ShowString(uint8_t x, uint8_t y, const char *str); /* 兼容旧接口：固定 8x16 */
/**
  * @brief  以指定字号显示字符串（支持中英文混排）
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  str 待显示字符串
  * @param  fontSize 字号
  * @return 无返回值
  */
void OLED_ShowStringEx(int16_t x, int16_t y, const char *str, uint8_t fontSize);
/**
  * @brief  显示无符号整数（兼容旧接口，固定字号）
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  num 待显示数值
  * @param  len 显示位数
  * @return 无返回值
  */
void OLED_ShowNum(uint8_t x, uint8_t y, uint32_t num, uint8_t len); /* 兼容旧接口：固定 8x16 */
/**
  * @brief  以指定字号显示无符号整数
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  num 待显示数值
  * @param  len 显示位数
  * @param  fontSize 字号
  * @return 无返回值
  */
void OLED_ShowNumEx(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize);
/**
  * @brief  以指定字号显示有符号整数
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  num 待显示数值
  * @param  len 显示位数
  * @param  fontSize 字号
  * @return 无返回值
  */
void OLED_ShowSignedNum(int16_t x, int16_t y, int32_t num, uint8_t len, uint8_t fontSize);
/**
  * @brief  以指定字号显示十六进制数
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  num 待显示数值
  * @param  len 显示位数
  * @param  fontSize 字号
  * @return 无返回值
  */
void OLED_ShowHexNum(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize);
/**
  * @brief  以指定字号显示二进制数
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  num 待显示数值
  * @param  len 显示位数
  * @param  fontSize 字号
  * @return 无返回值
  */
void OLED_ShowBinNum(int16_t x, int16_t y, uint32_t num, uint8_t len, uint8_t fontSize);
/**
  * @brief  以指定字号显示浮点数
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  num 待显示数值
  * @param  intLen 整数位数
  * @param  fraLen 小数位数
  * @param  fontSize 字号
  * @return 无返回值
  */
void OLED_ShowFloatNum(int16_t x, int16_t y, float num, uint8_t intLen, uint8_t fraLen, uint8_t fontSize);
/**
  * @brief  格式化字符串并显示到 OLED
  * @param  x 左上角 x
  * @param  y 左上角 y
  * @param  fontSize 字号
  * @param  format 格式字符串
  * @return 无返回值
  */
void OLED_Printf(int16_t x, int16_t y, uint8_t fontSize, const char *format, ...);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_OLED_H */
