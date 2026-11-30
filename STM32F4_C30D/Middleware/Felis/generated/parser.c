/**
 * parser.c —— custom 运行时：语义值类型 / 栈 / 内存管理由 %code … %endcode 提供
 * 由 HareParse 自动生成（IELR(1)）
 *
 * 语义值类型 FelisValue_T 由用户在 parser_user.h 中定义（POD 即可），
 * 生成器只按普通 C 表达式翻译语义动作。
 */

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "parser_user.h"

#define PARSER_USER_HEADER_INCLUDED 1

#include "parser.h"
#include "parser_token.h"

/** @brief 保留本轮首个正则资源失败，避免被恢复流程的通用状态遮蔽。
 * @param status 普通解析状态。@return 正则资源错误或原状态。
 */
static int32_t Felis_AdjustStatus(int32_t status)
{
#ifdef FELIS_HAS_REGEX_RUNTIME
    const PeRegexResult *result = Felis_GetLastRegexResult();
    if (result->status < 0) return (int32_t)result->status;
#endif
    return status;
}

typedef struct __ParseResult_T
{
    FelisValue_T value;
} ParseResult_T;

/* 分析表定义在 parser_table.c，由链接器解析 */
extern const int32_t s_FelisAction[91][35];
extern const uint16_t s_FelisGoto[91][16];
extern const uint16_t s_FelisProductionLength[];
extern const uint16_t s_FelisProductionLhs[];
/* 每一行「期望的 Token」：语法错误时用来填 FelisError_T::expected */
#define FELIS_EXPECTED_ROW_COUNT 91u
extern const uint16_t s_FelisExpectedStart[92];
extern const uint16_t s_FelisExpectedData[];
/* 期望集为空时的兜底说明（LL 说「产生式」、LR 说「动作」） */
#define FELIS_EXPECTED_FALLBACK "该状态下无可用动作"

/* custom 运行时 IELR(1) 专属结构：语义值类型 FelisValue_T 由用户提供。 */
typedef struct __FelisLRStack_T
{
    uint16_t states[FELIS_MAX_STACK_DEPTH];
    /* 栈上每个槽位的文法符号，用统一编号：终结符就是 Token 号
     * （0 .. 35-1），非终结符是 35 + 非终结符
     * 编号。两段不重叠，运行时光看这个数就能认出是哪个文法符号——%destructor
     * 要靠它查「这个槽位绑的是哪个 %union 成员」。 */
    uint16_t symbols[FELIS_MAX_STACK_DEPTH];
    FelisValue_T values[FELIS_MAX_STACK_DEPTH];
    char names[FELIS_MAX_STACK_DEPTH][FELIS_MAX_NAME_LENGTH];
    uint16_t top;
} FelisLRStack_T;

typedef struct __FelisCtx_T
{
    const FelisToken_T *pTokens;
    uint32_t tokenCount;
    uint32_t tokenPosition;
    const char *pText;
    uint32_t textPosition;
    uint32_t line;
    uint32_t column;
    uint8_t textMode;
    uint8_t ownsCurrentValue;
    int32_t errorStatus;   /* 错误恢复状态：>0 表示正处在恢复过程中 */
    char lexeme[FELIS_MAX_STRING_LENGTH];
    FelisToken_T current;
#if FELIS_LOOKAHEAD_K > 1
    /* LR(k) / LALR(k)：current 之后的 k-1 个 Token（窗口头是 current） */
    FelisToken_T lookahead[FELIS_LOOKAHEAD_K - 1u];
#endif
} FelisCtx_T;

typedef struct __FelisLexRule_T
{
    const char *pText;
    uint32_t length;
    FelisTokenType_T type;
    uint8_t blankFirst;   /* 首字节是空白 / \b 通配：跳空白时要先看它能不能命中 */
    uint8_t wildcard;     /* 含 \b 通配：命中后词素按输入抄一份 */
    int32_t order;        /* 词法声明序（%commit 同长度比较用） */
} FelisLexRule_T;

/* 一次解析里累积的错误（最多 FELIS_MAX_ERRORS 条）：GetLastError 返回最后
 * 一条，GetErrorCount / GetError 用来遍历全部。 */
static FelisError_T s_FelisErrors[FELIS_MAX_ERRORS];
static uint32_t s_FelisErrorCount = 0u;
static FelisCtx_T s_FelisContext;
/* %commit 收集到的片段（模块级单例，与 s_FelisErrors 同一套口径：不放
 * FelisCtx_T 里，免得每次解析的 PARSER_MEMSET 把上一批指针冲掉导致泄漏）。 */
static FelisCommitList s_FelisCommits;

/**
 * @brief 释放 %commit 容器里的内存并清零（每次解析开始时先调一次）。
 * @retval 无。
 */
void Felis_FreeCommits(void)
{
    int32_t index = 0;
    if (s_FelisCommits.items != NULL) {
        for (index = 0; index < s_FelisCommits.count; index++) {
            free(s_FelisCommits.items[index].text);
        }
        free(s_FelisCommits.items);
    }
    s_FelisCommits.items = NULL;
    s_FelisCommits.count = 0;
    s_FelisCommits.capacity = 0;
}

/**
 * @brief 取 %commit 容器（只读；调用方不要 free）。
 * @retval 容器（非 NULL）。
 */
const FelisCommitList *Felis_GetCommits(void)
{
    return &s_FelisCommits;
}

/**
 * @brief 追加一条 %commit 片段（文本按 length 拷贝一份，堆分配）。
 * @param pToken 片段起始位置。
 * @param pType 类型名（静态字符串，不拷贝）。
 * @param pText 原文起点。
 * @param length 原文长度（字节）。
 * @retval 状态码；内存不够时返回 FELIS_ERR_STACK。
 */
static int32_t Felis_CommitAppend(const FelisToken_T *pToken,
                                   const char *pType, const char *pText,
                                   uint32_t length)
{
    char *pCopy = NULL;
    FelisCommit *pItems = NULL;
    int32_t capacity = 0;
    if (s_FelisCommits.count > 0 &&
        s_FelisCommits.items[s_FelisCommits.count - 1].offset >= pToken->offset) {
        return FELIS_OK; /* 回溯重读的片段已在容器里。 */
    }
    pCopy = (char *)malloc((size_t)length + 1u);
    if (pCopy == NULL) { return FELIS_ERR_STACK; }
    PARSER_MEMCPY(pCopy, pText, length);
    pCopy[length] = '\0';
    if (s_FelisCommits.count >= s_FelisCommits.capacity) {
        capacity = (s_FelisCommits.capacity == 0)
                       ? 8 : (s_FelisCommits.capacity * 2);
        pItems = (FelisCommit *)realloc(
            s_FelisCommits.items, (size_t)capacity * sizeof(FelisCommit));
        if (pItems == NULL) {
            free(pCopy);
            return FELIS_ERR_STACK;
        }
        s_FelisCommits.items = pItems;
        s_FelisCommits.capacity = capacity;
    }
    s_FelisCommits.items[s_FelisCommits.count].line = (int)pToken->line;
    s_FelisCommits.items[s_FelisCommits.count].column = pToken->column;
    s_FelisCommits.items[s_FelisCommits.count].offset = pToken->offset;
    s_FelisCommits.items[s_FelisCommits.count].type = pType;
    s_FelisCommits.items[s_FelisCommits.count].text = pCopy;
    s_FelisCommits.count++;
    return FELIS_OK;
}

/** 
 * @brief 清空错误表（每次解析开始时调用）。
 * @retval 无。
 */
static void Felis_ClearErrors(void)
{
    /* 读取端只访问 [0, count)；count == 0 时 GetLastError 借用 0 号槽位，
       所以只需把 0 号清成全零，不必每次 memset 整张错误表。 */
    PARSER_MEMSET(&s_FelisErrors[0], 0, sizeof(s_FelisErrors[0]));
    s_FelisErrorCount = 0u;
#ifdef FELIS_HAS_REGEX_RUNTIME
    Felis_ResetRegexResult();
#endif
    /* %commit：上一批片段的内存要在这里还掉（谁分配、谁释放） */
    Felis_FreeCommits();
}

/** @brief 当前运行时使用的错误提示函数。 */
static FelisErrorFormatter s_FelisErrorFormatter = NULL;
/** @brief 调用方的错误提示上下文。 */
static void *s_FelisErrorFormatterData = NULL;

/** @brief 设置运行时的错误提示函数。
 * @param formatter 空指针恢复默认提示。
 * @param userData 调用方持有的上下文。
 */
void Felis_SetErrorFormatter(FelisErrorFormatter formatter, void *userData)
{
    s_FelisErrorFormatter = formatter;
    s_FelisErrorFormatterData = userData;
}

/** 
 * @brief 追加一条错误。
 *
 * 错误表满了就不再记（调用方用 Felis_GetErrorCount() 判满并停止恢复）。
 * @param code 错误码。
 * @param line 行。
 * @param column 列。
 * @param pMessage 说明。
 * @retval 无。
 */
static void Felis_SetError(int32_t code, uint32_t line, uint32_t column,
                            const char *pMessage)
{
    FelisError_T *pEntry = NULL;
    if (s_FelisErrorCount >= (uint32_t)FELIS_MAX_ERRORS)
    {
        return;
    }
    pEntry = &s_FelisErrors[s_FelisErrorCount++];
    pEntry->code = code;
    pEntry->line = line;
    pEntry->column = column;
    /* 消息可能比字段长（例如带「期望 Token」列表的错误），按字段容量
     * 截断：%.*s 让编译期就能看清不会溢出，也避免 -Wformat-truncation。*/
    snprintf(pEntry->message, sizeof(pEntry->message),
             "%.*s", (int)(sizeof(pEntry->message) - 1u),
             (pMessage != NULL) ? pMessage : "解析错误");
    if (s_FelisErrorFormatter != NULL) {
        char defaultMessage[sizeof(pEntry->message)];
        memcpy(defaultMessage, pEntry->message, sizeof(defaultMessage));
        s_FelisErrorFormatter(code, line, column, defaultMessage,
            pEntry->message, (uint32_t)sizeof(pEntry->message), s_FelisErrorFormatterData);
        pEntry->message[sizeof(pEntry->message) - 1u] = '\0';
    }
    pEntry->tokenType = 0u;
    pEntry->state = 0u;
    pEntry->expectedCount = 0u;
    pEntry->expectedTotal = 0u;
    pEntry->tokenText[0] = '\0';
#ifdef FELIS_ERROR_CONTEXT
    pEntry->context[0] = '\0';
#endif
}

#ifdef FELIS_ERROR_CONTEXT
/** 
 * @brief 把出错那一行的原文与 ^ 指示写进错误的 context 字段（文本模式才有源文）。 
 * @param pCtx 上下文。 
 * @param pEntry 错误记录。 
 * @param line 行号。 
 * @param column 列号。 
 * @retval 无。 
 */
static void Felis_BuildErrorContext(FelisCtx_T *pCtx, FelisError_T *pEntry,
                                     uint32_t line, uint32_t column)
{
    const char *pLine = NULL;
    uint32_t current = 1u;
    uint32_t index = 0u;
    uint32_t start = 0u;
    uint32_t end = 0u;
    uint32_t caret = 0u;
    if ((pCtx == NULL) || (pCtx->textMode == 0u) || (pCtx->pText == NULL)) {
        pEntry->context[0] = '\0';
        return;
    }
    /* 找到第 line 行的起点 */
    pLine = pCtx->pText;
    for (index = 0u; pLine[index] != '\0'; index++) {
        if (pLine[index] == '\n') {
            current++;
            if (current == line) { start = index + 1u; break; }
        }
    }
    if (current != line) { pEntry->context[0] = '\0'; return; }
    /* 行的终点（不含换行），空白行也别把 caret 挤出去 */
    end = start;
    while ((pLine[end] != '\0') && (pLine[end] != '\n') && (pLine[end] != '\r')) {
        end++;
    }
    caret = (column > 0u) ? (column - 1u) : 0u;
    if (caret > end - start) { caret = end - start; }
    /* 太长就截断：保留出错列附近的一段 */
    if ((end - start) > 60u) {
        uint32_t keep = caret;
        if (keep > 40u) { keep = 40u; }
        start += keep;
        caret -= keep;
        end = start + 60u;
        if (end > start) { /* 只用于提示，不做越界检查之外的保证 */ }
    }
    {
        int used = snprintf(pEntry->context, sizeof(pEntry->context),
                            "%.*s\n%*s^", (int)(end - start), pLine + start,
                            (int)caret, "");
        (void)used;
    }
}
#endif /* FELIS_ERROR_CONTEXT */

/** 
 * @brief 记一条「只期望某一个 Token」的语法错误（例如终结符不匹配）。 
 * @param pCtx 上下文。 
 * @param expectedType 期望的 Token 类型。 
 * @retval 无。 
 */
FELIS_UNUSED static void Felis_SetExpectedOneError(FelisCtx_T *pCtx, uint32_t expectedType)
{
    char text[160];
    FelisError_T *pEntry = NULL;
    const char *pTokenName = Felis_TokenName(pCtx->current.type);
    const char *pExpected = Felis_TokenName((FelisTokenType_T)expectedType);
    if (s_FelisErrorCount >= (uint32_t)FELIS_MAX_ERRORS) { return; }
    snprintf(text, sizeof(text), "语法错误：期望 %s，实际是 %s",
             (pExpected != NULL) ? pExpected : "?",
             (pTokenName != NULL) ? pTokenName : "?");
    Felis_SetError(FELIS_ERR_EXPECTED, pCtx->current.line, pCtx->current.column,
                    text);
    if (s_FelisErrorCount == 0u) { return; }
    pEntry = &s_FelisErrors[s_FelisErrorCount - 1u];
    pEntry->tokenType = (uint32_t)pCtx->current.type;
    pEntry->expected[0] = expectedType;
    pEntry->expectedCount = 1u;
    pEntry->expectedTotal = 1u;
    {
        char lexeme[FELIS_ERROR_TOKEN_TEXT];
        Felis_TokenText(&pCtx->current, lexeme, sizeof(lexeme));
        snprintf(pEntry->tokenText, sizeof(pEntry->tokenText), "%.*s",
                 (int)(sizeof(pEntry->tokenText) - 1u), lexeme);
    }
#ifdef FELIS_ERROR_CONTEXT
    Felis_BuildErrorContext(pCtx, pEntry, pCtx->current.line,
                             pCtx->current.column);
#endif
}

/** 
 * @brief 记一条「语法错误」：填实际 Token、期望集合、状态与词素，并生成说明。 
 *
 * 说明五档统一：期望集非空时是「期望 A / B 之一，实际是 C」（只列前 4 个，
 * 其余用「等 N 个」带过；只有一个期望时不写「之一」），期望集为空时是
 * FELIS_EXPECTED_FALLBACK。期望集合由生成期算好，运行时按状态（LL 模式按
 * 栈顶非终结符）从 s_FelisExpected* 表里取。
 * @param pCtx 上下文。 
 * @param pStack 分析栈（LR 模式用；LL 模式传 NULL）。 
 * @param state 出错时的状态号（LL 模式传栈顶符号编号）。 
 * @retval 无。 
 */
FELIS_UNUSED static void Felis_SetSyntaxError(FelisCtx_T *pCtx, uint32_t state)
{
    FelisError_T *pEntry = NULL;
    uint32_t expected[FELIS_MAX_EXPECTED];
    uint32_t expectedCount = 0u;
    uint32_t expectedTotal = 0u;
    uint32_t slot = 0u;
    uint32_t at = 0u;
    char text[160];
    uint32_t used = 0u;
    int written = 0;
    const char *pTokenName = NULL;
    if (s_FelisErrorCount >= (uint32_t)FELIS_MAX_ERRORS) { return; }
    /* 期望集合：生成期算好的「这一行有动作的列」 */
    if (state < FELIS_EXPECTED_ROW_COUNT) {
        const uint32_t begin = s_FelisExpectedStart[state];
        const uint32_t end = s_FelisExpectedStart[state + 1u];
        expectedTotal = end - begin;
        for (at = begin; (at < end) && (slot < FELIS_MAX_EXPECTED); at++) {
            expected[slot++] = s_FelisExpectedData[at];
        }
        expectedCount = slot;
    }
    /* 说明：期望 X / Y 之一，实际是 Z */
    pTokenName = Felis_TokenName(pCtx->current.type);
    if (pTokenName == NULL) { pTokenName = "?"; }
    written = snprintf(text, sizeof(text), "语法错误：");
    if (written > 0) { used = (uint32_t)written; }
    if (expectedTotal == 0u) {
        written = snprintf(text + used, sizeof(text) - used, "%s",
                           FELIS_EXPECTED_FALLBACK);
        if (written > 0) { used += (uint32_t)written; }
    } else {
        /* 消息只列前 4 个期望 Token（其余用「等 N 个」带过） */
        const uint32_t listed = (expectedCount > 4u) ? 4u : expectedCount;
        for (at = 0u; (at < listed) && (used < sizeof(text)); at++) {
            const char *pName = Felis_TokenName((FelisTokenType_T)expected[at]);
            written = snprintf(text + used, sizeof(text) - used,
                               (at == 0u) ? "期望 %s" : " / %s",
                               (pName != NULL) ? pName : "?");
            if (written > 0) { used += (uint32_t)written; }
        }
        if (expectedTotal > 1u) {
            if (expectedTotal > listed) {
                written = snprintf(text + used, sizeof(text) - used,
                                   " 等 %u 个", (unsigned)expectedTotal);
                if (written > 0) { used += (uint32_t)written; }
                written = snprintf(text + used, sizeof(text) - used, "之一");
                if (written > 0) { used += (uint32_t)written; }
            } else {
                written = snprintf(text + used, sizeof(text) - used, " 之一");
                if (written > 0) { used += (uint32_t)written; }
            }
        }
        written = snprintf(text + used, sizeof(text) - used, "，实际是 %s",
                           pTokenName);
        if (written > 0) { used += (uint32_t)written; }
    }
    /* 码：期望集合可用时细分「意外 Token / 提前 EOF」，否则退回笼统的 -21 */
    {
        int32_t code = FELIS_ERR_SYNTAX;
        if (expectedTotal > 0u) {
            code = (pCtx->current.type == TOKEN_END)
                       ? FELIS_ERR_UNEXPECTED_EOF
                       : FELIS_ERR_EXPECTED;
        }
        Felis_SetError(code, pCtx->current.line, pCtx->current.column, text);
    }
    if (s_FelisErrorCount == 0u) { return; }
    pEntry = &s_FelisErrors[s_FelisErrorCount - 1u];
    pEntry->tokenType = (uint32_t)pCtx->current.type;
    pEntry->state = state;
    pEntry->expectedCount = expectedCount;
    pEntry->expectedTotal = expectedTotal;
    for (at = 0u; at < expectedCount; at++) {
        pEntry->expected[at] = expected[at];
    }
    {
        char lexeme[FELIS_ERROR_TOKEN_TEXT];
        Felis_TokenText(&pCtx->current, lexeme, sizeof(lexeme));
        snprintf(pEntry->tokenText, sizeof(pEntry->tokenText), "%.*s",
                 (int)(sizeof(pEntry->tokenText) - 1u), lexeme);
    }
#ifdef FELIS_ERROR_CONTEXT
    Felis_BuildErrorContext(pCtx, pEntry, pCtx->current.line,
                             pCtx->current.column);
#endif
}

/** 
 * @brief 获取最后一条错误（没有错误时返回一条全零的记录）。 
 * @retval 只读错误结构。 
 */
const FelisError_T *Felis_GetLastError(void)
{
    if (s_FelisErrorCount == 0u)
    {
        return &s_FelisErrors[0];
    }
    return &s_FelisErrors[s_FelisErrorCount - 1u];
}

/** 
 * @brief 取本次解析累积的错误条数。 
 * @retval 错误条数（0 表示没有错误）。 
 */
uint32_t Felis_GetErrorCount(void)
{
    return s_FelisErrorCount;
}

/** 
 * @brief 取第 index 条错误。 
 * @param index 下标（0 起）。 
 * @retval 只读错误结构；越界返回 NULL。 
 */
const FelisError_T *Felis_GetError(uint32_t index)
{
    if (index >= s_FelisErrorCount)
    {
        return NULL;
    }
    return &s_FelisErrors[index];
}

/** 
 * @brief 取当前 lookahead 的文本（动作里的 $token）。 
 *
 * 借用上下文的 lexeme 缓冲，所以只在「同一个 Token 还没被消费掉」的语义动作里
 * 有效——动作跑完就作废，要长期保存请自己拷一份。 
 * @param pCtx 上下文。 
 * @retval 词素文本（永远不会是 NULL）。 
 */
static const char *Felis_CurrentTokenText(FelisCtx_T *pCtx)
{
    if (pCtx == NULL) { return ""; }
    Felis_TokenText(&pCtx->current, pCtx->lexeme, sizeof(pCtx->lexeme));
    /* 注：固定字面量 Token（例如 ";"）的 pName / name 都是空的，这里拿到的是
     * Felis_TokenText 退回的类型名（SEMI）而不是字面量本身——字面量在词法
     * 规则表里，而那张表与这个函数不在同一个编译段落，要拿得单独开个接口。 */
    return pCtx->lexeme;
}

/**
 * @brief 取当前 lookahead 的位置（行 / 列 1 起，offset 是 UTF-8 字节偏移）。
 *
 * 语义动作里的 `$line` / `$column` 读的就是这里的值；没有上下文（还没解析）
 * 时返回 0 / 0 / 0。
 * @retval 位置（值返回）。
 */
FelisLocation Felis_CurrentLocation(void)
{
    FelisLocation location;
    location.line = (int)s_FelisContext.current.line;
    location.column = (int)s_FelisContext.current.column;
    location.offset = (int)s_FelisContext.current.offset;
    return location;
}

/** 
 * @brief 读取字符并维护行列号。 
 * @param pCtx 上下文。 
 * @retval 当前字符。 
 */
static char Felis_ReadChar(FelisCtx_T *pCtx)
{
    char ch = pCtx->pText[pCtx->textPosition++];
    if (ch == '\n') { pCtx->line++; pCtx->column = 1u; }
    else { pCtx->column++; }
    return ch;
}

static const FelisLexRule_T s_FelisLexRules[] =
{
    { "&&", 2u, TOKEN_ANDAND, 0u, 0u, 21 },
    { "//", 2u, TOKEN_DSLASH, 0u, 0u, 9 },
    { "==", 2u, TOKEN_EQ, 0u, 0u, 15 },
    { ">=", 2u, TOKEN_GE, 0u, 0u, 18 },
    { "<=", 2u, TOKEN_LE, 0u, 0u, 17 },
    { "!=", 2u, TOKEN_NE, 0u, 0u, 16 },
    { "||", 2u, TOKEN_OROR, 0u, 0u, 22 },
    { "&", 1u, TOKEN_AMP, 0u, 0u, 11 },
    { "!", 1u, TOKEN_BANG, 0u, 0u, 14 },
    { ":", 1u, TOKEN_COLON, 0u, 0u, 29 },
    { ",", 1u, TOKEN_COMMA, 0u, 0u, 30 },
    { ".", 1u, TOKEN_DOT, 0u, 0u, 31 },
    { ">", 1u, TOKEN_GT, 0u, 0u, 20 },
    { "{", 1u, TOKEN_LBRACE, 0u, 0u, 27 },
    { "[", 1u, TOKEN_LBRACKET, 0u, 0u, 25 },
    { "(", 1u, TOKEN_LPAREN, 0u, 0u, 23 },
    { "<", 1u, TOKEN_LT, 0u, 0u, 19 },
    { "-", 1u, TOKEN_MINUS, 0u, 0u, 6 },
    { "%", 1u, TOKEN_PERCENT, 0u, 0u, 10 },
    { "|", 1u, TOKEN_PIPE, 0u, 0u, 12 },
    { "+", 1u, TOKEN_PLUS, 0u, 0u, 5 },
    { "?", 1u, TOKEN_QUESTION, 0u, 0u, 32 },
    { "}", 1u, TOKEN_RBRACE, 0u, 0u, 28 },
    { "]", 1u, TOKEN_RBRACKET, 0u, 0u, 26 },
    { ")", 1u, TOKEN_RPAREN, 0u, 0u, 24 },
    { "/", 1u, TOKEN_SLASH, 0u, 0u, 8 },
    { "*", 1u, TOKEN_STAR, 0u, 0u, 7 },
    { "~", 1u, TOKEN_TILDE, 0u, 0u, 13 }
};

/** 
 * @brief 固定字面量命中判断（\b 通配命中任意一个空白字符）。 
 * @param pRule 词法规则。 
 * @param pText 文本起点。 
 * @retval 命中返回 1，否则 0。 
 */
static int32_t Felis_LexRuleHit(const FelisLexRule_T *pRule, const char *pText)
{
    uint32_t index = 0u;
    if (pRule->wildcard == 0u) {
        if (pText[0] != pRule->pText[0]) {
            return 0;
        }
        return (strncmp(pText, pRule->pText, pRule->length) == 0) ? 1 : 0;
    }
    for (index = 0u; index < pRule->length; index++) {
        if (pRule->pText[index] == '\x1f') {
            const unsigned char ch = (unsigned char)pText[index];
            if ((ch != ' ') && (ch != '\t') && (ch != '\n') &&
                (ch != '\v') && (ch != '\f') && (ch != '\r')) {
                return 0;
            }
        } else if (pRule->pText[index] != pText[index]) {
            return 0;
        }
    }
    return 1;
}

/** 
 * @brief 从脚本文本产生 Token。 
 * @param pCtx 上下文。 
 * @param pToken 输出 Token。 
 * @retval 状态码。 
 */
static int32_t Felis_LexNext(FelisCtx_T *pCtx, FelisToken_T *pToken)
{
    const char *pStart = NULL;
    uint32_t length = 0u;
    uint32_t index = 0u;
    char *pLexeme = pCtx->lexeme;
    (void)pLexeme;
    /* %commit 命中时是「吃掉这段原文（收进容器或丢掉）再继续取 Token」，
     * 不是 Token，所以整段套一个循环。 */
    for (;;) {
    while (isspace((unsigned char)pCtx->pText[pCtx->textPosition]) != 0) {
        Felis_ReadChar(pCtx);
    }
    PARSER_MEMSET(pToken, 0, sizeof(*pToken));
    pToken->line = pCtx->line;
    pToken->column = pCtx->column;
    pToken->offset = pCtx->textPosition;
    pStart = &pCtx->pText[pCtx->textPosition];
    if (*pStart == '\0') { pToken->type = TOKEN_END; return FELIS_OK; }

    
        /* 固定字面量与 %token regex / %commit 的 DFA 一起做最长匹配，字面量优先。 */
    {
        const size_t regexRemaining = strlen(pStart);
        uint32_t bestLength = 0u;
        FelisTokenType_T bestType = TOKEN_INVALID;
        uint8_t bestFromRegex = 0u;
        uint8_t bestWildcard = 0u;
        int32_t bestOrder = 0;
        const char *pBestText = NULL;
        for (index = 0u; index < (uint32_t)(sizeof(s_FelisLexRules) /
                                            sizeof(s_FelisLexRules[0]));
             index++) {
            const FelisLexRule_T *pRule = &s_FelisLexRules[index];
            if ((pRule->pText != NULL) &&
                (Felis_LexRuleHit(pRule, pStart) != 0)) {
                unsigned char last =
                    (unsigned char)pRule->pText[pRule->length - 1u];
                unsigned char next = (unsigned char)pStart[pRule->length];
                if (((isalnum(last) != 0) || (last == '_')) &&
                    ((isalnum(next) != 0) || (next == '_'))) {
                    continue;
                }
                if ((uint32_t)pRule->length > bestLength) {
                    bestLength = (uint32_t)pRule->length;
                    bestType = pRule->type;
                    bestFromRegex = 0u;
                    bestWildcard = pRule->wildcard;
                    pBestText = pRule->pText;
                    bestOrder = pRule->order;
                }
            }
        }
        for (uint32_t regexIndex = 0u;
             regexIndex < FELIS_REGEX_COUNT;
             regexIndex++) {
            uint32_t matched = Felis_LexDfaMatchLength(
                &s_FelisRegexDfas[regexIndex], pStart, regexRemaining);
            if (Felis_GetLastRegexResult()->status < 0) return (int32_t)Felis_GetLastRegexResult()->status;
            if (matched > bestLength) {
                bestLength = matched;
                bestType = s_FelisRegexTypes[regexIndex];
                bestFromRegex = 1u;
                bestOrder = s_FelisRegexOrders[regexIndex];
            }
        }
        {
            uint32_t commitLength = 0u;
            uint32_t commitIndex = 0u;
            for (index = 0u; index < FELIS_COMMIT_COUNT; index++) {
                uint32_t matched = Felis_LexDfaMatchLength(
                    &s_FelisCommitDfas[index], pStart, regexRemaining);
                if (Felis_GetLastRegexResult()->status < 0) return (int32_t)Felis_GetLastRegexResult()->status;
                if (matched > commitLength) {
                    commitLength = matched;
                    commitIndex = index;
                }
            }
            /* %commit：与 Token 规则共用一份最长匹配；同长度时按声明序，
             * 先声明优先（skip 命中不算 Token，直接丢掉）。 */
            if ((commitLength != 0u) &&
                ((commitLength > bestLength) ||
                 ((commitLength == bestLength) &&
                  ((bestType == TOKEN_INVALID) ||
                   (s_FelisCommitOrders[commitIndex] < bestOrder))))) {
                if (s_FelisCommitSkips[commitIndex] == 0u) {
                    if (Felis_CommitAppend(pToken,
                                            s_FelisCommitTypes[commitIndex],
                                            pStart,
                                            commitLength) != FELIS_OK) {
                        return FELIS_ERR_LEXER;
                    }
                }
                for (length = 0u; length < commitLength; length++) {
                    Felis_ReadChar(pCtx);
                }
                continue;
            }
        }
        if (bestType != TOKEN_INVALID) {
            if (bestLength >= sizeof(pCtx->lexeme)) { return FELIS_ERR_LEXER; }
            for (length = 0u; length < bestLength; length++) {
                Felis_ReadChar(pCtx);
            }
            pToken->type = bestType;
            if (bestFromRegex != 0u) {
                PARSER_MEMCPY(pLexeme, pStart, bestLength);
                pLexeme[bestLength] = '\0';
                pToken->pName = pLexeme;
            } else if (bestWildcard != 0u) {
                /* \b 通配命中：词素要按输入抄一份，不能直接指字面量 */
                PARSER_MEMCPY(pLexeme, pStart, bestLength);
                pLexeme[bestLength] = '\0';
                pToken->pName = pLexeme;
            } else {
                pToken->pName = pBestText;
            }
            return FELIS_OK;
        }
    }

    
    
        /* C 风格标识符默认映射到 VARIABLE。 */
    if ((isalpha((unsigned char)*pStart) != 0) || (*pStart == '_')) {
        while ((isalnum((unsigned char)pCtx->pText[pCtx->textPosition]) != 0) ||
               (pCtx->pText[pCtx->textPosition] == '_')) {
            if (length + 1u >= sizeof(pCtx->lexeme)) { return FELIS_ERR_LEXER; }
            pLexeme[length++] = Felis_ReadChar(pCtx);
        }
        pLexeme[length] = '\0';
        pToken->type = TOKEN_VARIABLE;
        pToken->pName = pLexeme;
        return FELIS_OK;
    }

    /* 一条规则都没命中：认不出来的字符（细分码） */
    return FELIS_ERR_LEX_CHAR;
    }
}

/** 
 * @brief 前移 Token。 
 * @param pCtx 上下文。 
 * @retval 状态码。 
 */
static int32_t Felis_Advance(FelisCtx_T *pCtx)
{
    int32_t ret = FELIS_OK;
    if (pCtx->textMode != 0u) {
        ret = Felis_LexNext(pCtx, &pCtx->current);
        if (ret != FELIS_OK) {
            /* 按细分码给一句人话：未闭合字符串 / 认不出来的字符 / 其它 */
            const char *pWhy = (ret == FELIS_ERR_LEX_UNTERMINATED)
                                   ? "字符串没有闭合"
                                   : ((ret == FELIS_ERR_LEX_CHAR)
                                          ? "认不出来的字符"
                                          : (ret == FELIS_ERR_REGEX_LIMIT ? "正则匹配超出资源预算" :
                                             ret == FELIS_ERR_REGEX_CANCELLED ? "正则匹配已取消" :
                                             ret == FELIS_ERR_REGEX_MEMORY ? "正则匹配内存不足" : "词法解析失败"));
            Felis_SetError(ret, pCtx->current.line, pCtx->current.column,
                            pWhy);
            pCtx->current.type = TOKEN_INVALID;
            return ret;
        }
    } else if (pCtx->tokenPosition < pCtx->tokenCount) {
        pCtx->current = pCtx->pTokens[pCtx->tokenPosition++];
    } else {
        PARSER_MEMSET(&pCtx->current, 0, sizeof(pCtx->current));
        pCtx->current.type = TOKEN_END;
    }
    return FELIS_OK;
}

/** 
 * @brief IELR(1) 分析栈入栈（custom）。 
 * @param pStack 分析栈。 
 * @param state 新状态。 
 * @param symbol 文法符号编号。 
 * @param value 语义值。 
 * @param pName 变量名。 
 * @retval 状态码。 
 */
static int32_t Felis_LRPush(FelisLRStack_T *pStack, uint16_t state,
                             uint16_t symbol, FelisValue_T value,
                             const char *pName)
{
    if (pStack->top >= FELIS_MAX_STACK_DEPTH) { return FELIS_ERR_STACK; }
    pStack->states[pStack->top] = state;
    pStack->symbols[pStack->top] = symbol;
    pStack->values[pStack->top] = value;
    if (pName != NULL) {
        size_t nameLength = strlen(pName);
        char *pDestination = pStack->names[pStack->top];
        if (nameLength >= sizeof(pStack->names[pStack->top])) {
            nameLength = sizeof(pStack->names[pStack->top]) - 1u;
        }
        memcpy(pDestination, pName, nameLength);
        pDestination[nameLength] = '\0';
    } else {
        pStack->names[pStack->top][0] = '\0';
    }
    pStack->top++;
    return FELIS_OK;
}

/** 
 * @brief 错误恢复时弹掉栈顶一个槽位，并按 §5 清理它的语义值。 
 *
 * 语义值的内存归用户所有，所以只调可选的 PARSER_USER_DISCARD_VALUE 钩子；
 * %tree 的树节点由运行时自己释放。 
 * @param pStack 分析栈。 
 * @retval 无。 
 */
FELIS_UNUSED static void Felis_LRDiscardTop(FelisLRStack_T *pStack)
{
    if (pStack->top == 0u) { return; }
    pStack->top--;
#ifdef PARSER_USER_DISCARD_VALUE
    PARSER_USER_DISCARD_VALUE(&pStack->values[pStack->top]);
#endif
}

/** 
 * @brief yyerrok：清除错误状态，后续语法错误照常上报。 
 * @param pCtx 上下文。 
 * @retval 无。 
 */
FELIS_UNUSED static void Felis_LrYyErrOk(FelisCtx_T *pCtx)
{
    pCtx->errorStatus = 0;
}

#if FELIS_LOOKAHEAD_K > 1
/** 
 * @brief LR(k) / LALR(k)：把 current 之后的 k-1 个 Token 预先取进窗口。 
 *
 * 窗口头始终是 pCtx->current，所以「不消耗 lookahead」的错误恢复、%sync 的
 * 丢输入循环、yyclearin 都只需要挪动窗口。取到输入末尾之后 Felis_Advance
 * 会给 TOKEN_END，正好就是 ACTION 表用 END 补齐的约定。 
 * @param pCtx 上下文。 
 * @retval 状态码。 
 */
static int32_t Felis_FillLookaheadWindow(FelisCtx_T *pCtx)
{
    const FelisToken_T head = pCtx->current;
    uint32_t index = 0u;
    for (index = 0u; (index + 1u) < FELIS_LOOKAHEAD_K; index++) {
        if (Felis_Advance(pCtx) != FELIS_OK) { return Felis_AdjustStatus(FELIS_ERR_LEXER); }
        pCtx->lookahead[index] = pCtx->current;
    }
    pCtx->current = head;
    return FELIS_OK;
}

/** 
 * @brief LR(k) / LALR(k)：窗口左移一个 Token（current 前进，末尾补一个新 Token）。 
 * @param pCtx 上下文。 
 * @retval 状态码。 
 */
static int32_t Felis_AdvanceWindow(FelisCtx_T *pCtx)
{
    FelisToken_T fresh;
    uint32_t index = 0u;
    if (Felis_Advance(pCtx) != FELIS_OK) { return Felis_AdjustStatus(FELIS_ERR_LEXER); }
    fresh = pCtx->current;
    pCtx->current = pCtx->lookahead[0];
    for (index = 0u; (index + 1u) < (FELIS_LOOKAHEAD_K - 1u); index++) {
        pCtx->lookahead[index] = pCtx->lookahead[index + 1u];
    }
    pCtx->lookahead[FELIS_LOOKAHEAD_K - 2u] = fresh;
    return FELIS_OK;
}

/** 
 * @brief 把 k 个 Token 的窗口编成一个整数（低位是窗口头）。 
 *
 * Token 号小于终结符个数，所以按 35 进制打包；k ≤ 3、
 * 终结符个数 ≤ 几百时不会溢出 32 位。 
 * @param pCtx 上下文。 
 * @param headType 覆盖窗口头的 Token 号；负数表示用 current。 
 * @retval 打包后的编码。 
 */
static uint64_t Felis_LookaheadCode(const FelisCtx_T *pCtx, int32_t headType)
{
    uint64_t code = (uint64_t)((headType >= 0) ? headType
                                              : (int32_t)pCtx->current.type);
    uint64_t scale = 35u;
    uint32_t index = 0u;
    for (index = 1u; index < FELIS_LOOKAHEAD_K; index++) {
        code += (uint64_t)pCtx->lookahead[index - 1u].type * scale;
        scale *= 35u;
    }
    return code;
}

/** 
 * @brief 二分查找窗口对应的归约列。 
 * @param code Felis_LookaheadCode 的结果。 
 * @retval 列号；没有这一列返回 -1。 
 */
static int32_t Felis_FindLookaheadColumn(uint64_t code)
{
    int32_t low = 0;
    int32_t high = (int32_t)FELIS_LOOKAHEAD_COLUMN_COUNT - 1;
    while (low <= high) {
        const int32_t mid = low + (high - low) / 2;
        const int64_t midCode = s_FelisLookaheadCode[mid];
        if ((uint64_t)midCode == code) {
            return (int32_t)s_FelisLookaheadColumn[mid];
        }
        if ((uint64_t)midCode < code) { low = mid + 1; } else { high = mid - 1; }
    }
    return -1;
}

/** 
 * @brief 两层查表：先按 k 元组展望符查归约列，再按窗口首个 Token 查移进。 
 * @param pCtx 上下文。 
 * @param state 当前状态。 
 * @param headType 覆盖窗口头的 Token 号（错误恢复时传 FELIS_TOKEN_ERROR）；
 *        负数表示用 current。 
 * @retval ACTION 表项：0 出错、>0 移进、<0 归约、INT32_MAX 接受。 
 */
static int32_t Felis_LookupWindowAction(const FelisCtx_T *pCtx, uint16_t state,
                                         int32_t headType)
{
    const int32_t head = (headType >= 0) ? headType
                                         : (int32_t)pCtx->current.type;
    const int32_t column = Felis_FindLookaheadColumn(
        Felis_LookaheadCode(pCtx, headType));
    if (column >= 0) {
        const int32_t reduced = s_FelisReduce[state][column];
        if (reduced != 0) { return reduced; }
    }
    return s_FelisAction[state][head];
}
#endif /* FELIS_LOOKAHEAD_K > 1 */

/** 
 * @brief yyclearin：丢弃当前 lookahead Token（下一个 Token 由主循环再取）。 
 * @param pCtx 上下文。 
 * @retval 无。 
 */
FELIS_UNUSED static void Felis_LrYyClearIn(FelisCtx_T *pCtx)
{
    if (pCtx->current.type != TOKEN_END)
    {
#if FELIS_LOOKAHEAD_K > 1
        (void)Felis_AdvanceWindow(pCtx);
#else
        (void)Felis_Advance(pCtx);
#endif
    }
}

/** 
 * @brief 由用户在 %code … %endcode 中提供的 Token 语义值转换钩子。
 * @param pToken 当前 Token。 
 * @retval 语义值；未定义 PARSER_USER_TOKEN_VALUE 时返回零值。 
 */
static FelisValue_T Felis_UserTokenValue(const FelisToken_T *pToken)
{
#ifdef PARSER_USER_TOKEN_VALUE
    return PARSER_USER_TOKEN_VALUE(pToken);
#else
    FelisValue_T zero;
    (void)pToken;
    PARSER_MEMSET(&zero, 0, sizeof(zero));
    return zero;
#endif
}

/** 
 * @brief 移进：把当前 Token 的语义值压栈（custom）。 
 * @param pCtx 上下文。 
 * @param pStack 分析栈。 
 * @param state 移进目标状态。 
 * @retval 状态码。 
 */
static int32_t Felis_LRShift(FelisCtx_T *pCtx, FelisLRStack_T *pStack,
                              uint16_t state)
{
    FelisValue_T value = Felis_UserTokenValue(&pCtx->current);
    const char *pName = (pCtx->current.pName != NULL) ?
                        pCtx->current.pName : pCtx->current.name;
    if (Felis_LRPush(pStack, state, (uint16_t)pCtx->current.type,
                         value, pName) != FELIS_OK) {
        return FELIS_ERR_STACK;
    }
    return FELIS_OK;
}

/** 
 * @brief 归约：执行语义动作、弹出右部、按 GOTO 压回结果（custom）。 
 * @param pCtx 上下文。 
 * @param stack 分析栈（动作里的 $n 直接读它的槽位）。 
 * @param production 产生式编号。 
 * @retval 状态码。 
 */
static int32_t Felis_LRReduce(FelisCtx_T *pCtx, FelisLRStack_T *stack,
                               uint16_t production)
{
    uint32_t length = s_FelisProductionLength[production];
    uint16_t lhs = s_FelisProductionLhs[production];
    uint32_t base = 0u;
    uint16_t state = 0u;
    ParseResult_T result;

    if ((uint32_t)stack->top < length) { return FELIS_ERR_STACK; }
    base = (uint32_t)stack->top - length;
    (void)base;
    PARSER_MEMSET(&result, 0, sizeof(result));
    switch (production) {
        case 0u:
        {
            memset(&result.value, 0, sizeof(result.value));
            break;
        }
        case 1u:
        {
#line 97 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_ADD, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1020 "parser.c"
            
            break;
        }
        case 2u:
        {
#line 98 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_SUB, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1028 "parser.c"
            
            break;
        }
        case 3u:
        {
#line 99 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1036 "parser.c"
            
            break;
        }
        case 4u:
        {
#line 73 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_AND, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1044 "parser.c"
            
            break;
        }
        case 5u:
        {
#line 74 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1052 "parser.c"
            
            break;
        }
        case 6u:
        {
#line 143 "felis_expr.gram"
            result.value = FLA_Arg(stack->values[stack->top - 1u + 0u], -1);
#line 1060 "parser.c"
            
            break;
        }
        case 7u:
        {
#line 144 "felis_expr.gram"
            result.value = FLA_Arg(stack->values[stack->top - 3u + 2u], stack->values[stack->top - 3u + 0u]);
#line 1068 "parser.c"
            
            break;
        }
        case 8u:
        {
#line 81 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_BAND, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1076 "parser.c"
            
            break;
        }
        case 9u:
        {
#line 82 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1084 "parser.c"
            
            break;
        }
        case 10u:
        {
#line 77 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_BOR, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1092 "parser.c"
            
            break;
        }
        case 11u:
        {
#line 78 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1100 "parser.c"
            
            break;
        }
        case 12u:
        {
#line 137 "felis_expr.gram"
            result.value = stack->values[stack->top - 3u + 1u];
#line 1108 "parser.c"
            
            break;
        }
        case 13u:
        {
#line 85 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_EQ, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1116 "parser.c"
            
            break;
        }
        case 14u:
        {
#line 86 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_NE, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1124 "parser.c"
            
            break;
        }
        case 15u:
        {
#line 87 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1132 "parser.c"
            
            break;
        }
        case 16u:
        {
#line 69 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_OR, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1140 "parser.c"
            
            break;
        }
        case 17u:
        {
#line 70 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1148 "parser.c"
            
            break;
        }
        case 18u:
        {
#line 66 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1156 "parser.c"
            
            break;
        }
        case 19u:
        {
#line 139 "felis_expr.gram"
            result.value = FLA_KV(stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u], -1);
#line 1164 "parser.c"
            
            break;
        }
        case 20u:
        {
#line 140 "felis_expr.gram"
            result.value = FLA_KV(stack->values[stack->top - 5u + 2u], stack->values[stack->top - 5u + 4u], stack->values[stack->top - 5u + 0u]);
#line 1172 "parser.c"
            
            break;
        }
        case 21u:
        {
#line 102 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_MUL, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1180 "parser.c"
            
            break;
        }
        case 22u:
        {
#line 103 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_DIV, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1188 "parser.c"
            
            break;
        }
        case 23u:
        {
#line 104 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_IDIV, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1196 "parser.c"
            
            break;
        }
        case 24u:
        {
#line 105 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_MOD, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1204 "parser.c"
            
            break;
        }
        case 25u:
        {
#line 106 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1212 "parser.c"
            
            break;
        }
        case 26u:
        {
#line 115 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1220 "parser.c"
            
            break;
        }
        case 27u:
        {
#line 116 "felis_expr.gram"
            result.value = FLA_Index(stack->values[stack->top - 4u + 0u], stack->values[stack->top - 4u + 2u]);
#line 1228 "parser.c"
            
            break;
        }
        case 28u:
        {
#line 117 "felis_expr.gram"
            result.value = FLA_Method(stack->values[stack->top - 5u + 0u], stack->values[stack->top - 5u + 2u], -1);
#line 1236 "parser.c"
            
            break;
        }
        case 29u:
        {
#line 118 "felis_expr.gram"
            result.value = FLA_Try(stack->values[stack->top - 2u + 0u]);
#line 1244 "parser.c"
            
            break;
        }
        case 30u:
        {
#line 119 "felis_expr.gram"
            result.value = FLA_Method(stack->values[stack->top - 6u + 0u], stack->values[stack->top - 6u + 2u], stack->values[stack->top - 6u + 4u]);
#line 1252 "parser.c"
            
            break;
        }
        case 31u:
        {
#line 122 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1260 "parser.c"
            
            break;
        }
        case 32u:
        {
#line 123 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1268 "parser.c"
            
            break;
        }
        case 33u:
        {
#line 124 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1276 "parser.c"
            
            break;
        }
        case 34u:
        {
#line 125 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1284 "parser.c"
            
            break;
        }
        case 35u:
        {
#line 126 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1292 "parser.c"
            
            break;
        }
        case 36u:
        {
#line 127 "felis_expr.gram"
            result.value = stack->values[stack->top - 3u + 1u];
#line 1300 "parser.c"
            
            break;
        }
        case 37u:
        {
#line 128 "felis_expr.gram"
            result.value = FLA_Call(stack->values[stack->top - 3u + 0u], -1);
#line 1308 "parser.c"
            
            break;
        }
        case 38u:
        {
#line 129 "felis_expr.gram"
            result.value = FLA_Call(stack->values[stack->top - 4u + 0u], stack->values[stack->top - 4u + 2u]);
#line 1316 "parser.c"
            
            break;
        }
        case 39u:
        {
#line 130 "felis_expr.gram"
            result.value = FLA_Array(-1);
#line 1324 "parser.c"
            
            break;
        }
        case 40u:
        {
#line 131 "felis_expr.gram"
            result.value = FLA_Array(stack->values[stack->top - 3u + 1u]);
#line 1332 "parser.c"
            
            break;
        }
        case 41u:
        {
#line 132 "felis_expr.gram"
            result.value = FLA_Dict(stack->values[stack->top - 1u + 0u]);
#line 1340 "parser.c"
            
            break;
        }
        case 42u:
        {
#line 90 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_LT, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1348 "parser.c"
            
            break;
        }
        case 43u:
        {
#line 91 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_LE, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1356 "parser.c"
            
            break;
        }
        case 44u:
        {
#line 92 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_GT, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1364 "parser.c"
            
            break;
        }
        case 45u:
        {
#line 93 "felis_expr.gram"
            result.value = FLA_Bin(FELISOP_GE, stack->values[stack->top - 3u + 0u], stack->values[stack->top - 3u + 2u]);
#line 1372 "parser.c"
            
            break;
        }
        case 46u:
        {
#line 94 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1380 "parser.c"
            
            break;
        }
        case 47u:
        {
#line 109 "felis_expr.gram"
            result.value = FLA_Unary(FELISOP_NOT, stack->values[stack->top - 2u + 1u]);
#line 1388 "parser.c"
            
            break;
        }
        case 48u:
        {
#line 110 "felis_expr.gram"
            result.value = FLA_Unary(FELISOP_BNOT, stack->values[stack->top - 2u + 1u]);
#line 1396 "parser.c"
            
            break;
        }
        case 49u:
        {
#line 111 "felis_expr.gram"
            result.value = FLA_Unary(FELISOP_NEG, stack->values[stack->top - 2u + 1u]);
#line 1404 "parser.c"
            
            break;
        }
        case 50u:
        {
#line 112 "felis_expr.gram"
            result.value = stack->values[stack->top - 1u + 0u];
#line 1412 "parser.c"
            
            break;
        }
        default: return FELIS_ERR_SYNTAX;
    }
    stack->top = (uint16_t)base;
    if (stack->top == 0u) {
        Felis_SetError(FELIS_ERR_STACK, pCtx->current.line,
                        pCtx->current.column, "IELR 归约后栈为空");
        return FELIS_ERR_STACK;
    }
    state = s_FelisGoto[stack->states[stack->top - 1u]][lhs];
    if (state == UINT16_MAX) {
        Felis_SetError(FELIS_ERR_SYNTAX, pCtx->current.line,
                        pCtx->current.column, "IELR GOTO 表没有匹配项");
        return FELIS_ERR_SYNTAX;
    }
    /* 归约压回的符号用统一编号（非终结符 + 终结符个数），见 FelisLRStack_T */
    if (Felis_LRPush(stack, state, (uint16_t)(lhs + 35u),
                      result.value, NULL) != FELIS_OK) {
        return FELIS_ERR_STACK;
    }
    return FELIS_OK;
}

#ifdef FELIS_HAS_SYNC_TOKENS
/** 
 * @brief panic reduce：%sync 恢复时先把栈顶状态上待归约的项做掉。 
 *
 * 语法错误常常出现在「归约到一半」的构造里（例如 `1 + + 2` 卡在 
 * `expr PLUS . term`），这时栈上没有任何状态能直接移进同步 Token；沿着 
 * 归约链做掉待归约的项，才能回到语句边界那种能移进同步 Token 的状态。 
 * 空产生式归约不会缩短栈，这里跳过它以免原地打转。 
 * @param pCtx 上下文。 
 * @param pStack 分析栈。 
 * @param state 栈顶状态。 
 * @retval FELIS_OK 表示做掉了一次归约；其它值表示这个状态没有可归约的项。 
 */
static int32_t Felis_LRPanicReduce(FelisCtx_T *pCtx, FelisLRStack_T *pStack,
                                    uint16_t state
                                    )
{
#if FELIS_LOOKAHEAD_K > 1
    /* LR(k)：归约动作在第二层（按 k 元组展望符建列）。这里跟 k = 1 一样
     * 「只要这个状态有可归约的项就做掉」，所以扫全部列而不是只查当前窗口
     * 那一列——错误发生时窗口恰恰可能不在任何展望符集合里（那正是 LR(k)
     * 提前发现错误的方式），只查当前列会找不到任何可归约的项。 */
    uint32_t column = 0u;
    for (column = 0u; column < FELIS_LOOKAHEAD_COLUMN_COUNT; column++)
    {
        const int32_t action = s_FelisReduce[state][column];
        uint16_t production = 0u;
        if (action >= 0) { continue; }
        production = (uint16_t)(-action - 1);
        if (s_FelisProductionLength[production] == 0u)
        {
            /* 空产生式归约不缩短栈：跳过它接着找别的项，不要直接放弃 */
            continue;
        }
        if ((uint32_t)pStack->top < s_FelisProductionLength[production])
        {
            return FELIS_ERR_SYNTAX;
        }
        return Felis_LRReduce(pCtx, pStack, production
                               );
    }
    return FELIS_ERR_SYNTAX;
#else
    uint32_t terminal = 0u;
    for (terminal = 0u; terminal < 35u; terminal++)
    {
        const int32_t action = s_FelisAction[state][terminal];
        uint16_t production = 0u;
        if (action >= 0) { continue; }
        production = (uint16_t)(-action - 1);
        if (s_FelisProductionLength[production] == 0u)
        {
            /* 空产生式归约不缩短栈：跳过它接着找别的项，不要直接放弃 */
            continue;
        }
        if ((uint32_t)pStack->top < s_FelisProductionLength[production])
        {
            return FELIS_ERR_SYNTAX;
        }
        return Felis_LRReduce(pCtx, pStack, production
                               );
    }
    return FELIS_ERR_SYNTAX;
#endif
}
#endif

/** 
 * @brief 语法错误恢复：error 产生式优先，%sync 兜底。 
 *
 * 返回 FELIS_OK 表示已经找到一个恢复点（主循环继续），其它值表示无法恢复。 
 * @param pCtx 上下文。 
 * @param pStack 分析栈。 
 * @retval 状态码。 
 */
static int32_t Felis_LRRecover(FelisCtx_T *pCtx, FelisLRStack_T *pStack
                                )
{

    /* ① 已经在错误状态里：先丢掉当前 lookahead 再试，避免同一处连续刷屏 */
    if (pCtx->errorStatus > 0)
    {
        while (pCtx->current.type != TOKEN_END)
        {
#if FELIS_LOOKAHEAD_K > 1
            if (Felis_AdvanceWindow(pCtx) != FELIS_OK) { return Felis_AdjustStatus(FELIS_ERR_LEXER); }
#else
            if (Felis_Advance(pCtx) != FELIS_OK) { return Felis_AdjustStatus(FELIS_ERR_LEXER); }
#endif
#if FELIS_LOOKAHEAD_K > 1
            if (((uint32_t)pCtx->current.type < 35u) &&
                (Felis_LookupWindowAction(
                     pCtx, pStack->states[pStack->top - 1u], -1) != 0))
#else
            if (((uint32_t)pCtx->current.type < 35u) &&
                (s_FelisAction[pStack->states[pStack->top - 1u]]
                               [pCtx->current.type] != 0))
#endif
            {
                pCtx->errorStatus = (int32_t)FELIS_ERROR_RECOVERY_TOKENS;
                return FELIS_OK;
            }
        }
        return FELIS_ERR_SYNTAX;
    }
    /* ② error 产生式：弹栈到能移进 error 的状态，把 error 当伪 Token 移进
     *    （不消耗 lookahead，继续用同一个 Token 走主循环） */
#ifdef FELIS_TOKEN_ERROR
    while (pStack->top > 0u)
    {
        /* 只看移进层：这里要的是「能不能把 error 移进」，不看按 k 元组展望符
         * 的归约列（k = 1 时移进与归约本来就在同一层，行为一致） */
        const int32_t action =
            s_FelisAction[pStack->states[pStack->top - 1u]][FELIS_TOKEN_ERROR];
        if (action > 0)
        {
            FelisValue_T placeholder;
            PARSER_MEMSET(&placeholder, 0, sizeof(placeholder));
            if (Felis_LRPush(pStack, (uint16_t)(action - 1u),
                              (uint16_t)FELIS_TOKEN_ERROR, placeholder,
                              "error") != FELIS_OK)
            {
                return FELIS_ERR_STACK;
            }
            pCtx->errorStatus = (int32_t)FELIS_ERROR_RECOVERY_TOKENS;
            return FELIS_OK;
        }
        Felis_LRDiscardTop(pStack);
    }
#endif
#ifdef FELIS_HAS_SYNC_TOKENS
    /* ③ %sync panic mode：弹栈到能移进某个同步 Token 的状态，再丢输入到它。
     *    弹栈之前先做掉栈顶状态上待归约的项（panic reduce），否则「归约到
     *    一半」的错误（例如 `1 + + 2`）找不到任何能移进同步 Token 的状态。*/
    {
        uint32_t reduceBudget = 256u;
        while (pStack->top > 0u)
        {
            const uint16_t state = pStack->states[pStack->top - 1u];
            if (Felis_LRCanShiftSyncToken(state) != 0u)
            {
                while ((pCtx->current.type != TOKEN_END) &&
                       (Felis_IsSyncToken((uint16_t)pCtx->current.type) == 0u))
                {
#if FELIS_LOOKAHEAD_K > 1
                    if (Felis_AdvanceWindow(pCtx) != FELIS_OK)
#else
                    if (Felis_Advance(pCtx) != FELIS_OK)
#endif
                    {
                        return Felis_AdjustStatus(FELIS_ERR_LEXER);
                    }
                }
                if (pCtx->current.type == TOKEN_END)
                {
                    return FELIS_ERR_SYNTAX;
                }
                {
                    /* 同上：同步 Token 只走移进层（CanShift 判据也是它） */
                    const int32_t action =
                        s_FelisAction[state][pCtx->current.type];
                    if (action > 0)
                    {
                        if (Felis_LRShift(
                                pCtx, pStack,
                                (uint16_t)(action - 1u)
                                    ) != FELIS_OK)
                        {
                            return FELIS_ERR_STACK;
                        }
#if FELIS_LOOKAHEAD_K > 1
                        if (Felis_AdvanceWindow(pCtx) != FELIS_OK)
#else
                        if (Felis_Advance(pCtx) != FELIS_OK)
#endif
                        {
                            return Felis_AdjustStatus(FELIS_ERR_LEXER);
                        }
                        pCtx->errorStatus =
                            (int32_t)FELIS_ERROR_RECOVERY_TOKENS;
                        return FELIS_OK;
                    }
                }
            }
            else if ((reduceBudget > 0u) &&
                     (Felis_LRPanicReduce(pCtx, pStack, state
                                           ) == FELIS_OK))
            {
                reduceBudget--;
#if FELIS_LOOKAHEAD_K > 1
                /* LR(k) 的窗口比单 Token 更「挑」：错误常常正好卡在一个待归约
                 * 的项上（窗口不在它的展望符集合里），做掉这个归约之后栈顶
                 * 可能已经能正常走了——那就直接回主循环，别继续弹栈把恢复点
                 * 也弹掉（k = 1 时保持原样）。 */
                if (Felis_LookupWindowAction(
                        pCtx, pStack->states[pStack->top - 1u], -1) != 0)
                {
                    pCtx->errorStatus = (int32_t)FELIS_ERROR_RECOVERY_TOKENS;
                    return FELIS_OK;
                }
#endif
                continue;
            }
            Felis_LRDiscardTop(pStack);
        }
    }
#endif
    return FELIS_ERR_SYNTAX;
}

/** 
 * @brief IELR(1) 主循环：移进 / 归约 / 接受（custom）。 
 * @param pCtx 上下文。 
 * @param pOut 输出语义结果。 
 * @retval 状态码。 
 */
static int32_t Felis_ParseLoopLR(FelisCtx_T *pCtx, FelisValue_T *pOut)
{
    FelisLRStack_T stack;
    FelisValue_T initialValue;
    stack.top = 0u;
    PARSER_MEMSET(&initialValue, 0, sizeof(initialValue));
    if (Felis_LRPush(&stack, 0u, FELIS_INVALID_INDEX, initialValue, NULL)
        != FELIS_OK) {
        return FELIS_ERR_STACK;
    }
    for (;;) {
        uint16_t state = stack.states[stack.top - 1u];
        int32_t action = 0;
        if ((state >= 91u) ||
            ((uint32_t)pCtx->current.type >= 35u)) {
            Felis_SetError(FELIS_ERR_SYNTAX, pCtx->current.line,
                            pCtx->current.column, "IELR 状态或 Token 越界");
            return FELIS_ERR_SYNTAX;
        }
#if FELIS_LOOKAHEAD_K > 1
        /* 两层查表：先按 k 元组展望符查归约列，再按窗口头查移进 */
        action = Felis_LookupWindowAction(pCtx, state, -1);
#else
        action = s_FelisAction[state][pCtx->current.type];
#endif
        if (action == INT32_MAX) {
            *pOut = stack.values[stack.top - 1u];
            return FELIS_OK;
        }
        if (action > 0) {
            if (Felis_LRShift(pCtx, &stack, (uint16_t)(action - 1))
                != FELIS_OK) {
                Felis_SetError(FELIS_ERR_STACK, pCtx->current.line,
                                pCtx->current.column, "IELR 分析栈已满");
                return FELIS_ERR_STACK;
            }
#if FELIS_LOOKAHEAD_K > 1
            if (Felis_AdvanceWindow(pCtx) != FELIS_OK) {
#else
            if (Felis_Advance(pCtx) != FELIS_OK) {
#endif
                return Felis_AdjustStatus(FELIS_ERR_LEXER);
            }
            /* 3 Token 规则：恢复过程中每成功移进一个真实 Token 就递减，
             * 降到 0 就退出错误状态（下一个错误重新上报） */
            if (pCtx->errorStatus > 0) { pCtx->errorStatus--; }
        } else if (action < 0) {
            if (Felis_LRReduce(pCtx, &stack, (uint16_t)(-action - 1))
                != FELIS_OK) {
                return FELIS_ERR_SYNTAX;
            }
        } else {
            /* 已经在错误状态里就不再上报（bison 的 3 Token 规则 / yyerrok 就是
             * 用来控制「什么时候重新开始报错」的） */
            if (pCtx->errorStatus == 0) {
                /* 带上「期望哪些 Token / 实际是哪个 / 状态号 / 词素」 */
                Felis_SetSyntaxError(pCtx, (uint32_t)state);
                /* 错误太多就放弃恢复（错误表满了之后也没什么可报的了） */
                if (Felis_GetErrorCount() >= (uint32_t)FELIS_MAX_ERRORS) {
                    return FELIS_ERR_SYNTAX;
                }
            }
            if (Felis_LRRecover(pCtx, &stack) != FELIS_OK) {
                return FELIS_ERR_SYNTAX;
            }
            continue;
        }
    }
}

/** 
 * @brief 解析 Token 数组（IELR / custom）。 
 * @param pTokens Token 数组。 
 * @param count 数量。 
 * @param pResult 输出语义结果。 
 * @retval 状态码。 
 */
int32_t Felis_Run(const FelisToken_T *pTokens, uint32_t count,
                   FelisValue_T *pResult)
{
    FelisCtx_T *pContext = &s_FelisContext;
    int32_t status = FELIS_OK;
    if (pResult == NULL) { return FELIS_ERR_SYNTAX; }
    PARSER_MEMSET(pContext, 0, sizeof(*pContext));
    Felis_ClearErrors();
    pContext->pTokens = pTokens;
    pContext->tokenCount = count;
    pContext->line = 1u;
    pContext->column = 1u;
    if (Felis_Advance(pContext) != FELIS_OK) { return Felis_AdjustStatus(FELIS_ERR_LEXER); }
#if FELIS_LOOKAHEAD_K > 1
    if (Felis_FillLookaheadWindow(pContext) != FELIS_OK)
    {
        return Felis_AdjustStatus(FELIS_ERR_LEXER);
    }
#endif
    status = Felis_ParseLoopLR(pContext, pResult);
    return Felis_AdjustStatus(status);
}

/** 
 * @brief 解析脚本文本（IELR / custom）。 
 * @param pText 输入文本。 
 * @param pResult 输出语义结果。 
 * @retval 状态码。 
 */
int32_t Felis_RunText(const char *pText, FelisValue_T *pResult)
{
    FelisCtx_T *pContext = &s_FelisContext;
    int32_t status = FELIS_OK;
    if ((pText == NULL) || (pResult == NULL)) { return FELIS_ERR_SYNTAX; }
    PARSER_MEMSET(pContext, 0, sizeof(*pContext));
    Felis_ClearErrors();
    pContext->pText = pText;
    pContext->textMode = 1u;
    pContext->line = 1u;
    pContext->column = 1u;
    if (Felis_Advance(pContext) != FELIS_OK) { return Felis_AdjustStatus(FELIS_ERR_LEXER); }
#if FELIS_LOOKAHEAD_K > 1
    if (Felis_FillLookaheadWindow(pContext) != FELIS_OK)
    {
        return Felis_AdjustStatus(FELIS_ERR_LEXER);
    }
#endif
    status = Felis_ParseLoopLR(pContext, pResult);
    return Felis_AdjustStatus(status);
}

