/**
 * @file sim_main.c
 * @brief PC 模拟入口：验证 stdout / stderr 双缓冲分离
 *
 * 用法：sim.exe <命令> [参数]
 * 复用固件里的 cmd_io.c，只把 sink 换成 fwrite，命令层代码零改动。
 */
#include "cmd_io.h"

#include <stdio.h>
#include <fcntl.h>
#include <io.h>
#include <string.h>

/** @brief PC sink：stdout 写 stdout，stderr 写 stderr。 */
static void SimSink(uint16_t comX, const char *pData,
                    uint32_t length, uint8_t isErr)
{
    FILE *pStream = (isErr != 0U) ? stderr : stdout;

    (void)comX;
    (void)fwrite(pData, 1U, (size_t)length, pStream);
}

/** @brief 成功命令：只有 stdout。 */
static int SimPing(char *pArg)
{
    (void)pArg;
    CMD_Printf(0U, "pong\r\n");
    return 0;
}

/** @brief 未知命令：只有 stderr，两条提示都走错误流。 */
static int SimBad(char *pArg)
{
    CMD_PrintErr(0U, "错误: 未知命令 '%s'\r\n", pArg);
    CMD_PrintErr(0U, "  - 使用 'list' 列出可用命令\r\n");
    return -1;
}

/** @brief 混合输出：结果走 stdout，拒绝提示走 stderr。 */
static int SimMix(char *pArg)
{
    (void)pArg;
    CMD_Printf(0U, "结果=42\r\n");
    CMD_PrintErr(0U, "拒绝：安全闸未开放\r\n");
    return -1;
}

/** @brief 超长输出：验证 stdout 缓冲按 512 字节上限截断。 */
static int SimLong(char *pArg)
{
    int index;

    for (index = 0; index < 100; index++)
    {
        CMD_Printf(0U, "行%03d: %s\r\n", index, pArg);
    }
    return 0;
}

/** @brief 超长错误：验证 stderr 缓冲按 256 字节上限截断。 */
static int SimErrLong(char *pArg)
{
    int index;

    for (index = 0; index < 100; index++)
    {
        CMD_PrintErr(0U, "错误%03d: %s\r\n", index, pArg);
    }
    return -1;
}

/** @brief 两轮 Begin/Flush：验证上一轮内容不残留。 */
static int SimMulti(char *pArg)
{
    (void)pArg;
    CMD_IO_Begin(0U);
    CMD_Printf(0U, "第一轮\r\n");
    CMD_PrintErr(0U, "错误一\r\n");
    CMD_IO_Flush(0U);

    CMD_IO_Begin(0U);
    CMD_Printf(0U, "第二轮\r\n");
    CMD_PrintErr(0U, "错误二\r\n");
    CMD_IO_Flush(0U);
    return 0;
}

typedef struct __SimCommand_T
{
    const char *pName;
    int (*func)(char *pArg);
} SimCommand_T;

static const SimCommand_T s_Commands[] = {
    { "ping", SimPing },
    { "bad", SimBad },
    { "mix", SimMix },
    { "long", SimLong },
    { "errlong", SimErrLong },
    { "multi", SimMulti },
};

/** @brief 程序入口。 */
int main(int argc, char **argv)
{
    uint32_t index;
    char *pArg = "";
    int status = -1;

    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    CMD_IO_Init(SimSink);
    if (argc < 2)
    {
        (void)fprintf(stderr, "用法: sim <命令> [参数]\n");
        return 2;
    }
    if (argc > 2)
    {
        pArg = argv[2];
    }
    for (index = 0U; index < sizeof(s_Commands) / sizeof(s_Commands[0]); index++)
    {
        if (strcmp(s_Commands[index].pName, argv[1]) == 0)
        {
            status = s_Commands[index].func(pArg);
            break;
        }
    }
    CMD_IO_Flush(0U);
    if (index == sizeof(s_Commands) / sizeof(s_Commands[0]))
    {
        (void)fprintf(stderr, "未知模拟命令: %s\n", argv[1]);
        return 2;
    }
    return (status == 0) ? 0 : 1;
}
