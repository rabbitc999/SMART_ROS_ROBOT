/**
 * @file cmd_string.c
 * @brief 字符串命令桥接层，在 Felis 引擎之上提供旧版命令注册接口
 *
 * 本文件原有的独立字符串命令解析器已由 Felis 引擎（Middleware/Felis）取代，
 * 当前实现为兼容适配层：
 *
 *  - cmd_string.h 对外接口保持不变，cmd_user_string.c 仍通过 CMD_StrAdd()
 *    注册业务命令，无需任何改动；
 *  - CMD_StrAdd() 将旧式注册信息存入适配表，并以统一的派发回调注册到
 *    FL_RegisterCommand()；
 *  - 派发回调复用旧版参数词法（0x 十六进制、0b 二进制、strtof 浮点数、
 *    默认字符串）填充旧版 CmdStringDataPacket_T 后调用旧处理函数，
 *    数据包只携带参数，argv[0] 为命令名；
 *  - 收到的命令行转发给 FL_Input()，由 Felis 引擎解析并执行（含懒块收集）。
 *
 * 引擎堆内存来自与 C++ runtime 共享的 TLSF arena：引擎通过
 * FELIS_MALLOC/FELIS_FREE 宏按需分配，不再预留专用静态池
 * （纯解释模式峰值约 21 KiB）。
 *
 * 原实现完整保留于 backup/cmd_string_legacy.c 供查阅。
 */
#include "cmd_string.h"
#include "cmd_config.h"
#include "cmd_io.h"
#include "cmd_runtime.h"
#include "felis_engine.h"
#include "felis_value.h"

/* 单条命令的指令数预算：兜住跑不完的脚本，见 CMD_StrProcess() */
#define CMD_SCRIPT_EXEC_LIMIT  200000U

/* ------------------------------------------------------------------ */
/* 适配表                                                              */
/* ------------------------------------------------------------------ */

/* 旧式命令注册项：与 backup/cmd_string_legacy.c 中的注册结构对应 */
typedef struct __AdaptEntry_T
{
    char name[CMD_STR_MAX_COMMAND_LENGTH + 1]; /* 命令名 */
    CmdStringFunc_T func;                      /* 旧版处理函数 */
    uint8_t paramCount;                        /* 期望参数个数 */
    const char *helpString;                    /* 帮助信息 */
} AdaptEntry_T;

static AdaptEntry_T s_AdaptTable[CMD_STR_MAX_REG_COUNT];
static uint16_t s_AdaptCount = 0;

/* 各次派发共用的参数缓冲区（命令执行集中在 CMD_Task 前台上下文，单线程） */
static CmdStringVar_T s_AdaptVars[CMD_STR_MAX_VARIABLE_COUNT];

/* 仅为保持接口兼容而保留；旧版解析器同样从未实际使用该回调 */
static CmdStringNotFoundCallback_T s_AdaptNotFoundCallback = NULL;

/* ------------------------------------------------------------------ */
/* 辅助函数                                                            */
/* ------------------------------------------------------------------ */

/**
 * @brief  字符转小写（仅覆盖 ASCII 字母）
 * @param  c: 输入字符
 * @retval 对应的小写字符，其余字符原样返回
 */
static char AdaptLower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

/**
 * @brief  命令名比较（忽略大小写）
 * @param  a: 待比较字符串之一
 * @param  b: 待比较字符串之一
 * @retval 相等返回 1，否则返回 0
 */
static int AdaptNameEqual(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0')
    {
        if (AdaptLower(*a) != AdaptLower(*b))
            return 0;
        a++;
        b++;
    }
    return *a == *b;
}

/**
 * @brief  按命令名在适配表中查找注册项
 * @param  name: 命令名
 * @retval 命中项指针；未找到返回 NULL
 */
static AdaptEntry_T *AdaptFind(const char *name)
{
    uint16_t i;
    for (i = 0; i < s_AdaptCount; i++)
    {
        if (AdaptNameEqual(s_AdaptTable[i].name, name))
            return &s_AdaptTable[i];
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* 旧版参数词法（自 backup/cmd_string_legacy.c 移植）                   */
/* ------------------------------------------------------------------ */

/**
 * @brief  解析单个参数字面量
 * @param  argStr: 参数字符串（以 '\0' 结尾）
 * @param  var: 输出的参数变量
 * @retval 无
 * @note   支持十六进制(0x...)、二进制(0b...)与 strtof 可解析的十进制数，
 *         其余一律按字符串处理；数值型同时填充整数、无符号数与浮点视图。
 */
static void AdaptParseArg(const char *argStr, CmdStringVar_T *var)
{
    size_t len = strlen(argStr);

    var->string = (char *)argStr;

    /* 十六进制：0x 前缀 */
    if (len > 2 && argStr[0] == '0' && (argStr[1] == 'x' || argStr[1] == 'X'))
    {
        char *endPtr;
        long num = strtol(argStr + 2, &endPtr, 16);
        if (*endPtr == '\0')
        {
            var->type = CMD_STR_VAR_NUMBER;
            var->floatNumber = (float)num;
            var->intNumber = (int32_t)num;
            var->unsignedNumber = (num >= 0) ? (uint32_t)num : 0;
            return;
        }
    }

    /* 二进制：0b 前缀 */
    if (len > 2 && argStr[0] == '0' && (argStr[1] == 'b' || argStr[1] == 'B'))
    {
        char *endPtr;
        long num = strtol(argStr + 2, &endPtr, 2);
        if (*endPtr == '\0')
        {
            var->type = CMD_STR_VAR_NUMBER;
            var->floatNumber = (float)num;
            var->intNumber = (int32_t)num;
            var->unsignedNumber = (num >= 0) ? (uint32_t)num : 0;
            return;
        }
    }

    /* 尝试按十进制数解析 */
    {
        char *endPtr;
        float num = strtof(argStr, &endPtr);
        if (*endPtr == '\0')
        {
            var->type = CMD_STR_VAR_NUMBER;
            var->floatNumber = num;
            var->intNumber = (int32_t)num;
            var->unsignedNumber = (uint32_t)strtol(argStr, &endPtr, 10);
            return;
        }
    }

    /* 默认按字符串处理 */
    var->type = CMD_STR_VAR_STRING;
    var->floatNumber = 0.0f;
    var->intNumber = 0;
    var->unsignedNumber = 0;
}

/* ------------------------------------------------------------------ */
/* 统一派发回调（ShCommandFunc_T 签名）                                 */
/* ------------------------------------------------------------------ */

/**
 * @brief  Felis 命令表统一派发回调
 * @param  comX: 串口号
 * @param  argc: 参数个数（含命令名）
 * @param  argv: 参数列表，argv[0] 为命令名
 * @retval 执行结果：0 成功，负数为 CMD_ERROR_* 错误码
 * @note   查适配表得到旧版处理函数，校验参数个数后将 argv[1..] 经旧版
 *         词法转入 CmdStringDataPacket_T 再调用；数据包不含命令名。
 */
static int AdaptDispatch(uint16_t comX, int argc, char **argv)
{
    AdaptEntry_T *entry;
    uint16_t paramCount;
    uint16_t i;
    CmdStringDataPacket_T packet;
    int16_t result;

    if (argc <= 0 || argv == NULL || argv[0] == NULL)
        return CMD_ERROR_COMMAND;

    entry = AdaptFind(argv[0]);
    if (entry == NULL || entry->func == NULL)
    {
        CMD_PrintErr(comX, "error: command '%s' has no handler\r\n", argv[0]);
        return CMD_ERROR_COMMAND;
    }

    /* argc 含命令名，旧版数据包不含 */
    paramCount = (uint16_t)(argc - 1);
    if (paramCount > CMD_STR_MAX_VARIABLE_COUNT)
        paramCount = CMD_STR_MAX_VARIABLE_COUNT;

    if (entry->paramCount != CMD_STR_VARIABLE_PARAMS &&
        entry->paramCount != paramCount)
    {
        CMD_PrintErr(comX, "error: parameter count mismatch, expect %u\r\n",
                     (unsigned)entry->paramCount);
        return CMD_ERROR_PARAMENER_COUNT;
    }

    for (i = 0; i < paramCount; i++)
        AdaptParseArg(argv[i + 1], &s_AdaptVars[i]);

    packet.varList = s_AdaptVars;
    packet.count = paramCount;

    /* 旧版处理函数返回 uint16_t 状态码，由 CMD_ERROR_* 负数转换而来 */
    result = (int16_t)entry->func(comX, &packet);
    return (int)result;
}

/* ------------------------------------------------------------------ */
/* 内置命令（list / help / test）                                       */
/* ------------------------------------------------------------------ */

/**
 * @brief  list 命令处理函数，列出当前注册的全部命令名
 * @param  comX: 串口号
 * @param  packet: 参数数据包（本命令不使用参数）
 * @retval CMD_NO_ERROR
 */
static uint16_t AdaptCmdList(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint16_t i;
    uint8_t lineCount = 0;
    (void)packet;

    CMD_Printf(comX, "commands:\r\n");
    for (i = 0; i < s_AdaptCount; i++)
    {
        CMD_Printf(comX, "%s", s_AdaptTable[i].name);
        if (++lineCount >= 6)
        {
            CMD_Printf(comX, "\r\n");
            lineCount = 0;
        }
        else
        {
            CMD_Printf(comX, ", ");
        }
    }
    if (lineCount != 0)
        CMD_Printf(comX, "\r\n");
    CMD_Printf(comX, "total %u commands\r\n", (unsigned)s_AdaptCount);
    return CMD_NO_ERROR;
}

/**
 * @brief  help 命令处理函数，按命令名展示帮助信息
 * @param  comX: 串口号
 * @param  packet: 参数数据包，每个参数为一个命令名；无参数时列出全部帮助
 * @retval CMD_NO_ERROR
 */
static uint16_t AdaptCmdHelp(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint16_t i;
    uint16_t j;

    if (packet == NULL || packet->count == 0U)
    {
        CMD_Printf(comX, "commands (%u), use 'help <cmd>' for usage:\r\n",
                   (unsigned)s_AdaptCount);
        for (i = 0; i < s_AdaptCount; i++)
        {
            if (s_AdaptTable[i].helpString != NULL)
                CMD_Printf(comX, "%s\r\n", s_AdaptTable[i].helpString);
        }
        return CMD_NO_ERROR;
    }

    for (i = 0; i < packet->count; i++)
    {
        const char *cmdName = packet->varList[i].string;
        uint8_t found = 0;

        for (j = 0; j < s_AdaptCount; j++)
        {
            if (AdaptNameEqual(s_AdaptTable[j].name, cmdName))
            {
                CMD_Printf(comX, "help for %s\r\n", cmdName);
                if (s_AdaptTable[j].paramCount == CMD_STR_VARIABLE_PARAMS)
                    CMD_Printf(comX, "usage (variable params):\r\n%s\r\n",
                               s_AdaptTable[j].helpString);
                else
                    CMD_Printf(comX, "usage (%u params):\r\n%s\r\n",
                               (unsigned)s_AdaptTable[j].paramCount,
                               s_AdaptTable[j].helpString);
                found = 1;
            }
        }

        if (!found)
            CMD_Printf(comX, "command not found: %s\r\n", cmdName);

        if (i < packet->count - 1U)
            CMD_Printf(comX, "--------------------------------\r\n");
    }
    return CMD_NO_ERROR;
}

/**
 * @brief  test 命令处理函数，回显解析后的参数类型与取值
 * @param  comX: 串口号
 * @param  packet: 参数数据包
 * @retval CMD_NO_ERROR
 */
static uint16_t AdaptCmdTest(uint8_t comX, CmdStringDataPacket_T *packet)
{
    uint16_t i;

    CMD_Printf(comX, "test command, param count=%u.\r\n",
               (unsigned)(packet != NULL ? packet->count : 0U));
    if (packet == NULL)
        return CMD_NO_ERROR;

    for (i = 0; i < packet->count; i++)
    {
        if (packet->varList[i].type == CMD_STR_VAR_NUMBER)
        {
            CMD_Printf(comX, "-- param(%u) - number: %.2f (%s)\r\n",
                       (unsigned)i, packet->varList[i].floatNumber,
                       packet->varList[i].string);
        }
        else
        {
            CMD_Printf(comX, "-- param(%u) - string: %s\r\n",
                       (unsigned)i, packet->varList[i].string);
        }
    }
    return CMD_NO_ERROR;
}

/* ------------------------------------------------------------------ */
/* 对外接口                                                            */
/* ------------------------------------------------------------------ */

/**
 * @brief  注册命令到适配表并转发给 Felis 命令表
 * @param  command: 命令名
 * @param  func: 旧版处理函数
 * @param  parameterCount: 期望参数个数，CMD_STR_VARIABLE_PARAMS 表示可变参数
 * @param  helpString: 帮助信息字符串
 * @retval CMD_NO_ERROR 成功；CMD_ERROR_BUFFER_OVERFLOW 表示适配表已满或
 *         Felis 命令表注册失败
 * @note   同名命令重复注册时覆盖旧项（与旧版行为一致）；命令匹配由
 *         FL_RegisterCommand() 内部按忽略大小写处理。
 */
int8_t CMD_StrAdd(const char *command, CmdStringFunc_T func,
                  uint8_t parameterCount, const char *helpString)
{
    AdaptEntry_T *entry = AdaptFind(command);

    if (entry == NULL)
    {
        if (s_AdaptCount >= CMD_STR_MAX_REG_COUNT)
            return CMD_ERROR_BUFFER_OVERFLOW;
        entry = &s_AdaptTable[s_AdaptCount++];
        strncpy(entry->name, command, CMD_STR_MAX_COMMAND_LENGTH);
        entry->name[CMD_STR_MAX_COMMAND_LENGTH] = '\0';
    }

    entry->func = func;
    entry->paramCount = parameterCount;
    entry->helpString = helpString;

    if (FL_RegisterCommand(command, AdaptDispatch) != 0)
        return CMD_ERROR_BUFFER_OVERFLOW;

    return CMD_NO_ERROR;
}

/**
 * @brief  清空适配表中的全部命令注册
 * @param  无
 * @retval 无
 * @note   仅清空本层适配表；Felis 命令表中的表项指向统一派发回调，
 *         派发时按命令名重新查表，残留表项不会访问已清除的数据。
 */
void CMD_StrClearUp(void)
{
    uint16_t i;
    for (i = 0; i < CMD_STR_MAX_REG_COUNT; i++)
    {
        s_AdaptTable[i].name[0] = '\0';
        s_AdaptTable[i].func = NULL;
        s_AdaptTable[i].paramCount = 0;
        s_AdaptTable[i].helpString = NULL;
    }
    s_AdaptCount = 0;
}

/**
 * @brief  设置命令未找到回调
 * @param  callback: 回调函数指针
 * @retval 无
 * @note   仅为保持接口兼容而保留；旧版解析器同样从未实际使用该回调。
 */
void CMD_StrSetNotFoundCallback(CmdStringNotFoundCallback_T callback)
{
    s_AdaptNotFoundCallback = callback;
}

/**
 * @brief  字符串命令行入口
 * @param  comX: 串口号
 * @param  str: 命令行字符串
 * @param  len: 命令行长度
 * @retval 无
 * @note   C++ runtime 已将输入切分为单行并剥离回车换行，此处仍防御性地
 *         去除行尾空白；空行直接忽略，其余行经 FL_Input() 交给 Felis
 *         引擎解析执行，输出经由 cmd_io 双缓冲在 Flush 时统一下发。
 */
void CMD_StrProcess(uint8_t comX, char *str, uint16_t len)
{
    while (len > 0U && (str[len - 1U] == '\r' || str[len - 1U] == '\n' ||
                        str[len - 1U] == ' ' || str[len - 1U] == '\t'))
    {
        str[--len] = '\0';
    }

    if (len == 0U || str[0] == '\0')
        return;


    CMD_IO_Begin(comX);

    /* 每条命令给一个指令预算，防止 while 死循环或超长脚本
     * 把 Felis_Task 永久占住（那会让后续命令全部排队）。
     * 200000 条指令按实测约等于几十毫秒到几百毫秒，足够正常脚本，
     * 又能在 1 秒量级内把跑不完的脚本掐掉。
     * 置 0 可完全关闭（行为回到旧版）。 */
    FL_SetExecLimit(CMD_SCRIPT_EXEC_LIMIT);

    FL_Input(comX, str);
    CMD_IO_Flush(comX);

    /* 执行结束清零，避免影响下一次别的调用路径（如定时器回调） */
    FL_SetExecLimit(0U);
}

/**
 * @brief  字符串命令模块基础初始化
 * @param  无
 * @retval 无
 * @note   将 Felis 引擎堆接入共享 runtime TLSF arena（经
 *         FELIS_MALLOC/FELIS_FREE 按需分配），初始化引擎并注册
 *         list、help、test 三个内置命令。
 */
void CMD_StrBaseInit(void)
{
    FL_MemUsePool(CMD_RuntimeGetPool());

    CMD_StrClearUp();
    FL_Init();

    CMD_StrAdd("list", AdaptCmdList, 0, "list - list all commands");
    CMD_StrAdd("help", AdaptCmdHelp, CMD_STR_VARIABLE_PARAMS,
               "help [cmd1] [cmd2] ... - show command usage");
    CMD_StrAdd("test", AdaptCmdTest, CMD_STR_VARIABLE_PARAMS,
               "test [...] - echo parsed parameters");
}

/**
 * @brief  字符串命令模块初始化
 * @param  无
 * @retval 无
 * @note   与 CMD_StrBaseInit() 等价，保留以满足头文件声明的接口。
 */
void CMD_StrInit(void)
{
    CMD_StrBaseInit();
}

/**
 * @brief  旧版字节流入口
 * @param  comX: 串口号
 * @param  rxData: 接收数据
 * @param  rxDataLength: 接收数据长度
 * @retval 无
 * @note   行切分职责已由 C++ runtime 接管，该钩子不再承担解析工作，
 *         保留空实现以维持对外接口。
 */
void CMD_StrReadDfa(uint8_t comX, uint8_t *rxData, uint16_t rxDataLength)
{
    (void)comX;
    (void)rxData;
    (void)rxDataLength;
}
