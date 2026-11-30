/**
 * @file test_expr.c
 * @brief 仅限宿主运行的表达式解析器与求值器测试驱动。
 *
 * 手工构造变量读取回调，对一组典型表达式逐个求值并打印结果；
 * 编译产物含 main()，不参与 MCU 固件构建。
 */
#include "felis_expr.h"
#include "generated/parser.h"
#include <stdio.h>
#include <string.h>

/**
 * @brief  测试用变量读取回调
 * @param  name: 变量名（含前缀）
 * @param  out: 输出值
 * @retval 0 命中；未注册的变量返回 -1
 * @note   预置 @x=200（整数）、@v=3.14（浮点）、$BAT=12000（整数）。
 */
static int VarReader(const char *name, FelisValueData_T *out)
{
    memset(out, 0, sizeof(*out));
    if (strcmp(name, "@x") == 0) { out->kind = 0; out->i = 200; return 0; }
    if (strcmp(name, "@v") == 0) { out->kind = 1; out->f = 3.14f; return 0; }
    if (strcmp(name, "$BAT") == 0) { out->kind = 0; out->i = 12000; return 0; }
    return -1;
}

/**
 * @brief  求值单个表达式并打印结果或错误
 * @param  expr: 表达式文本
 * @retval 无
 */
static void Dump(const char *expr)
{
    FelisValueData_T out;
    int err = 0;
    memset(&out, 0, sizeof(out));
    if (Felis_Eval(expr, &out, &err) == 0)
    {
        if (out.kind == 0) printf("%-28s => int %d\n", expr, (int)out.i);
        else if (out.kind == 1) printf("%-28s => float %g\n", expr, out.f);
        else printf("%-28s => str \"%s\"\n", expr, out.s);
    }
    else
    {
        const FelisError_T *e = Felis_GetLastError();
        printf("%-28s => ERR code=%d msg=%s\n", expr, err, e ? e->message : "");
    }
}

/**
 * @brief  测试入口：注册变量回调后逐条求值典型表达式
 * @param  无
 * @retval 进程退出码，恒为 0
 */
int main(void)
{
    Felis_SetVarReader(VarReader);
    Dump("1+2*3");
    Dump("(1+2)*3");
    Dump("200+50");
    Dump("@x+50");
    Dump("@x&0xFF");
    Dump("@x>=100 && $BAT>11000");
    Dump("@v*2");
    Dump("-3*2");
    Dump("7%4");
    Dump("~0");
    Dump("1<2");
    return 0;
}
