/**
  * @file oled_capture.c
  * @brief 把 OLED 显存导出成 BMP 图片（宿主机工具）
  *
  * 直接链接固件里真实的 Board/Hardware/bsp_oled.c 与 User/gui_page.c，
  * 调用页面 draw 回调把界面画进 s_OledGram，再逐像素读出来写成 24 位 BMP。
  *
  * 这样做的价值：改 UI 布局不用烧板子、不用拍照，跑一遍就能看到 128x64
  * 的真实渲染结果。
  *
  * 用法：
  *   oled_capture                      导出全部页面到 ./out/
  *   oled_capture <outdir>             指定输出目录
  *   oled_capture --scale 3            放大 3 倍（便于肉眼看小字）
  *   oled_capture --list               只列出页面名，不导出
  *
  * 输出：<outdir>/<index>-<page>.bmp
  *   - 24 位 BMP，未压缩，与任何看图软件兼容
  *   - 白 = 点亮像素，黑 = 熄灭（与 OLED 实际观感一致）
  *   - 默认 1:1（128x64），--scale N 放大成 (128N)x(64N) 且保持像素锐利
  */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "bsp_oled.h"
/* gui_page.c 里用到 ArmStatus_T / ARM_X_MIN_MM 等符号，但它自己的 include
 * 列表没有 bsp_arm.h（固件里是 bsp_system.h 间接带进来的）。宿主机版
 * bsp_system.h 是精简的，所以这里显式补上。 */
#include "bsp_arm.h"
#include "gui.h"
#include "gui_page.h"

/* ------------------------------------------------------------------ */
/* 像素读取                                                            */
/* ------------------------------------------------------------------ */

/* 取显存中一个像素。走 OLED_GetPoint() 而不是直接摸 s_OledGram，
 * 因为它是 bsp_oled.c 的 static 成员，外部不可见。 */
/**
 * @brief  读取显存中一个像素（经 OLED_GetPoint 访问静态显存）
 * @param  x X 坐标
 * @param  y Y 坐标
 * @retval 像素值
 */
static uint8_t GramPixel(int x, int y)
{
    return OLED_GetPoint((int16_t)x, (int16_t)y);
}

/* ------------------------------------------------------------------ */
/* BMP 写出                                                            */
/* ------------------------------------------------------------------ */

/**
  * @brief 写 24 位未压缩 BMP
  * @param path   输出路径
  * @param scale  放大倍数（>=1）
  * @retval 0 成功，-1 失败
  * @note  BMP 每行按 4 字节对齐，且像素是 BGR 顺序、行序自下而上。
  */
static int WriteBmp(const char *path, int scale)
{
    const int w = (int)OLED_WIDTH * scale;
    const int h = (int)OLED_HEIGHT * scale;
    const int rowBytes = ((w * 3) + 3) & ~3;   /* 每行按 4 字节对齐 */
    const int dataBytes = rowBytes * h;
    const int fileBytes = 54 + dataBytes;
    FILE *fp;
    uint8_t header[54];
    uint8_t *row;
    int x, y, sx, sy;

    row = (uint8_t *)malloc((size_t)rowBytes);
    if (row == NULL) return -1;

    fp = fopen(path, "wb");
    if (fp == NULL) { free(row); return -1; }

    /* 整个头先清零，再逐字段填非零值。
     * 之前是逐字节手写 header[n] = 0，字段一多就漏/错位，
     * 导致 biCompression 读出 0x60000000——BMP 头字段之间没有对齐余量。 */
    memset(header, 0, sizeof(header));

    /* ---- BMP 文件头（14 字节） ---- */
    header[0]  = 'B';
    header[1]  = 'M';
    header[2]  = (uint8_t)(fileBytes & 0xFF);
    header[3]  = (uint8_t)((fileBytes >> 8) & 0xFF);
    header[4]  = (uint8_t)((fileBytes >> 16) & 0xFF);
    header[5]  = (uint8_t)((fileBytes >> 24) & 0xFF);
    header[10] = 54;                            /* 像素数据偏移，6..9 保持 0 */

    /* ---- DIB 头（40 字节，BITMAPINFOHEADER） ---- */
    header[14] = 40;                            /* biSize，15..17 保持 0 */
    header[18] = (uint8_t)(w & 0xFF);           /* biWidth */
    header[19] = (uint8_t)((w >> 8) & 0xFF);
    header[20] = (uint8_t)((w >> 16) & 0xFF);
    header[21] = (uint8_t)((w >> 24) & 0xFF);
    header[22] = (uint8_t)(h & 0xFF);           /* biHeight */
    header[23] = (uint8_t)((h >> 8) & 0xFF);
    header[24] = (uint8_t)((h >> 16) & 0xFF);
    header[25] = (uint8_t)((h >> 24) & 0xFF);
    header[26] = 1;                             /* biPlanes，27 保持 0 */
    header[28] = 24;                            /* biBitCount，29 保持 0 */
    /* 30..33 biCompression = 0（不压缩）*/
    header[34] = (uint8_t)(dataBytes & 0xFF);   /* biSizeImage */
    header[35] = (uint8_t)((dataBytes >> 8) & 0xFF);
    header[36] = (uint8_t)((dataBytes >> 16) & 0xFF);
    header[37] = (uint8_t)((dataBytes >> 24) & 0xFF);
    /* 38..53 biXPelsPerMeter / biYPelsPerMeter / biClrUsed / biClrImportant 全 0 */

    if (fwrite(header, 1, sizeof(header), fp) != sizeof(header))
    {
        fclose(fp); free(row); return -1;
    }

    /* ---- 像素数据：BMP 行序自下而上，像素 BGR ---- */
    for (y = h - 1; y >= 0; y--)
    {
        memset(row, 0, (size_t)rowBytes);
        for (x = 0; x < w; x++)
        {
            /* 放大时同一源像素填满 scale x scale 块，边缘保持锐利 */
            sx = x / scale;
            sy = y / scale;
            if (GramPixel(sx, sy) != 0U)
            {
                row[x * 3 + 0] = 0xFF;   /* B */
                row[x * 3 + 1] = 0xFF;   /* G */
                row[x * 3 + 2] = 0xFF;   /* R */
            }
            /* 熄灭像素保持 (0,0,0)，memset 已填 */
        }
        if (fwrite(row, 1, (size_t)rowBytes, fp) != (size_t)rowBytes)
        {
            fclose(fp); free(row); return -1;
        }
    }

    fclose(fp);
    free(row);
    return 0;
}
/* ------------------------------------------------------------------ */
/* 页面渲染                                                            */
/* ------------------------------------------------------------------ */

/* 页面名：优先保留中文标题（UTF-8 原样写进文件名），只有 Windows 文件名
 * 非法字符（\ / : * ? " < > |）才替换成下划线。没有标题的用编号兜底。
 *
 * 中文文件名在资源管理器里能正常显示，比 page12 这种好辨认得多。 */
/**
 * @brief  按页面标题生成截图文件名（非法字符替换为下划线）
 * @param  idx: 页面编号（无标题时兜底）
 * @param  out: 输出文件名缓冲
 * @param  cap: 缓冲容量
 * @retval 无
 */
static void MakePageName(int idx, char *out, size_t cap)
{
    const GUI_PageDef_T *def = &g_GuiPages[idx];
    const char *title = def->title;
    size_t i;
    int n = 0;

    if (title != NULL && title[0] != '\0')
    {
        for (i = 0; title[i] != '\0' && n < (int)cap - 1; i++)
        {
            unsigned char c = (unsigned char)title[i];
            /* UTF-8 多字节序列的每个字节都 >= 0x80，直接保留 */
            if (c >= 0x80) { out[n++] = (char)c; continue; }
            if (c < 0x20) continue;
            if (strchr("\\/:*?\"<>|", (int)c) != NULL) { out[n++] = '_'; continue; }
            out[n++] = (char)c;
        }
    }
    out[n] = '\0';
    if (n == 0)
    {
        snprintf(out, cap, "page%02d", idx);
    }
}

/* 画一页到显存。菜单页由框架绘制（items != NULL），自定义页走 draw 回调；
 * 这里两种都覆盖，确保每个页面都能出图。 */
/**
 * @brief  把指定页面渲染到显存（菜单页由框架绘制，自定义页走 draw 回调）
 * @param  idx: 页面编号
 * @retval 0 成功
 */
static int RenderPage(int idx)
{
    const GUI_PageDef_T *def = &g_GuiPages[idx];

    OLED_Clear();

    if (def->draw != NULL)
    {
        def->draw();
        return 0;
    }
    if (def->items != NULL)
    {
        /* 菜单页由框架统一绘制：标题带、三行列表、选中行反白、
         * "选中/总数"角标都在 GUI_Step() 里。GUI_DrawMenu() 是 static，
         * 外部调不到，所以走公开接口：GUI_Goto() 压栈 + GUI_Step() 重绘。
         *
         * 自己拼 GUI_DrawTitle + GUI_DrawRow 也能出图，但会漏掉角标，
         * 和实机显示不一致——那种"差不多"的截图比没有更误导。 */
        GUI_Invalidate();          /* 强制下一拍重绘 */
        GUI_Goto((uint16_t)idx, 0U);
        GUI_Step();
        return 0;
    }
    /* 既没有 draw 也没有 items：保留空白页，说明定义有问题 */
    return -1;
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

/**
 * @brief  截图工具入口：逐页渲染 GUI 并导出 BMP 显存图
 * @param  argc: 参数个数
 * @param  argv: 参数列表
 * @retval 0 成功
 */
int main(int argc, char **argv)
{
    const char *outDir = "out";
    int scale = 1;
    int listOnly = 0;
    int i;
    int written = 0;
    int failed = 0;

    for (i = 1; i < argc; i++)
    {
        if (strcmp(argv[i], "--list") == 0) { listOnly = 1; }
        else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc) { scale = atoi(argv[++i]); }
        else if (argv[i][0] != '-') { outDir = argv[i]; }
    }
    if (scale < 1) scale = 1;
    if (scale > 16) scale = 16;   /* 上限防止误操作生成巨大文件 */

    printf("OLED %ux%u, %d page(s)\n",
           (unsigned)OLED_WIDTH, (unsigned)OLED_HEIGHT, (int)GUI_PAGE_COUNT);

    if (listOnly)
    {
        char name[64];
        for (i = 0; i < (int)GUI_PAGE_COUNT; i++)
        {
            MakePageName(i, name, sizeof(name));
            printf("  %2d  %s\n", i, name);
        }
        return 0;
    }

    /* OLED_Init() 会调 BSP_GPIO_Init/WritePin，宿主机上是空操作，
     * 但必须调用——它内部会 OLED_Clear() 建好显存。 */
    OLED_Init();

    {
        /* 输出目录：Windows 与 POSIX 都能用的写法 */
        char cmd[512];
        snprintf(cmd, sizeof(cmd), "mkdir \"%s\" 2>nul || mkdir -p \"%s\"", outDir, outDir);
        if (system(cmd) != 0) { /* 目录已存在时会失败，忽略 */ }
    }

    for (i = 0; i < (int)GUI_PAGE_COUNT; i++)
    {
        char name[64];
        char path[512];

        MakePageName(i, name, sizeof(name));

        if (RenderPage(i) != 0)
        {
            printf("  skip  %2d  %s  (no draw/items)\n", i, name);
            failed++;
            continue;
        }

        snprintf(path, sizeof(path), "%s/%02d-%s.bmp", outDir, i, name);
        if (WriteBmp(path, scale) != 0)
        {
            printf("  FAIL  %2d  %s\n", i, path);
            failed++;
            continue;
        }
        printf("  ok    %2d  %s\n", i, path);
        written++;
    }

    printf("done: %d written, %d failed, scale=%d\n", written, failed, scale);
    return (failed == 0) ? 0 : 1;
}
