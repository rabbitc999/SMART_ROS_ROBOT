/**
 * @file felis_sim.c
 * @brief PC host driver for the embedded sh engine (doc/06 section 10).
 *
 * Modes:
 *   felis_sim.exe exec <program>            execute a program string once
 *   felis_sim.exe input <l1>|<l2>|...        feed lines via FL_Input (lazy blocks)
 *   felis_sim.exe ticks <n> <program>       register tasks then advance n ticks
 *
 * stdout/stderr are written through the same cmd_io sink as the firmware,
 * so the separation and buffering are identical to the real target.
 */
#include "felis_engine.h"
#include "felis_value.h"
#include "felis_config.h"
#include "cmd_io.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
#include <io.h>

/**
 * @brief  宿主机输出 sink：按 isErr 把 cmd_io 缓冲写到 stdout/stderr
 * @param  comX: 串口号（宿主机忽略）
 * @param  pData: 数据首地址
 * @param  length: 字节数
 * @param  isErr: 0=stdout，1=stderr
 * @retval 无
 */
static void SimSink(uint16_t comX, const char *pData, uint32_t length, uint8_t isErr)
{
    FILE *pStream = (isErr != 0U) ? stderr : stdout;
    (void)comX;
    (void)fwrite(pData, 1U, (size_t)length, pStream);
}

/* Deterministic fake commands so tests never depend on real hardware. */
/**
 * @brief  确定性假命令 bat：回固定文本，测试不依赖真实硬件
 * @param  comX: 串口号
 * @param  argc: 参数个数
 * @param  argv: 参数列表
 * @retval 0 成功
 */
static int CmdBat(uint16_t comX, int argc, char **argv)
{
    (void)argc; (void)argv;
    CMD_Printf(comX, "12345\r\n");
    return 0;
}

/**
 * @brief  确定性假命令 ok：回固定文本"ok"
 * @param  comX: 串口号
 * @param  argc: 参数个数
 * @param  argv: 参数列表
 * @retval 0 成功
 */
static int CmdOk(uint16_t comX, int argc, char **argv)
{
    (void)argc; (void)argv;
    CMD_Printf(comX, "ok\r\n");
    return 0;
}

/* Example C function exported to sh as car.forward(a, b). */
/**
 * @brief  示例 C 函数，导出为脚本 car.forward(a,b)，验证点分名绑定
 * @param  args: 实参数组
 * @param  argc: 实参个数
 * @param  out: 返回值
 * @retval 0 成功；-1 参数不足
 */
static int Car_Forward(FLVal_T *args, int argc, FLVal_T *out)
{
    FLVal_Reset(out);
    if (argc < 2) return -1;
    out->kind = FELISV_INT;
    out->i = FELIS_INT_ADD(args[0].i, FELIS_INT_MUL(FELIS_INT_FROM_I32(10), args[1].i));
    return 0;
}

/* Example C function with a dotted name using a static registration table. */
static const ShCFuncEntry_T s_CFuncs[] = {
    { "car.forward", Car_Forward },
};

/* Seed a complex-typed system variable from C to prove FL_SetSystemValue
 * carries containers, not just integers. */
/**
 * @brief  从 C 注入一个数组型系统变量 $CONFIG，验证容器值也能传递
 * @param  无
 * @retval 无
 */
static void SeedComplexSysVar(void)
{
    FLVal_T arr = FLVal_MakeArray();
    FLVal_T item;
    FLVal_Reset(&item);
    item.kind = FELISV_INT;
    item.i = FELIS_INT_FROM_I32(42);
    FLVal_ArrayPush(&arr, &item);
    FLVal_Clear(&item);
    FL_SetSystemValue("$CONFIG", &arr);
    FLVal_Clear(&arr);
}

/**
 * @brief  测试前初始化：装配输出 sink、初始化引擎、注册假命令与 C 函数
 * @param  无
 * @retval 无
 */
static void Setup(void)
{
    CMD_IO_Init(SimSink);
    FL_Init();
    FL_RegisterCommand("bat", CmdBat);
    FL_RegisterCommand("ok", CmdOk);
    FL_RegisterCFuncs(s_CFuncs, (int)(sizeof(s_CFuncs) / sizeof(s_CFuncs[0])));
    FL_SetSystemInt("$BAT", 12400);
    SeedComplexSysVar();
}

/**
 * @brief  执行一段完整程序并冲刷输出（exec 模式）
 * @param  prog: 程序文本
 * @retval FL_Execute 的返回码
 */
static int RunProgram(const char *prog)
{
    int rc;
    CMD_IO_Begin(0);
    rc = FL_Execute(0, prog);
    CMD_IO_Flush(0);
    return rc;
}

/** Feed '|'-separated lines through FL_Input, flushing after each line to
 *  observe lazy behaviour (nothing should run before the block closes). */
/**
 * @brief  逐行喂入 '|' 分隔的命令行，每行后 Flush 以观察惰性块行为
 * @param  lines: 以 '|' 分隔的多行文本（原地改写）
 * @retval 各次 FL_Input 返回码按位或
 */
static int RunInput(char *lines)
{
    char *p = lines;
    int rc = 0;
    CMD_IO_Begin(0);
    while (p != NULL)
    {
        char *bar = strchr(p, '|');
        if (bar != NULL) *bar = '\0';
        if (*p != '\0') rc |= FL_Input(0, p);
        /* flush per line so Python sees prompt + output interleaved in order */
        CMD_IO_Flush(0);
        p = (bar != NULL) ? (bar + 1) : NULL;
    }
    return rc;
}

/**
 * @brief  宿主机入口：按 exec/input/ticks 三种模式驱动 Felis 引擎
 * @param  argc: 参数个数
 * @param  argv: 参数列表
 * @retval 0 成功；1 执行失败；2 参数错误
 */
int main(int argc, char **argv)
{
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    Setup();
    if (argc < 2)
    {
        (void)fprintf(stderr, "usage: felis_sim <exec|input|ticks> ...\n");
        return 2;
    }
    if (strcmp(argv[1], "exec") == 0 && argc >= 3)
    {
        int rc = RunProgram(argv[2]);
        return (rc < 0) ? 1 : 0;
    }
    if (strcmp(argv[1], "input") == 0 && argc >= 3)
    {
        int rc = RunInput(argv[2]);
        return (rc < 0) ? 1 : 0;
    }
    if (strcmp(argv[1], "ticks") == 0 && argc >= 4)
    {
        int n = atoi(argv[2]);
        int i;
        int rc = RunProgram(argv[3]);
        for (i = 0; i < n; i++)
        {
            CMD_IO_Begin(0);
            FL_TimerTick();
            CMD_IO_Flush(0);
        }
        return (rc < 0) ? 1 : 0;
    }
    (void)fprintf(stderr, "bad mode\n");
    return 2;
}
