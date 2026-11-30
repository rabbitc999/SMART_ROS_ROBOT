/* parser_token.c —— Token 名称表与 Token 文本辅助函数
 * 由 HareParse 自动生成（IELR(1)）
 */

#include <stdio.h>
#include <string.h>

#include "parser_token.h"

/* Token 名称表：下标与 FelisTokenType_T 枚举一一对应 */
static const char *const s_FelisTokenNames[][2] =
{
    { "STRING", NULL },
    { "NUMBER", NULL },
    { "VARIABLE", NULL },
    { "SQUOTE", NULL },
    { "SYSVAR", NULL },
    { "IDENT", NULL },
    { "PLUS", NULL },
    { "MINUS", NULL },
    { "STAR", NULL },
    { "SLASH", NULL },
    { "DSLASH", NULL },
    { "PERCENT", NULL },
    { "AMP", NULL },
    { "PIPE", NULL },
    { "TILDE", NULL },
    { "BANG", NULL },
    { "EQ", NULL },
    { "NE", NULL },
    { "LE", NULL },
    { "GE", NULL },
    { "LT", NULL },
    { "GT", NULL },
    { "ANDAND", NULL },
    { "OROR", NULL },
    { "LPAREN", NULL },
    { "RPAREN", NULL },
    { "LBRACKET", NULL },
    { "RBRACKET", NULL },
    { "LBRACE", NULL },
    { "RBRACE", NULL },
    { "COLON", NULL },
    { "COMMA", NULL },
    { "DOT", NULL },
    { "QUESTION", NULL },
    { "END", NULL },
    { "INVALID", NULL }
};

/** 
 * @brief 取 Token 枚举名。 
 * @param type Token 类型。 
 * @retval 只读名字或 NULL。 
 */
const char *Felis_TokenName(FelisTokenType_T type)
{
    uint32_t index = (uint32_t)type;
    if (index >= (uint32_t)(sizeof(s_FelisTokenNames) /
                            sizeof(s_FelisTokenNames[0]))) {
        return NULL;
    }
    return s_FelisTokenNames[index][0];
}

/** 
 * @brief 把 Token 的文本写进缓冲区。
 * @param pToken Token。
 * @param pBuffer 输出缓冲区。
 * @param size 缓冲区容量。
 * @retval 无。
 */
void Felis_TokenText(const FelisToken_T *pToken, char *pBuffer,
                      uint32_t size)
{
    const char *pName = NULL;
    if ((pToken == NULL) || (pBuffer == NULL) || (size == 0u)) { return; }
    pBuffer[0] = '\0';
    /* 空串不算「有词素」：固定字面量 Token 的 pName 可能是空的，这时要退回
     * 类型名，否则动作里的 $token 会拿到空串 */
    if ((pToken->pName != NULL) && (pToken->pName[0] != '\0')) {
        snprintf(pBuffer, size, "%s", pToken->pName);
        return;
    }
    if ((pToken->name != NULL) && (pToken->name[0] != '\0')) {
        snprintf(pBuffer, size, "%s", pToken->name);
        return;
    }
    pName = Felis_TokenName(pToken->type);
    if (pName != NULL) { snprintf(pBuffer, size, "%s", pName); }
}

#ifndef FELIS_LEX_DFA_DECLARED
#define FELIS_LEX_DFA_DECLARED

/* ============ 正则 Token 与标识符识别（由 %token regex / %identifier 生成） ============ */
/** @brief 关键字查表。 @param pText 文本。
 *  @retval 关键字对应的 Token；不是关键字时返回 TOKEN_INVALID。 */
FelisTokenType_T Felis_TokenKeyword(const char *pText);
#define FELIS_HAS_REGEX_RUNTIME 1
#ifndef PE_REGEX_LIMITS_H
#define PE_REGEX_LIMITS_H
#include <stddef.h>
#include <stdint.h>

/** @brief 正则匹配状态，负值与生成运行时的错误码一致。 */
typedef enum PeRegexStatus
{
    PE_REGEX_NO_MATCH = 0, /**< 未匹配。 */
    PE_REGEX_MATCH = 1, /**< 匹配成功，允许零宽结果。 */
    PE_REGEX_LIMIT = -30, /**< 达到资源预算。 */
    PE_REGEX_CANCELLED = -31, /**< 调用方取消。 */
    PE_REGEX_NO_MEMORY = -32 /**< 系统内存分配失败。 */
} PeRegexStatus;

/** @brief 取消函数。@param userData 调用方上下文。@return 非零表示取消。 */
typedef int (*PeRegexCancel)(void *userData);

/** @brief 单条规则一次匹配的预算，嵌套前瞻共享计数；零字段使用默认预算。
 * 默认一百万步、64 MiB 工作内存、十万次回退、十万个待处理回溯状态和 64 层前瞻。
 */
typedef struct PeRegexLimits
{
    size_t maxSteps; /**< 指令及反向引用字符比较的总数。 */
    size_t maxMemory; /**< 工作内存字节上限，包含分配头和栈容量。 */
    size_t maxBacktracks; /**< 实际回退次数上限。 */
    size_t maxStates; /**< 同时保留的回溯状态数量上限。 */
    size_t maxLookaheadDepth; /**< 前瞻嵌套层数上限。 */
    PeRegexCancel cancel; /**< 可选取消函数，不得重入、抛出异常或 longjmp。 */
    void *userData; /**< 调用方管理的取消上下文。 */
} PeRegexLimits;

/** @brief 单次匹配结果，失败与零宽匹配通过 status 区分。 */
typedef struct PeRegexResult
{
    PeRegexStatus status; /**< 匹配状态。 */
    size_t byteLength; /**< 成功时的前缀字节数。 */
    size_t steps; /**< 已执行的步数。 */
    size_t peakMemory; /**< 工作内存峰值。 */
    size_t backtracks; /**< 实际回退次数。 */
    size_t peakStates; /**< 同时保留的回溯状态峰值。 */
} PeRegexResult;
#endif

/** @brief 配置单规则匹配预算，跨解析保留。@param pLimits NULL 使用默认。@return 无。 */
void Felis_SetRegexLimits(const PeRegexLimits *pLimits);
/** @brief 最近一次匹配或本轮资源失败。@return 内部只读结果。 */
const PeRegexResult *Felis_GetLastRegexResult(void);
/** @brief 清除结果而保留预算；解析初始化自动调用。@return 无。 */
void Felis_ResetRegexResult(void);
/** DFA 描述：转移表按“状态 × 字符类”展平。 */
typedef struct FelisLexDfa_T
{
    const uint16_t *pTrans;
    const uint8_t *pAccept;
    uint16_t stateCount;
    uint16_t startState;
    uint16_t trapState;
} FelisLexDfa_T;

/** @brief 从当前位置匹配一条正则规则。 @param pDfa DFA 或有序程序。
 *  @param pText 文本。 @retval 匹配到的字节数（0 表示不匹配）。 */
uint32_t Felis_LexDfaMatch(const FelisLexDfa_T *pDfa, const char *pText);
/** @brief 用已知长度匹配，使用当前配置并保存结构化结果。
 * @param pDfa 程序。@param pText 输入。@param length 字节数。@return 前缀字节数。
 */
uint32_t Felis_LexDfaMatchLength(const FelisLexDfa_T *pDfa, const char *pText, size_t length);
/** @brief 独立的结构化匹配，不修改全局配置或最近结果。
 * @param pDfa 程序。@param pText 输入。@param length 输入字节数。
 * @param pLimits 可空的预算。@return 状态、匹配长度和资源计数。
 */
PeRegexResult Felis_LexDfaMatchEx(const FelisLexDfa_T *pDfa, const char *pText,
                                 size_t length, const PeRegexLimits *pLimits);

extern const uint8_t s_FelisLexClassMap[256];
extern const uint16_t s_FelisLexClassCount;
#define FELIS_REGEX_COUNT 5u
extern const FelisLexDfa_T s_FelisRegexDfas[FELIS_REGEX_COUNT];
extern const FelisTokenType_T s_FelisRegexTypes[FELIS_REGEX_COUNT];
extern const int32_t s_FelisRegexOrders[FELIS_REGEX_COUNT];
#define FELIS_COMMIT_COUNT 0u
extern const FelisLexDfa_T s_FelisCommitDfas[1];
extern const char *const s_FelisCommitTypes[1];
extern const uint8_t s_FelisCommitSkips[1];
extern const int32_t s_FelisCommitOrders[1];

#endif /* FELIS_LEX_DFA_DECLARED */

/** @brief 关键字查表。 @param pText 文本。
 *  @retval 关键字对应的 Token；不是关键字时返回 TOKEN_INVALID。 */
FelisTokenType_T Felis_TokenKeyword(const char *pText)
{
    (void)pText;
    return TOKEN_INVALID;
}

/** @brief 全局正则预算，沿用 C 错误表的运行时配置方式。 */
static PeRegexLimits s_FelisRegexLimits;
/** @brief 最近匹配结果；资源失败保持到下一次解析初始化。 */
static PeRegexResult s_FelisRegexResult;

/** @brief 设置正则预算。@param pLimits NULL 恢复默认；配置跨解析保留。@return 无。 */
void Felis_SetRegexLimits(const PeRegexLimits *pLimits)
{
    if (pLimits != NULL) s_FelisRegexLimits = *pLimits;
    else memset(&s_FelisRegexLimits, 0, sizeof(s_FelisRegexLimits));
}
/** @brief 读取最近结果。@return 内部只读状态与统计，不得释放。 */
const PeRegexResult *Felis_GetLastRegexResult(void)
{
    return &s_FelisRegexResult;
}
/** @brief 清除上一轮结果，保留预算配置。@return 无。 */
void Felis_ResetRegexResult(void)
{
    memset(&s_FelisRegexResult, 0, sizeof(s_FelisRegexResult));
}
/* 字符类划分：共 38 类，'\0' 之外的 256 个字节各归一类 */
const uint8_t s_FelisLexClassMap[256] =
{
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 1u, 2u, 3u, 4u, 4u, 5u, 6u, 6u, 6u, 7u, 8u, 9u, 10u, 11u,
    12u, 13u, 14u, 14u, 14u, 14u, 14u, 14u, 14u, 14u, 15u, 15u, 15u, 15u, 15u, 16u,
    17u, 18u, 19u, 20u, 20u, 21u, 22u, 23u, 23u, 23u, 23u, 23u, 23u, 23u, 23u, 23u,
    23u, 23u, 23u, 23u, 23u, 23u, 23u, 23u, 24u, 25u, 25u, 26u, 26u, 26u, 26u, 27u,
    28u, 29u, 30u, 31u, 31u, 32u, 33u, 34u, 34u, 34u, 34u, 34u, 34u, 34u, 34u, 34u,
    34u, 34u, 34u, 34u, 34u, 34u, 34u, 34u, 35u, 36u, 36u, 37u, 37u, 37u, 37u, 37u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
    0u, 0u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u,
    37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u,
    0u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u, 37u,
    0u, 37u, 37u, 37u, 37u, 0u, 0u, 0u, 0u, 37u, 37u, 37u, 37u, 0u, 0u, 0u
};
const uint16_t s_FelisLexClassCount = 38u;

/* IDENT：[A-Za-z_][A-Za-z0-9_]*(\.[A-Za-z_][A-Za-z0-9_]*)*（3 状态 × 38 字符类） */
static const uint16_t s_FelisDfaIDENTTrans[3][38] =
{
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 1u, 2u, 1u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 1u },
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u },
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 0u, 1u, 2u, 2u, 2u, 1u, 1u, 1u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 1u, 2u, 1u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 1u }
};
static const uint8_t s_FelisDfaIDENTAccept[3] = { 0u, 0u, 1u };

/* NUMBER：0[xX][0-9a-fA-F]+|0[bB][01]+|[0-9]+(\.[0-9]+)?([eE][+-]?[0-9]+)?|\.[0-9]+([eE][+-]?[0-9]+)?（13 状态 × 38 字符类） */
static const uint16_t s_FelisDfaNUMBERTrans[13][38] =
{
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 1u, 6u, 7u, 8u, 8u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 9u, 9u, 9u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 10u, 10u, 10u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 2u, 6u, 2u, 6u, 6u, 10u, 10u, 10u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 11u, 11u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 12u, 12u, 12u, 6u, 6u, 6u, 12u, 12u, 12u, 12u, 12u, 6u, 6u, 6u, 6u, 6u, 6u, 12u, 12u, 12u, 12u, 12u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 1u, 6u, 8u, 8u, 8u, 6u, 6u, 6u, 6u, 4u, 6u, 3u, 6u, 6u, 5u, 6u, 6u, 6u, 6u, 6u, 4u, 6u, 3u, 6u, 6u, 5u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 1u, 6u, 8u, 8u, 8u, 6u, 6u, 6u, 6u, 6u, 6u, 3u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 3u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 9u, 9u, 9u, 6u, 6u, 6u, 6u, 6u, 6u, 3u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 3u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 10u, 10u, 10u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 11u, 11u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u },
    { 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 6u, 12u, 12u, 12u, 6u, 6u, 6u, 12u, 12u, 12u, 12u, 12u, 6u, 6u, 6u, 6u, 6u, 6u, 12u, 12u, 12u, 12u, 12u, 6u, 6u, 6u, 6u }
};
static const uint8_t s_FelisDfaNUMBERAccept[13] = { 0u, 0u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 1u, 1u, 1u };

/* SQUOTE：'[^']*'（4 状态 × 38 字符类） */
static const uint16_t s_FelisDfaSQUOTETrans[4][38] =
{
    { 1u, 1u, 1u, 1u, 1u, 2u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u },
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u },
    { 2u, 2u, 2u, 2u, 2u, 3u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u },
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u }
};
static const uint8_t s_FelisDfaSQUOTEAccept[4] = { 0u, 0u, 0u, 1u };

/* STRING："[^"]*"（4 状态 × 38 字符类） */
static const uint16_t s_FelisDfaSTRINGTrans[4][38] =
{
    { 1u, 2u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u },
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u },
    { 2u, 3u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u },
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u }
};
static const uint8_t s_FelisDfaSTRINGAccept[4] = { 0u, 0u, 0u, 1u };

/* SYSVAR：\$[?#A-Za-z_][A-Za-z0-9_]*（4 状态 × 38 字符类） */
static const uint16_t s_FelisDfaSYSVARTrans[4][38] =
{
    { 1u, 1u, 1u, 2u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u },
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u },
    { 1u, 1u, 3u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 3u, 1u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 1u, 3u, 1u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 1u },
    { 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 1u, 3u, 3u, 3u, 1u, 1u, 1u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 1u, 3u, 1u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 3u, 1u }
};
static const uint8_t s_FelisDfaSYSVARAccept[4] = { 0u, 0u, 0u, 1u };

/* %token regex 声明的 Token DFA：与固定字面量一起做最长匹配 */
const FelisLexDfa_T s_FelisRegexDfas[FELIS_REGEX_COUNT] =
{
    { &s_FelisDfaIDENTTrans[0][0], s_FelisDfaIDENTAccept, 3u, 0u, 1u },
    { &s_FelisDfaNUMBERTrans[0][0], s_FelisDfaNUMBERAccept, 13u, 0u, 6u },
    { &s_FelisDfaSQUOTETrans[0][0], s_FelisDfaSQUOTEAccept, 4u, 0u, 1u },
    { &s_FelisDfaSTRINGTrans[0][0], s_FelisDfaSTRINGAccept, 4u, 0u, 1u },
    { &s_FelisDfaSYSVARTrans[0][0], s_FelisDfaSYSVARAccept, 4u, 0u, 1u }
};
const FelisTokenType_T s_FelisRegexTypes[FELIS_REGEX_COUNT] =
{
    TOKEN_IDENT,
    TOKEN_NUMBER,
    TOKEN_SQUOTE,
    TOKEN_STRING,
    TOKEN_SYSVAR
};
const int32_t s_FelisRegexOrders[FELIS_REGEX_COUNT] =
{
    4,
    0,
    2,
    1,
    3
};

/* %commit 声明的片段 DFA：与 %token 一起做最长匹配；
 * 同长度时按声明序，先声明优先（skip 命中直接丢掉）。 */
const FelisLexDfa_T s_FelisCommitDfas[1] =
{
    { NULL, NULL, 0u, 0u, 0u }
};
const char *const s_FelisCommitTypes[1] =
{
    NULL
};
const uint8_t s_FelisCommitSkips[1] =
{
    0u
};
const int32_t s_FelisCommitOrders[1] =
{
    0
};

/** @brief 用 DFA 执行受预算控制的最长前缀匹配。
 * @param pDfa DFA。@param pText 文本。@param length 输入字节数。
 * @param pLimits 可空的预算。@return 匹配状态、长度与执行步数。
 */
PeRegexResult Felis_LexDfaMatchEx(const FelisLexDfa_T *pDfa, const char *pText,
                                 size_t length, const PeRegexLimits *pLimits)
{
    PeRegexResult result;
    PeRegexLimits limits;
    size_t at, best = 0;
    uint16_t state;
    int found;
    memset(&result, 0, sizeof(result));
    memset(&limits, 0, sizeof(limits));
    if (pLimits != NULL) limits = *pLimits;
    if (!limits.maxSteps) limits.maxSteps = 1000000u;
    if ((pDfa == NULL) || (pText == NULL)) return result;
    state = pDfa->startState;
    found = pDfa->pAccept[state] != 0;
    for (at = 0; at < length; ++at) {
        uint8_t cls;
        if (limits.cancel != NULL && limits.cancel(limits.userData)) {
            result.status = PE_REGEX_CANCELLED; return result;
        }
        if (result.steps >= limits.maxSteps) {
            result.status = PE_REGEX_LIMIT; return result;
        }
        ++result.steps;
        cls = s_FelisLexClassMap[(unsigned char)pText[at]];
        state = pDfa->pTrans[(uint32_t)state * (uint32_t)s_FelisLexClassCount + cls];
        if (state == pDfa->trapState) break;
        if (pDfa->pAccept[state] != 0u) { best = at + 1; found = 1; }
    }
    result.status = found ? PE_REGEX_MATCH : PE_REGEX_NO_MATCH;
    result.byteLength = found ? best : 0;
    return result;
}
/** @brief 使用配置预算匹配并保存结果。@param pDfa DFA。
 * @param pText 输入。@param length 输入字节数。@return 前缀字节数。
 */
uint32_t Felis_LexDfaMatchLength(const FelisLexDfa_T *pDfa, const char *pText, size_t length)
{
    if (s_FelisRegexResult.status < 0) return 0;
    s_FelisRegexResult = Felis_LexDfaMatchEx(pDfa, pText, length, &s_FelisRegexLimits);
    return s_FelisRegexResult.status == PE_REGEX_MATCH ? (uint32_t)s_FelisRegexResult.byteLength : 0;
}
/** @brief 兼容以 NUL 结束的输入。@param pDfa DFA。@param pText 文本。@return 字节数。 */
uint32_t Felis_LexDfaMatch(const FelisLexDfa_T *pDfa, const char *pText)
{
    return pText == NULL ? 0 : Felis_LexDfaMatchLength(pDfa, pText, strlen(pText));
}

