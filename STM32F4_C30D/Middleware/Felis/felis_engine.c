/**
 * @file felis_engine.c
 * @brief Embedded sh executor. Fully iterative: no C call-stack recursion.
 *
 * Design authority: doc/06 section 10. Statements are compiled into a flat
 * bytecode array by an explicit-stack compiler (Compile), then run by an
 * explicit program-counter VM (RunCode). Expressions are handled by the
 * HareParse-generated table-driven LR parser through Felis_Eval (itself using
 * an explicit state stack). Both layers therefore avoid C recursion.
 *
 * Output goes through cmd_io so stdout/stderr stay separated. The write-only
 * variables $stdio and $stderr emit expanded text to the two streams.
 */
#include "felis_engine.h"
#include "felis_expr.h"
#include "felis_ast.h"

#include "cmd_io.h"
#ifdef FL_HAVE_RUNTIME_POOL
#include "pool.h"
#include "cmd_runtime.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* ------------------------------------------------------------------ */
/* context / global state                                              */
/* ------------------------------------------------------------------ */

/* Values are FLVal_T from felis_value.h: variable-length strings plus the
 * array/dict/set/tuple collection types, all reference counted. */

typedef struct
{
    int      used;
    uint32_t hash;     /* cached FNV-1a of name, valid when used != 0 */
    FLVal_T  val;
} VarSlot_T;

/* FNV-1a over the variable name. A 32-bit bucket filter lets UserVarIndex
 * skip strcmp for all but the one slot whose hash matches. */
/**
 * @brief  FNV-1a 变量名哈希，用于变量表的开放寻址查找
 * @param  name: 变量名（含 $ 前缀）
 * @retval 32 位哈希值
 */
static uint32_t VarHash(const char *name)
{
    uint32_t h = 2166136261u;
    while (*name != '\0')
    {
        h ^= (uint8_t)*name++;
        h *= 16777619u;
    }
    return h;
}

/* Upper bound on `global` declarations per function call. */
#define FL_GLOBAL_MAX   8U

typedef struct
{
    uint16_t comX;
    int32_t  status;               /* $? */
    VarSlot_T vars[FL_VAR_COUNT];  /* $ variables (unified) */
    char     names[FL_VAR_COUNT][24];
    /* lightweight error propagation */
    FLVal_T  lastError;            /* err(): nil when no error */
    int      propagate;            /* set by `?` / `guard`; aborts current frame */
    /* lazy block collection */
    int      collecting;
    int      depth;
    char     buf[FL_BLOCK_BUF_SIZE];
    int      len;
    int      lines;
    /* Variables declared `global` by the running function body. Slots listed
     * here are exempt from the call-exit rollback, so assignment to them
     * updates the caller's variable - the same opt-in Python provides. Cleared
     * when the function returns. */
    uint16_t globals[FL_GLOBAL_MAX];
    uint8_t  globalCount;
} Context_T;

/* Snapshot of the whole variable table, taken when a user function is entered
 * and restored when it returns. This is what makes function bodies properly
 * scoped: a local assignment such as `$tmp := 1` inside a function no longer
 * leaks into the caller, and a function cannot silently clobber a global.
 *
 * The table is small and fixed (FL_VAR_COUNT slots), so the snapshot is a flat
 * array rather than a stack of name/value pairs. Values are reference-counted,
 * so copying a slot is a refcount bump, not a deep copy. */
typedef struct
{
    VarSlot_T slots[FL_VAR_COUNT];
    /* No status: True must survive across a call so errors are observable. */
} VarSnapshot_T;

typedef struct
{
    const char    *name;
    ShCommandFunc_T func;
} CmdReg_T;

#define FL_CMD_MAX  48
static CmdReg_T s_Cmds[FL_CMD_MAX];
static int s_CmdCount;
static Context_T s_Ctx[FL_COM_COUNT];
static int s_Inited;
/* Pointer to the context currently being executed; used by VarReader so
 * expression evaluation sees per-channel variables and the right $?. */
static Context_T *s_ActiveCtx;


/* timer tasks */
typedef struct
{
    int      used;
    int      periodic;
    uint32_t period;    /* in 10ms ticks */
    uint32_t countdown;
    uint16_t comX;
    char     src[FL_TIMER_SRC_SIZE];
} Timer_T;
static Timer_T s_Timers[FL_TIMER_COUNT];

/* user-defined functions */
#define FL_FUNC_MAX     16U
#define FL_FUNC_NAME    24U
#define FL_FUNC_PARAMS  8U
#define FL_FUNC_BODY    256U
#define FL_CALL_MAX     8U

typedef struct
{
    int   used;
    char  name[FL_FUNC_NAME];
    char  params[FL_FUNC_PARAMS][FL_FUNC_NAME];
    int   paramCount;
    char  body[FL_FUNC_BODY];
} FuncDef_T;
static FuncDef_T s_Funcs[FL_FUNC_MAX];
static int s_FuncCount;
static int s_CallDepth;

/* static-analysis: externally declared variables and their types */
#define FL_DECL_MAX 32
typedef struct { char name[24]; char type; } Decl_T;
static Decl_T s_Decls[FL_DECL_MAX];
static int s_DeclCount;
static int s_CheckEnabled = 1;

/* ------------------------------------------------------------------ */
/* variable helpers                                                    */
/* ------------------------------------------------------------------ */

/**
 * @brief  按名称查找用户变量槽（内部函数）
 * @param  ctx: 通道上下�?
 * @param  name: 变量名（不含前缀 $�?
 * @retval 槽下标；未命中返�?-1
 * @note   先比较预存哈希再比较字符串，加速命中判定�?
 */
static int UserVarIndex(Context_T *ctx, const char *name)
{
    uint32_t h = VarHash(name);
    int i;
    for (i = 0; i < FL_VAR_COUNT; i++)
    {
        if (ctx->vars[i].used && ctx->vars[i].hash == h &&
            strcmp(ctx->names[i], name) == 0) return i;
    }
    return -1;
}

/**
 * @brief  取变量槽，不存在则新建（内部函数�?
 * @param  ctx: 通道上下�?
 * @param  name: 变量�?
 * @retval 槽下标；槽满返回 -1
 */
static int UserVarEnsure(Context_T *ctx, const char *name)
{
    int idx = UserVarIndex(ctx, name);
    if (idx >= 0) return idx;
    for (idx = 0; idx < FL_VAR_COUNT; idx++)
    {
        if (!ctx->vars[idx].used)
        {
            ctx->vars[idx].used = 1;
            ctx->vars[idx].hash = VarHash(name);
            FLVal_Reset(&ctx->vars[idx].val);
            snprintf(ctx->names[idx], sizeof(ctx->names[idx]), "%s", name);
            return idx;
        }
    }
    return -1;
}


/* Variable reader callback for the expression evaluator. Uses the active
 * context set before each statement's expression evaluation. */
/**
 * @brief  变量读取回调：按名字解析 $变量/系统变量/字典下标，供表达式求值
 * @param  name: 变量名（如 $x、$?、$sensor["us0"]）
 * @param  out: 输出值
 * @retval 0 找到；-1 无活动上下文或变量不存在
 */
static int VarReader(const char *name, FelisValueData_T *out)
{
    Context_T *ctx = s_ActiveCtx;
    FLVal_Reset(out);
    if (ctx == NULL) return -1;

    if (strcmp(name, "$?") == 0 || strcmp(name, "$#") == 0)
    {
        out->kind = FELISV_INT;
        out->i = ctx->status;
        return 0;
    }
    if (name[0] == '$')
    {
        /* Unified namespace: every $xxx is a variable holding any FLVal_T,
         * including array/dict/set/tuple. $? and $# are handled above. */
        int idx = UserVarIndex(ctx, name);
        if (idx < 0) return -1;
        FLVal_Copy(out, &ctx->vars[idx].val);
        return 0;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* generic scanning helpers                                            */
/* ------------------------------------------------------------------ */

/**
 * @brief  跳过空白字符（内部函数）
 * @param  pp: 指向扫描指针的指针，前移至首个非空白�?
 * @retval �?
 */
static void SkipSpaces(const char **pp)
{
    while (**pp == ' ' || **pp == '\t') (*pp)++;
}

/**
 * @brief  判断是否为标识符字符（内部函数）
 * @param  c: 输入字符
 * @retval 是字母、数字或下划线返回非 0
 */
static int IsIdentChar(char c)
{
    return (isalnum((unsigned char)c) != 0) || c == '_';
}

/** Find the index of the char matching open, honoring quotes+nesting.
 *  s[start] must be the opening char. Returns -1 if not found. */
/**
 * @brief  查找与 s[start] 处开括号匹配的闭括号下标，支持引号与嵌套
 * @note   s[start] 必须是开括号；未找到返回 -1。
 * @param  s 待扫描字符串
 * @param  start 起始位置
 * @param  open 开括号字符
 * @param  close 闭括号字符
 * @retval 匹配的闭括号下标；未找到返回 -1
 */
static int FindMatching(const char *s, int start, char open, char close)
{
    int depth = 0;
    int i = start;
    char quote = 0;
    if (s == NULL || s[start] != open) return -1;
    while (s[i] != '\0')
    {
        char c = s[i];
        if (quote)
        {
            if (c == '\\' && s[i + 1] != '\0') { i += 2; continue; }
            if (c == quote) quote = 0;
        }
        else
        {
            if (c == '"' || c == '\'') quote = c;
            else if (c == open) depth++;
            else if (c == close)
            {
                depth--;
                if (depth == 0) return i;
            }
        }
        i++;
    }
    return -1;
}

/** Locate first '{' at/after from and return its matching '}' index. */
/**
 * @brief  从 from 起查找第一个 '{' 并返回其匹配的 '}' 下标
 * @param  s 待扫描字符串
 * @param  from 起始位置
 * @param  pOpen 输出开括号下标可为 NULL
 * @retval 匹配的 '}' 下标；未找到返回 -1
 */
static int FindBlock(const char *s, int from, int *pOpen)
{
    int i = from;
    char quote = 0;
    while (s[i] != '\0')
    {
        char c = s[i];
        if (quote)
        {
            if (c == '\\' && s[i + 1] != '\0') { i += 2; continue; }
            if (c == quote) quote = 0;
        }
        else
        {
            if (c == '"' || c == '\'') quote = c;
            else if (c == '{')
            {
                int rb = FindMatching(s, i, '{', '}');
                if (rb < 0) return -1;
                if (pOpen != NULL) *pOpen = i;
                return rb;
            }
        }
        i++;
    }
    return -1;
}

/** Trim leading/trailing whitespace into out. */
/**
 * @brief  去除字符串首尾空白后拷贝到输出缓冲，并保证以 '\0' 结尾
 * @param  s 源字符串
 * @param  len 有效长度
 * @param  out 输出缓冲
 * @param  cap 输出容量
 * @retval 无
 */
static void TrimCopy(const char *s, int len, char *out, size_t cap)
{
    int a = 0, b = len - 1;
    size_t n;
    while (a <= b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
    while (b >= a && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b--;
    n = (b >= a) ? (size_t)(b - a + 1) : 0;
    if (n > cap - 1) n = cap - 1;
    memcpy(out, s + a, n);
    out[n] = '\0';
}

/* ------------------------------------------------------------------ */
/* expression evaluation and text expansion                            */
/* ------------------------------------------------------------------ */

/**
 * @brief  把值渲染进调用方缓冲区（内部函数）
 * @param  v: 源�?
 * @param  buf: 输出缓冲�?
 * @param  cap: 缓冲区容�?
 * @retval �?
 * @note   容量不足时截断，保证 '\0' 结尾�?
 */
static void ValueToString(const FLVal_T *v, char *buf, size_t cap)
{
    FLVal_T tmp;
    FLStr_T *s;
    FLVal_Reset(&tmp);
    FLVal_Copy(&tmp, v);
    s = FLVal_ToStr(&tmp);
    if (s != NULL)
    {
        snprintf(buf, cap, "%s", s->data);
        FLStr_Release(s);
    }
    else buf[0] = '\0';
    FLVal_Clear(&tmp);
}

/** Evaluate an expression string with the active context. */
/**
 * @brief  用当前活动上下文求值表达式字符串
 * @param  expr 表达式文本
 * @param  out 输出求值结果
 * @retval 0 成功；-1 表达式错误
 */
static int EvalExpr(const char *expr, FelisValueData_T *out)
{
    int err = 0, r;
    memset(out, 0, sizeof(*out));
    r = Felis_Eval(expr, out, &err);
    if (r != 0) return -1;
    return 0;
}

/** Evaluate a precompiled expression when available, else parse dynamically.
 *  bc is NULL or a compiled ExprCode_T with count >= 0. With FL_USE_EXPR_BC
 *  disabled this always parses dynamically. */
/**
 * @brief  优先执行预编译表达式字节码，否则动态解析表达式
 * @note   当 FL_USE_EXPR_BC 关闭时总是动态解析。
 * @param  bc 预编译字节码或 NULL
 * @param  expr 表达式文本
 * @param  out 输出结果
 * @retval 0 成功；-1 失败
 */
static int EvalExprBc(const ExprCode_T *bc, const char *expr, FelisValueData_T *out)
{
#if FL_USE_EXPR_BC
    if (bc != NULL && bc->count >= 0)
    {
        memset(out, 0, sizeof(*out));
        return (Felis_RunExprCode(bc, out) == 0) ? 0 : -1;
    }
#else
    (void)bc;
#endif
    return EvalExpr(expr, out);
}

/**
 * @brief  表达式值的真值判断（内部函数�?
 * @param  v: 目标�?
 * @retval �?假；nil、数�?0、空串、空集合为假
 */
static int ExprTruthy(const FelisValueData_T *v)
{
    if (v->kind == FELISV_STR) return -1; /* string as condition is a type error */
    return FLVal_Truthy(v);
}

/** Apply a printf-like format spec to a value into out (used by {expr:fmt}). */
/**
 * @brief  按格式说明把值转换为字符串
 * @note   末尾为 's' 或值为字符串/数组时直接取字符串表示。
 * @param  v 输入值
 * @param  fmt 格式串
 * @param  out 输出缓冲
 * @param  cap 输出容量
 * @retval 无
 */
static void FormatValue(const FelisValueData_T *v, const char *fmt, char *out, size_t cap)
{
    char spec[16];
    size_t n = 0;
    const char *p = fmt;
    FLVal_T tmp;
    FLStr_T *text;
    while (*p != '\0' && n < sizeof(spec) - 1) spec[n++] = *p++;
    spec[n] = '\0';

    FLVal_Reset(&tmp);
    FLVal_Copy(&tmp, v);
    text = FLVal_ToStr(&tmp);
    if (spec[0] == '\0' || spec[strlen(spec) - 1] == 's' ||
        v->kind == FELISV_STR || v->kind >= FELISV_ARRAY)
    {
        if (spec[0] != '\0' && spec[strlen(spec) - 1] == 's' && strlen(spec) > 1)
            snprintf(out, cap, spec, text ? text->data : "");
        else
            snprintf(out, cap, "%s", text ? text->data : "");
        FLStr_Release(text);
        FLVal_Clear(&tmp);
        return;
    }
    {
        char finalFmt[24];
        snprintf(finalFmt, sizeof(finalFmt), "%%%s", spec);
        if (v->kind == FELISV_INT) snprintf(out, cap, finalFmt, (int)v->i);
        else snprintf(out, cap, finalFmt, (double)v->f);
    }
    FLStr_Release(text);
    FLVal_Clear(&tmp);
}

/** Expand a {expr[:fmt]} interpolation at s[pos] (s[pos]=='{'), append to
 *  out. Returns index just after the closing '}' or -1 on error. */
/**
 * @brief  展开单个 ${expr[:fmt]} 插值，把结果写入输出缓冲
 * @param  ctx 执行上下文
 * @param  s 源字符串
 * @param  pos '${' 的起始位置
 * @param  out 输出缓冲
 * @param  cap 输出容量
 * @param  pLen 输出实际写入长度
 * @retval 0 成功；-1 语法错误
 */
static int ExpandOneInterp(Context_T *ctx, const char *s, int pos,
                           char *out, size_t cap, size_t *pLen)
{
    int rb = FindMatching(s, pos, '{', '}');
    int colon = -1;
    int i;
    FelisValueData_T v;
    char expr[128], fmt[32];
    char text[48];
    size_t k;
    if (rb < 0) return -1;
    for (i = pos + 1; i < rb; i++)
    {
        if (s[i] == ':') { colon = i; break; }
    }
    if (colon < 0)
    {
        TrimCopy(s + pos + 1, rb - pos - 1, expr, sizeof(expr));
        fmt[0] = '\0';
    }
    else
    {
        TrimCopy(s + pos + 1, colon - pos - 1, expr, sizeof(expr));
        TrimCopy(s + colon + 1, rb - colon - 1, fmt, sizeof(fmt));
    }
    if (EvalExpr(expr, &v) != 0) return -1;
    FormatValue(&v, fmt, text, sizeof(text));
    FLVal_Clear(&v);
    for (k = 0; text[k] != '\0' && *pLen < cap - 1; k++) out[(*pLen)++] = text[k];
    (void)ctx;
    return rb + 1;
}

/** Execute a command line inside a capture buffer and return the captured
 *  stdout as a newly built literal. Used by {cmd[:i|:f|:s]} substitution. */
static int ExecCommandLine(Context_T *ctx, const char *line,
                           char *capOut, size_t capCap); /* forward */

/**
 * @brief  展开一处命令替�?{cmd}（内部函数）
 * @param  ctx: 通道上下�?
 * @param  s: 展开中的文本
 * @param  pos: '{' 所在下�?
 * @param  out: 输出缓冲�?
 * @param  cap: 输出缓冲区容�?
 * @param  pLen: 输出展开文本长度
 * @retval 前进后的下标；失败返�?-1
 * @note   命令输出�?stdout 捕获后回填文本；嵌套替换递归处理�?
 */
static int ExpandOneCmdSubst(Context_T *ctx, const char *s, int pos,
                             char *out, size_t cap, size_t *pLen)
{
    int rb = FindMatching(s, pos, '{', '}');
    int colon = -1;
    int i;
    char cmd[128], cast = 0;
    char lit[128];
    size_t k;
    if (rb < 0) return -1;
    for (i = pos + 1; i < rb; i++) { if (s[i] == ':') { colon = i; break; } }
    if (colon < 0)
    {
        TrimCopy(s + pos + 1, rb - pos - 1, cmd, sizeof(cmd));
    }
    else
    {
        TrimCopy(s + pos + 1, colon - pos - 1, cmd, sizeof(cmd));
        if (colon + 2 <= rb && s[colon + 2] == '\0' /*guard*/) { }
        if (colon + 1 < rb) cast = s[colon + 1];
    }
    ExecCommandLine(ctx, cmd, lit, sizeof(lit));
    if (lit[0] != '\0')
    {
        size_t ln = strlen(lit);
        if (ln >= 2 && lit[ln - 1] == '\n' && lit[ln - 2] == '\r') lit[ln - 2] = '\0';
        else if (lit[ln - 1] == '\n') lit[ln - 1] = '\0';
    }
    /* Build a literal token for the expression parser. */
    if (cast == 'i' || cast == 'f' || cast == '\0')
    {
        char *endp = NULL;
        long iv;
        double dv;
        if (cast == 'f')
        {
            dv = strtod(lit, &endp);
            if (endp == lit) { snprintf(lit, sizeof(lit), "0"); }
            else snprintf(lit, sizeof(lit), "%.9g", dv);
        }
        else if (cast == 'i')
        {
            iv = strtol(lit, &endp, 0);
            if (endp == lit) { snprintf(lit, sizeof(lit), "0"); }
            else snprintf(lit, sizeof(lit), "%ld", iv);
        }
        else
        {
            /* auto: number if fully numeric, else quoted string */
            endp = NULL;
            dv = strtod(lit, &endp);
            if (endp != lit && *endp == '\0')
            {
                if (strchr(lit, '.') != NULL || strchr(lit, 'e') != NULL ||
                    strchr(lit, 'E') != NULL)
                    snprintf(lit, sizeof(lit), "%.9g", dv);
                else
                    snprintf(lit, sizeof(lit), "%ld", (long)dv);
            }
            else
            {
                char quoted[128];
                snprintf(quoted, sizeof(quoted), "\"%s\"", lit);
                snprintf(lit, sizeof(lit), "%s", quoted);
            }
        }
    }
    else if (cast == 's')
    {
        char quoted[128];
        snprintf(quoted, sizeof(quoted), "\"%s\"", lit);
        snprintf(lit, sizeof(lit), "%s", quoted);
    }
    for (k = 0; lit[k] != '\0' && *pLen < cap - 1; k++) out[(*pLen)++] = lit[k];
    return rb + 1;
}

/** Detect a dictionary literal at s[pos]: '{' followed (after spaces) by a
 *  STRING token, with a top-level ':' before the matching '}'. Such a brace
 *  group is passed through verbatim to the expression parser instead of being
 *  consumed as a command substitution. Returns the index just after the
 *  matching '}' when it is a dict, otherwise -1. */
/**
 * @brief  判断 pos 处是否为合法字典字面量并返回其结束下标
 * @note   键必须是字符串，且至少含一个冒号。
 * @param  s 源字符串
 * @param  pos 起始位置
 * @retval 结束下标；非字典或非法返回 -1
 */
static int DictLiteralEnd(const char *s, int pos)
{
    int rb = FindMatching(s, pos, '{', '}');
    int i, quote = 0, hasColon = 0, seenString = 0;
    if (rb < 0) return -1;
    i = pos + 1;
    while (i < rb && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i >= rb || s[i] != '"') return -1; /* key must be a STRING */
    seenString = 1;
    for (; i < rb; i++)
    {
        char c = s[i];
        if (quote)
        {
            if (c == '\\' && i + 1 < rb) { i++; continue; }
            if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == ':') { hasColon = 1; break; }
    }
    if (seenString && hasColon) return rb + 1;
    return -1;
}

/** Expand an expression text: replaces command substitutions {cmd} (outside
 *  quotes) and interpolations {expr} (inside double quotes) with literals,
 *  and expands $var references. The result is a pure expression string
 *  suitable for Felis_Eval. Iterative, single pass, bounded by cap. */
/**
 * @brief  展开文本中的插值与命令替换，支持引号与转义
 * @note   无特殊字符时走快速路径直接拷贝；$name 引用保留给解析器。
 * @param  ctx 执行上下文
 * @param  text 源文本
 * @param  out 输出缓冲
 * @param  cap 输出容量
 * @retval 无
 */
static void ExpandExpression(Context_T *ctx, const char *text,
                             char *out, size_t cap)
{
    size_t n = 0;
    int i = 0;
    char quote = 0;
    /* Fast path: no interpolation, command substitution, quotes or escapes.
     * '$name' references are deliberately preserved for the parser, so the
     * whole string is already the desired output. Skip the state machine. */
    if (strpbrk(text, "{'\"\\") == NULL)
    {
        size_t len = strlen(text);
        if (len > cap - 1) len = cap - 1;
        memcpy(out, text, len);
        out[len] = '\0';
        return;
    }
    while (text[i] != '\0' && n < cap - 1)
    {
        char c = text[i];
        if (quote)
        {
            if (c == '\\' && text[i + 1] != '\0' && n < cap - 1)
            {
                char e = text[i + 1];
                char ins = e;
                if (e == 'r') ins = '\r';
                else if (e == 'n') ins = '\n';
                else if (e == 't') ins = '\t';
                else ins = e;
                out[n++] = ins;
                i += 2;
                continue;
            }
            if (c == quote) { out[n++] = c; quote = 0; i++; continue; }
            if (c == '{')
            {
                int next = ExpandOneInterp(ctx, text, i, out, cap, &n);
                if (next < 0) { out[n++] = c; i++; }
                else i = next;
                continue;
            }
            out[n++] = c;
            i++;
            continue;
        }
        if (c == '"' || c == '\'')
        {
            out[n++] = c;
            quote = c;
            i++;
            continue;
        }
        if (c == '{')
        {
            int dend = DictLiteralEnd(text, i);
            int next;
            if (dend >= 0)
            {
                /* dictionary literal: copy verbatim; the parser builds it */
                int k;
                for (k = i; k < dend && n < cap - 1; k++) out[n++] = text[k];
                i = dend;
                continue;
            }
            next = ExpandOneCmdSubst(ctx, text, i, out, cap, &n);
            if (next < 0) { out[n++] = c; i++; }
            else i = next;
            continue;
        }
        if (c == '$')
        {
            char name[24];
            size_t k = 0;
            size_t nameLen;
            name[k++] = c;
            i++;
            while (IsIdentChar(text[i]) && k < sizeof(name) - 1)
                name[k++] = text[i++];
            name[k] = '\0';
            /* Keep the reference intact: the LR parser resolves it through
             * VarReader at evaluation time. This preserves a[i] and a.m() */
            nameLen = strlen(name);
            for (k = 0; k < nameLen && n < cap - 1; k++) out[n++] = name[k];
            continue;
        }
        out[n++] = c;
        i++;
    }
    out[n] = '\0';
}

/** Expand variables + {expr[:fmt]} interpolations inside a command word. */
/**
 * @brief  展开单个单词：处理转义字符（\r\n\t）与插值
 * @param  ctx 执行上下文
 * @param  word 源单词
 * @param  out 输出缓冲
 * @param  cap 输出容量
 * @retval 无
 */
static void ExpandWord(Context_T *ctx, const char *word,
                       char *out, size_t cap)
{
    size_t n = 0;
    int i = 0;
    while (word[i] != '\0' && n < cap - 1)
    {
        char c = word[i];
        if (c == '\\' && word[i + 1] != '\0')
        {
            char e = word[i + 1];
            char ins = e;
            if (e == 'r') ins = '\r';
            else if (e == 'n') ins = '\n';
            else if (e == 't') ins = '\t';
            out[n++] = ins;
            i += 2;
            continue;
        }
        if (c == '{')
        {
            int next = ExpandOneInterp(ctx, word, i, out, cap, &n);
            if (next < 0) { out[n++] = c; i++; }
            else i = next;
            continue;
        }
        if (c == '$')
        {
            char name[24];
            size_t k = 0;
            FLVal_T v;
            int found = 0;
            name[k++] = c;
            i++;
            while (IsIdentChar(word[i]) && k < sizeof(name) - 1)
                name[k++] = word[i++];
            name[k] = '\0';
            FLVal_Reset(&v);
            if (strcmp(name, "$?") == 0 || strcmp(name, "$#") == 0)
            {
                v.kind = FELISV_INT; v.i = ctx->status; found = 1;
            }
            else
            {
                int idx = UserVarIndex(ctx, name);
                if (idx >= 0) { FLVal_Copy(&v, &ctx->vars[idx].val); found = 1; }
            }
            if (found)
            {
                char tmp[64];
                ValueToString(&v, tmp, sizeof(tmp));
                for (k = 0; tmp[k] != '\0' && n < cap - 1; k++) out[n++] = tmp[k];
                FLVal_Clear(&v);
            }
            continue;
        }
        out[n++] = c;
        i++;
    }
    out[n] = '\0';
}

/* ------------------------------------------------------------------ */
/* command parsing / execution                                         */
/* ------------------------------------------------------------------ */

/** Parse words from p into argv buffer; handles quotes and escapes. */
/**
 * @brief  把命令行按空白与引号切分为单词数组，处理转义
 * @param  ctx 执行上下文
 * @param  p 命令文本
 * @param  words 输出单词数组
 * @param  maxWords 最大单词数
 * @retval 实际解析出的单词数
 */
static int ParseWords(Context_T *ctx, const char *p, char words[][128],
                      int maxWords)
{
    int argc = 0;
    while (argc < maxWords - 1 && *p != '\0')
    {
        char raw[128];
        const char *start;
        size_t n = 0;
        char quote = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0') break;
        start = p;
        while (*p != '\0')
        {
            char c = *p;
            if (quote)
            {
                if (c == '\\' && p[1] != '\0') { p += 2; continue; }
                if (c == quote) { quote = 0; p++; continue; }
                if (n < sizeof(raw) - 1) raw[n++] = c;
                p++;
                continue;
            }
            if (c == '"' || c == '\'') { quote = c; p++; continue; }
            if (c == ' ' || c == '\t' || c == '|' || c == '>' || c == ';') break;
            if (c == '\\' && p[1] != '\0') { p++; }
            if (n < sizeof(raw) - 1) raw[n++] = *p;
            p++;
        }
        raw[n] = '\0';
        if (n == 0 && start == p) { p++; continue; }
        ExpandWord(ctx, raw, words[argc], sizeof(words[argc]));
        argc++;
    }
    return argc;
}

/** Builtin echo. */
/**
 * @brief  echo 命令实现：输出参数，支持 -n（不换行）与 --stderr
 * @param  comX 串口号
 * @param  argc 参数个数
 * @param  argv 参数列表
 * @retval 0 成功
 */
static int CmdEcho(uint16_t comX, int argc, char **argv)
{
    int i;
    int noNewline = 0;
    int toErr = 0;
    int start = 1; /* argv[0] is the command name */
    if (start < argc && strcmp(argv[start], "-n") == 0) { noNewline = 1; start++; }
    if (start < argc && strcmp(argv[start], "--stderr") == 0) { toErr = 1; start++; }
    for (i = start; i < argc; i++)
    {
        if (i > start)
        {
            if (toErr) CMD_PrintErr(comX, " "); else CMD_Printf(comX, " ");
        }
        if (toErr) CMD_PrintErr(comX, "%s", argv[i]);
        else CMD_Printf(comX, "%s", argv[i]);
    }
    if (!noNewline)
    {
        if (toErr) CMD_PrintErr(comX, "\r\n"); else CMD_Printf(comX, "\r\n");
    }
    return 0;
}

/* gc - release everything the script is holding.
 *
 * Clears every user variable in the current channel, which drops the refcount
 * of whatever collection it held and returns that memory to the pool. Script
 * functions and registered C functions stay: they are code, not data.
 *
 * Only the calling channel is cleared. Each channel has its own variable table,
 * so clearing another one would pull values out from under a script still
 * running there.
 *
 * Dictionaries republished by ScriptBind_Tick ($sensor/$chassis/$status) are
 * rebuilt on the next tick, so clearing them costs at most one frame of
 * telemetry. */
/* Called after gc reset wipes the pool, so modules holding long-lived
 * pointers into it can rebuild them before the next tick writes through them. */
static void (*s_ResetCb)(void) = NULL;

/**
 * @brief  注册内存池重置回调（gc reset 作废池内对象后调用，重建长期持有的指针）
 * @param  cb: 回调函数指针
 * @retval 无
 */
void FL_SetResetCallback(void (*cb)(void)) { s_ResetCb = cb; }

/**
 * @brief  gc 命令实现：清理变量/函数或重置整个内存池
 * @param  comX: 串口号
 * @param  argc: 参数个数
 * @param  argv: 参数列表（stat/reset 等子命令）
 * @retval 0 成功
 */
static int CmdGc(uint16_t comX, int argc, char **argv)
{
    Context_T *ctx;
    int i;
    int freed = 0;
    int fns;
#ifdef FL_HAVE_RUNTIME_POOL
    MemoryPool *pool;
#endif

    (void)argv;
    if (comX >= FL_COM_COUNT) return -1;
    ctx = &s_Ctx[comX];

    /* gc reset - wipe the whole pool back to its initial state.
     *
     * This is stronger than the plain `gc`: it clears every variable and user
     * function first (so nothing holds a pointer into the pool), then
     * re-initialises the arena. It exists to recover from a fragmented pool
     * without a power cycle - after this every block is free again, exactly as
     * at boot.
     *
     * Only safe when nothing else is inside an allocation: it is refused while
     * a user function is running, since that call is holding compiler memory
     * and its own variable snapshot. */
    if (argc >= 2 && strcmp(argv[1], "reset") == 0)
    {
#ifdef FL_HAVE_RUNTIME_POOL
        void *arena;
        size_t arenaBytes;
        int fns;
        int vars;
        int k;

        if (s_CallDepth != 0)
        {
            CMD_PrintErr(comX, "gc reset refused: a function is running (s_CallDepth=%u)\r\n",
                         (unsigned)s_CallDepth);
            return -1;
        }

        /* release everything that may point into the pool */
        vars = 0;
        for (k = 0; k < (int)FL_VAR_COUNT; k++)
        {
            if (ctx->vars[k].used == 0) continue;
            FLVal_Clear(&ctx->vars[k].val);
            ctx->vars[k].used = 0;
            ctx->vars[k].hash = 0;
            vars++;
        }
        fns = (int)s_FuncCount;
        memset(s_Funcs, 0, sizeof(s_Funcs));
        s_FuncCount = 0;

        /* every channel shares the arena, so clear all of them */
        for (k = 0; k < (int)FL_COM_COUNT; k++)
        {
            int j;
            for (j = 0; j < (int)FL_VAR_COUNT; j++)
            {
                FLVal_Clear(&s_Ctx[k].vars[j].val);
                s_Ctx[k].vars[j].used = 0;
                s_Ctx[k].vars[j].hash = 0;
            }
            FLVal_Clear(&s_Ctx[k].lastError);
            s_Ctx[k].lastError = FLVal_MakeNil();
            s_Ctx[k].propagate = 0;
        }

        arena = (void *)CMD_RuntimeGetPool();
        if (arena == NULL)
        {
            CMD_PrintErr(comX, "gc reset: no runtime pool\r\n");
            return -1;
        }
        /* rawStorage/rawCapacity are the arena the caller handed us at boot */
        arenaBytes = ((MemoryPool *)arena)->rawCapacity;
        (void)memoryPoolInit((MemoryPool *)arena, ((MemoryPool *)arena)->rawStorage, arenaBytes);

        /* Every object that lived in the pool is gone now. Modules holding
         * long-lived pointers (script_bind keeps $sensor/$chassis/$status)
         * must rebuild them here, otherwise their next write goes through a
         * dangling pointer and corrupts the fresh pool. */
        if (s_ResetCb != NULL) s_ResetCb();

        CMD_Printf(comX, "gc reset: %d var(s), %d func(s) dropped, pool fully reset (%lu B)\r\n",
                   vars, fns, (unsigned long)arenaBytes);
        return 0;
#else
        CMD_PrintErr(comX, "gc reset not available on this build\r\n");
        return -1;
#endif
    }

    if (argc >= 2 && strcmp(argv[1], "stat") == 0)
    {
#ifdef FL_HAVE_RUNTIME_POOL
        pool = (MemoryPool *)CMD_RuntimeGetPool();
        if (pool != NULL)
        {
            CMD_Printf(comX, "pool live=%lu B in %lu blocks, peak=%lu B, total=%lu allocs, cap=%lu B\r\n",
                       (unsigned long)pool->stats.liveBytes, (unsigned long)pool->stats.liveBlocks,
                       (unsigned long)pool->stats.peakBytes, (unsigned long)pool->stats.totalBlocks,
                       (unsigned long)pool->capacity);
        }
#else
        CMD_Printf(comX, "pool statistics unavailable on this build\r\n");
#endif
        return 0;
    }

    for (i = 0; i < (int)FL_VAR_COUNT; i++)
    {
        char *nm;
        if (ctx->vars[i].used == 0) continue;
        nm = ctx->names[i];
        /* keep the engine built-ins; they are part of the language surface */
        if (strcmp(nm, "$?") == 0 || strcmp(nm, "$#") == 0 ||
            strcmp(nm, "$stdio") == 0 || strcmp(nm, "$stderr") == 0)
        {
            continue;
        }
        FLVal_Clear(&ctx->vars[i].val);
        ctx->vars[i].used = 0;
        ctx->vars[i].hash = 0;
        freed++;
    }
    /* user functions are data-sized state (FL_FUNC_MAX x FL_FUNC_BODY), so gc
     * releases them too; registered C functions are code and stay. */
    fns = (int)s_FuncCount;
    memset(s_Funcs, 0, sizeof(s_Funcs));
    s_FuncCount = 0;
    FLVal_Clear(&ctx->lastError);
    ctx->lastError = FLVal_MakeNil();
    ctx->propagate = 0;

#ifdef FL_HAVE_RUNTIME_POOL
    pool = (MemoryPool *)CMD_RuntimeGetPool();
    CMD_Printf(comX, "gc: %d var(s), %d func(s) released, pool live=%lu B\r\n",
               freed, fns, (pool != NULL) ? (unsigned long)pool->stats.liveBytes : 0UL);
#else
    CMD_Printf(comX, "gc: %d var(s), %d func(s) released\r\n", freed, fns);
#endif
    return 0;
}

/** Store captured text into a redirection target. */
/**
 * @brief  把命令输出存放到重定向目标（$stdio/$stderr 或用户变量）
 * @param  ctx 执行上下文
 * @param  target 目标名
 * @param  data 数据
 * @param  len 数据长度
 * @retval 无
 */
static void StoreRedirect(Context_T *ctx, const char *target,
                          const char *data, uint32_t len)
{
    if (target == NULL || target[0] == '\0') return;
    if (strcmp(target, "$stdio") == 0 || strcmp(target, "$stderr") == 0)
    {
        if (strcmp(target, "$stderr") == 0) CMD_PrintErr(ctx->comX, "%s", data);
        else CMD_Printf(ctx->comX, "%s", data);
        return;
    }
    if (target[0] == '$')
    {
        int idx = UserVarEnsure(ctx, target);
        if (idx >= 0)
        {
            char *tmp = (char *)FELIS_MALLOC(len + 1U);
            if (tmp != NULL)
            {
                if (len > 0) memcpy(tmp, data, len);
                tmp[len] = '\0';
                FLVal_Clear(&ctx->vars[idx].val);
                ctx->vars[idx].val.kind = FELISV_STR;
                ctx->vars[idx].val.str = FLStr_New(tmp, len);
                FELIS_FREE(tmp);
            }
        }
        return;
    }
    if (strcmp(target, "null") == 0) return;
    if (strcmp(target, "uart2") == 0)
    {
        /* forward to the next channel's stdout */
        uint16_t dst = (ctx->comX + 1 < FL_COM_COUNT) ? (uint16_t)(ctx->comX + 1) : 0;
        if (len > 0) CMD_Printf(dst, "%s", data);
        return;
    }
    if (strcmp(target, "param") == 0)
    {
        /* No Flash API in this engine: emit a clear notice on stderr. */
        CMD_PrintErr(ctx->comX, "param sink unavailable in this build\r\n");
        return;
    }
    CMD_PrintErr(ctx->comX, "unknown redirect target: %s\r\n", target);
}

/** Split a command line at a top-level redirection operator. Returns the
 *  index of the operator start, or -1. Sets opLen (1 for '>',2 for '2>'/'&>'). */
/**
 * @brief  查找命令行中的输出重定向操作符（> >> 2> 等）
 * @param  line 命令行
 * @param  opLen 输出操作符长度
 * @retval 操作符位置；未找到返回 -1
 */
static int FindRedirect(const char *line, int *opLen)
{
    int i = 0;
    char quote = 0;
    while (line[i] != '\0')
    {
        char c = line[i];
        if (quote)
        {
            if (c == '\\' && line[i + 1] != '\0') { i += 2; continue; }
            if (c == quote) quote = 0;
            i++;
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; i++; continue; }
        if (c == '>' )
        {
            if (i > 0 && line[i - 1] == '2') { *opLen = 2; return i - 1; }
            *opLen = 1; return i;
        }
        i++;
    }
    return -1;
}

/** Split at a top-level '|' (pipe). Returns index or -1. */
/**
 * @brief  查找命令行中位于引号外的管道符 '|' 的位置
 * @param  line 命令行
 * @retval 管道符位置；未找到返回 -1
 */
static int FindPipe(const char *line)
{
    int i = 0;
    char quote = 0;
    while (line[i] != '\0')
    {
        char c = line[i];
        if (quote)
        {
            if (c == '\\' && line[i + 1] != '\0') { i += 2; continue; }
            if (c == quote) quote = 0;
            i++;
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; i++; continue; }
        if (c == '|' && !(line[i + 1] == '|') && !(i > 0 && line[i - 1] == '|'))
            return i;
        i++;
    }
    return -1;
}

/** Execute one command segment: parse redirect, run handler. Output is
 *  captured internally and either stored to a redirect target, returned in
 *  capOut (pipe / command substitution), or replayed to stdout. */
/**
 * @brief  执行管道中的单个命令段，处理重定向与输出捕获
 * @param  ctx 执行上下文
 * @param  seg 命令段
 * @param  extraArg 追加参数
 * @param  capOut 输出捕获缓冲
 * @param  capCap 捕获容量
 * @retval 命令返回码
 */
static int ExecOneSeg(Context_T *ctx, const char *seg, const char *extraArg,
                      char *capOut, size_t capCap)
{
    int opLen = 1;
    int rp = FindRedirect(seg, &opLen);
    char cmdPart[128];
    char target[32];
    int redirectMode = 0; /* 0 none, 1 stdout, 2 stderr, 3 both */
    char words[32][128];
    char *argv[33];
    int argc, found = -1, k, rc;
    char outbuf[256];

    target[0] = '\0';
    if (rp >= 0)
    {
        if (opLen == 2 && seg[rp] == '2') redirectMode = 2;
        else if (opLen == 2 && seg[rp] == '&') redirectMode = 3;
        else redirectMode = 1;
        TrimCopy(seg + rp + opLen, (int)strlen(seg) - rp - opLen, target, sizeof(target));
        TrimCopy(seg, rp, cmdPart, sizeof(cmdPart));
    }
    else snprintf(cmdPart, sizeof(cmdPart), "%s", seg);

    if (capOut != NULL) capOut[0] = '\0';
    CMD_IO_CaptureBegin(ctx->comX);
    argc = ParseWords(ctx, cmdPart, words, 32);
    if (extraArg != NULL && extraArg[0] != '\0' && argc == 1)
    {
        snprintf(words[argc], sizeof(words[argc]), "%s", extraArg);
        argc++;
    }
    for (k = 0; k < argc; k++) argv[k] = words[k];
    argv[argc] = NULL;
    for (k = 0; k < s_CmdCount; k++)
    {
        if (strcasecmp(s_Cmds[k].name, argv[0]) == 0) { found = k; break; }
    }
    if (found < 0)
    {
        CMD_PrintErr(ctx->comX, "unknown command: %s\r\n", argv[0]);
        rc = -1;
    }
    else rc = s_Cmds[found].func(ctx->comX, argc, argv);

    /* Copy captured stdout out before ending capture (CaptureEnd clears it). */
    snprintf(outbuf, sizeof(outbuf), "%s", CMD_IO_CaptureData(ctx->comX));
    CMD_IO_CaptureEnd(ctx->comX);

    if (redirectMode == 2)
    {
        /* stdout flows normally; stderr goes to target */
        if (outbuf[0] != '\0') CMD_Printf(ctx->comX, "%s", outbuf);
        StoreRedirect(ctx, target, CMD_IO_StderrData(ctx->comX),
                      CMD_IO_StderrLength(ctx->comX));
    }
    else if (redirectMode == 1)
    {
        StoreRedirect(ctx, target, outbuf, (uint32_t)strlen(outbuf));
    }
    else if (redirectMode == 3)
    {
        char merged[256];
        snprintf(merged, sizeof(merged), "%s%s", outbuf, CMD_IO_StderrData(ctx->comX));
        StoreRedirect(ctx, target, merged, (uint32_t)strlen(merged));
    }
    else
    {
        if (capOut != NULL) snprintf(capOut, capCap, "%s", outbuf);
        else if (outbuf[0] != '\0') CMD_Printf(ctx->comX, "%s", outbuf);
    }
    return rc;
}

/** Execute a full command line: pipeline then single segment. */
/**
 * @brief  执行整条命令行，支持管道分段与顺序执行
 * @param  ctx 执行上下文
 * @param  line 命令行
 * @param  capOut 输出捕获缓冲
 * @param  capCap 捕获容量
 * @retval 命令返回码
 */
static int ExecCommandLine(Context_T *ctx, const char *line,
                           char *capOut, size_t capCap)
{
    const char *p = line;
    SkipSpaces(&p);
    if (*p == '\0') { if (capOut != NULL) capOut[0] = '\0'; return 0; }
    if (FindPipe(line) >= 0)
    {
        static char pipeIn[FL_COM_COUNT][256];
        char segs[8][128];
        int nSeg = 0;
        const char *s = line;
        int i, rc = 0;
        while (nSeg < 7)
        {
            int pp = FindPipe(s);
            if (pp < 0)
            {
                snprintf(segs[nSeg], sizeof(segs[nSeg]), "%s", s);
                nSeg++;
                break;
            }
            TrimCopy(s, pp, segs[nSeg], sizeof(segs[nSeg]));
            nSeg++;
            s += pp + 1;
        }
        pipeIn[ctx->comX][0] = '\0';
        for (i = 0; i < nSeg; i++)
        {
            char feed[256];
            char *out;
            int isLast = (i == nSeg - 1);
            size_t fl;
            snprintf(feed, sizeof(feed), "%s", pipeIn[ctx->comX]);
            fl = strlen(feed);
            while (fl > 0 && (feed[fl - 1] == '\n' || feed[fl - 1] == '\r'))
                feed[--fl] = '\0';
            out = isLast ? capOut : pipeIn[ctx->comX];
            rc = ExecOneSeg(ctx, segs[i],
                            (i > 0 && feed[0] != '\0') ? feed : NULL,
                            out, (out != NULL) ? 256U : 0U);
        }
        return rc;
    }
    return ExecOneSeg(ctx, line, NULL, capOut, capCap);
}

/* ------------------------------------------------------------------ */
/* assignment                                                          */
/* ------------------------------------------------------------------ */

/* Store one evaluated value into a simple $name variable; used by
 * multi-value return unpacking. */
/**
 * @brief  把单个值赋给指定变量（用于多值解包），拒绝系统只读变量
 * @param  ctx: 执行上下文
 * @param  name: 目标变量名
 * @param  val: 源值
 * @retval 0 成功；-1 目标非法
 */
static int AssignSingleFromVal(Context_T *ctx, const char *name, const FLVal_T *val)
{
    int idx;
    if (name[0] != '$' || strcmp(name, "$?") == 0 || strcmp(name, "$#") == 0 ||
        strcmp(name, "$stdio") == 0 || strcmp(name, "$stderr") == 0)
    {
        CMD_PrintErr(ctx->comX, "bad unpack target: %s\r\n", name);
        return -1;
    }
    idx = UserVarEnsure(ctx, name);
    if (idx < 0)
    {
        CMD_PrintErr(ctx->comX, "variable table full\r\n");
        return -1;
    }
    FLVal_Copy(&ctx->vars[idx].val, val);
    return 0;
}

/* True when lhs is a comma list of plain $names at top level. */
/**
 * @brief  判断赋值左值是否为多值解包形式（逗号分隔的括号列表）
 * @param  lhs: 左值文本
 * @retval 1 是多值；0 单值
 */
static int IsMultiLhs(const char *lhs)
{
    int i, depth = 0, quote = 0;
    for (i = 0; lhs[i] != '\0'; i++)
    {
        char c = lhs[i];
        int j;
        if (quote) { if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == '[' || c == '(' || c == '{') { depth++; continue; }
        if (c == ']' || c == ')' || c == '}') { depth--; continue; }
        if (c == ',' && depth == 0)
        {
            j = i + 1;
            while (lhs[j] == ' ' || lhs[j] == '\t') j++;
            if (lhs[j] == '$') return 1;
        }
    }
    return 0;
}

/**
 * @brief  执行赋值语句（内部函数�?
 * @param  ctx: 通道上下�?
 * @param  lhs: 赋值左值文本（可含逗号分隔的多重赋值）
 * @param  op: 赋值运算符
 * @param  exprText: 右值表达式文本
 * @param  bc: 右值预编译字节码（无则�?NULL�?
 * @retval 0 成功；负数表示错�?
 * @note   bc 有效时跳过文本展开直接执行字节码；多重左�?
 *         按函数多返回值的元组顺序拆分�?
 */
static int DoAssign(Context_T *ctx, const char *lhs, int op, const char *exprText,
                    const ExprCode_T *bc)
{
    char expanded[256];
    FLVal_T val;
    int idx;

    if (bc == NULL || bc->count < 0)
        ExpandExpression(ctx, exprText, expanded, sizeof(expanded));
    if (EvalExprBc(bc, expanded, &val) != 0)
    {
        CMD_PrintErr(ctx->comX, "expression error: %s\r\n", exprText);
        return -1;
    }

    /* unpack a tuple return into several variables: $v, $err := ff() */
    if (op == 0 && IsMultiLhs(lhs))
    {
        char names[8][32];
        int n = 0, k;
        const char *q = lhs;
        while (*q != '\0' && n < 8)
        {
            const char *e = q;
            while (*e != '\0' && *e != ',') e++;
            TrimCopy(q, (int)(e - q), names[n], sizeof(names[n]));
            n++;
            if (*e == ',') q = e + 1; else break;
        }
        if (val.kind == FELISV_TUPLE)
        {
            for (k = 0; k < n; k++)
            {
                FLVal_T item;
                FLVal_Reset(&item);
                if ((uint32_t)k < val.tuple->count)
                    FLVal_Copy(&item, &val.tuple->items[k]);
                else
                    item = FLVal_MakeNil();
                if (AssignSingleFromVal(ctx, names[k], &item) != 0)
                {
                    FLVal_Clear(&item); FLVal_Clear(&val); return -1;
                }
                FLVal_Clear(&item);
            }
        }
        else
        {
            FLVal_T nilVal = FLVal_MakeNil();
            for (k = 0; k < n; k++)
            {
                const FLVal_T *src = (k == 0) ? &val : &nilVal;
                if (AssignSingleFromVal(ctx, names[k], src) != 0)
                {
                    FLVal_Clear(&nilVal); FLVal_Clear(&val); return -1;
                }
            }
            FLVal_Clear(&nilVal);
        }
        FLVal_Clear(&val);
        return 0;
    }

    /* write-only stream variables */
    if (strcmp(lhs, "$stdio") == 0 || strcmp(lhs, "$stderr") == 0)
    {
        FLStr_T *text = FLVal_ToStr(&val);
        if (text != NULL)
        {
            if (strcmp(lhs, "$stderr") == 0) CMD_PrintErr(ctx->comX, "%s", text->data);
            else CMD_Printf(ctx->comX, "%s", text->data);
            FLStr_Release(text);
        }
        FLVal_Clear(&val);
        return 0;
    }

    /* indexed lvalue: $arr[idx] := v or $mapp["k"] := v */
    {
        int lb = (int)strcspn(lhs, "[");
        if (lhs[lb] == '[')
        {
            int rb = FindMatching(lhs, lb, '[', ']');
            char base[64], idxText[128], expandedIdx[256];
            FLVal_T keyVal, cur, result;
            int baseIdx;
            if (rb < 0) { CMD_PrintErr(ctx->comX, "bad index: %s\r\n", lhs); FLVal_Clear(&val); return -1; }
            TrimCopy(lhs, lb, base, sizeof(base));
            TrimCopy(lhs + lb + 1, rb - lb - 1, idxText, sizeof(idxText));
            if (base[0] != '$') { CMD_PrintErr(ctx->comX, "bad index target: %s\r\n", lhs); FLVal_Clear(&val); return -1; }
            baseIdx = UserVarEnsure(ctx, base);
            if (baseIdx < 0) { CMD_PrintErr(ctx->comX, "variable table full\r\n"); FLVal_Clear(&val); return -1; }
            ExpandExpression(ctx, idxText, expandedIdx, sizeof(expandedIdx));
            FLVal_Reset(&keyVal);
            if (EvalExpr(expandedIdx, &keyVal) != 0)
            {
                CMD_PrintErr(ctx->comX, "index expression error: %s\r\n", idxText);
                FLVal_Clear(&val); return -1;
            }
            FLVal_Reset(&cur);
            FLVal_Reset(&result);
            if (op != 0)
            {
                static const int bops[7] = {
                    FELISOP_ADD, FELISOP_SUB, FELISOP_MUL, FELISOP_DIV,
                    FELISOP_MOD, FELISOP_BAND, FELISOP_BOR
                };
                int oi = op - 1;
                if (oi < 0 || oi >= 7 ||
                    FLVal_Index(&ctx->vars[baseIdx].val, &keyVal, &cur) != 0 ||
                    Felis_ApplyBinary(bops[oi], &cur, &val, &result) != 0)
                {
                    CMD_PrintErr(ctx->comX, "compound index assignment error\r\n");
                    FLVal_Clear(&keyVal); FLVal_Clear(&cur); FLVal_Clear(&val);
                    return -1;
                }
                if (FLVal_IndexSet(&ctx->vars[baseIdx].val, &keyVal, &result) != 0)
                {
                    CMD_PrintErr(ctx->comX, "index write error: %s\r\n", lhs);
                    FLVal_Clear(&keyVal); FLVal_Clear(&cur); FLVal_Clear(&val); FLVal_Clear(&result);
                    return -1;
                }
                FLVal_Clear(&cur); FLVal_Clear(&result);
            }
            else
            {
                if (FLVal_IndexSet(&ctx->vars[baseIdx].val, &keyVal, &val) != 0)
                {
                    CMD_PrintErr(ctx->comX, "index write error: %s\r\n", lhs);
                    FLVal_Clear(&keyVal); FLVal_Clear(&val);
                    return -1;
                }
            }
            FLVal_Clear(&keyVal);
            FLVal_Clear(&val);
            return 0;
        }
    }

    if (lhs[0] != '$' || strcmp(lhs, "$?") == 0 || strcmp(lhs, "$#") == 0)
    {
        CMD_PrintErr(ctx->comX, "read-only or unknown variable: %s\r\n", lhs);
        FLVal_Clear(&val);
        return -1;
    }

    idx = UserVarEnsure(ctx, lhs);
    if (idx < 0)
    {
        CMD_PrintErr(ctx->comX, "variable table full\r\n");
        FLVal_Clear(&val);
        return -1;
    }

    if (op != 0)
    {
        /* compound assignment: 1 += .. 7 |= mapped to ShOpCode_T */
        static const int bops[7] = {
            FELISOP_ADD, FELISOP_SUB, FELISOP_MUL, FELISOP_DIV,
            FELISOP_MOD, FELISOP_BAND, FELISOP_BOR
        };
        int oi = op - 1;
        FLVal_T cur, result;
        FLVal_Reset(&cur);
        FLVal_Reset(&result);
        if (oi < 0 || oi >= 7)
        {
            FLVal_Clear(&val);
            return -1;
        }
        FLVal_Copy(&cur, &ctx->vars[idx].val);
        if (Felis_ApplyBinary(bops[oi], &cur, &val, &result) != 0)
        {
            CMD_PrintErr(ctx->comX, "compound assignment error\r\n");
            FLVal_Clear(&cur);
            FLVal_Clear(&val);
            return -1;
        }
        FLVal_Clear(&cur);
        FLVal_Clear(&val);
        FLVal_Copy(&ctx->vars[idx].val, &result);
        FLVal_Clear(&result);
        return 0;
    }

    FLVal_Copy(&ctx->vars[idx].val, &val);
    FLVal_Clear(&val);
    return 0;
}

/* ------------------------------------------------------------------ */
/* bytecode compiler (explicit stack, no recursion)                    */
/* ------------------------------------------------------------------ */

/* Compiled bytecode (statement) cache capacity. This bounds the SIZE of a
 * compiled program, not how long it may run. Runtime runaway protection is
 * provided solely by FL_LOOP_ITER_MAX, which counts backward jumps: a
 * straight-line program is naturally bounded by FL_PROG_MAX instructions,
 * and every loop iteration requires one backward jump. */
#define FL_PROG_MAX   96
#define FL_I_TEXT     112
/* Text pool per Compiler_T: worst case every instruction holds a full statement. */
#define FL_POOL_SIZE  4096U
/* Expression bytecode slots kept static per compiler slot. Only programs with
 * a backward jump allocate them, and those are typically far shorter than
 * FL_PROG_MAX; FL_BC_MAX covers that case and longer programs fall back to the
 * pool. Keeping this small is what lets CompilerStore_T hold two slots. */
#define FL_BC_MAX     32
#define FL_I_LHS      28
#define FL_CFRAME_MAX 6
/* Frame source/else buffers. A nested block only ever holds the text of that
 * one block, so 256 bytes is generous; the full program uses FL_BLOCK_BUF_SIZE.
 * This keeps CFrame_T small: it is allocated FL_CFRAME_MAX times per Compile(),
 * and a user function call compiles a second Compiler_T on top of the caller. */
#define FL_FRAME_SRC  512U
/* else-block text; shorter than a full block in practice, and FinalizeFrame
 * copies it out before the else frame runs. */
#define FL_ELSE_SRC   256U

typedef enum
{
    I_NOP = 0, I_ASSIGN, I_EVAL, I_CMD, I_JZ, I_JMP, I_TIMER, I_RET, I_GUARD,
    I_GLOBAL   /* global decl: exempt named vars from call-exit rollback */
} OpCode_T;

/* Compiled instruction. `text` is an OFFSET into the per-compiler text pool
 * (Compiler_T.pool) rather than an inline array: inlining 112 bytes made
 * Inst_T 144 bytes, and FL_PROG_MAX of those per Compile() is the single
 * largest allocation in the engine. Indices keep Inst_T small enough that the
 * backing store can be static (see CompilerStore_T). */
/* Compiled instruction.
 *
 * `text` is an OFFSET into Compiler_T.pool, not an inline array. Inlining a
 * 112-byte string made Inst_T 144 bytes; FL_PROG_MAX of those per Compile() was
 * the engine's largest allocation, and because a user function call compiles a
 * second program while the caller's is still live, repeated calls fragmented
 * the shared TLSF arena until CompilerInit() returned NULL - which surfaced as
 * "expression error" for `$r := f(5)` on the target only.
 *
 * With the offset, Inst_T is 34 bytes and the whole code array is 3.3 KB, so
 * the backing store fits in static storage (CompilerStore_T) and never touches
 * the pool. Access the string through CInsText() / CSetText(). */
typedef struct
{
    uint8_t  op;
    uint8_t  sub;      /* assignment op code, or timer mode (0 after,1 every) */
    int16_t  a;        /* jump target / general */
#if FL_USE_EXPR_BC
    int16_t  bc;       /* index into compiler bytecode pool, -1 = none */
#endif
    uint16_t text;     /* offset into Compiler_T.pool; 0 = empty string */
    char     lhs[FL_I_LHS];
} Inst_T;

#define CF_ROOT  0
#define CF_IF    1
#define CF_ELSE  2
#define CF_WHILE 3
#define CF_FOR   4
#define CF_LOOP  5

typedef struct
{
    char   src[FL_FRAME_SRC];
    int    pos;
    int    type;
    int    jz;          /* JZ instruction to patch with block-end target */
    int    jmpEnd;      /* JMP at end of then-block to patch */
    int    loopTop;     /* loop top pc */
    int    stepPc;      /* for-loop step pc (continue target) */
    int    breakHead;   /* linked list of break JMP instructions */
    int    contHead;    /* linked list of continue JMP instructions */
    char   elseSrc[FL_ELSE_SRC];
    int    hasElse;
    char   stepText[64];
    int    stepOp;
    char   stepLhs[FL_I_LHS];
} CFrame_T;

typedef struct
{
    Inst_T   *code;
    int      count;
    int      codeCap;
    CFrame_T *frames;
    int      sp;
    int      frameCap;
    /* Text pool addressed by Inst_T.text. Reset at the start of each Compile()
     * and sized so every instruction could hold a full-length statement. */
    char    *pool;
    uint16_t poolUsed;
    uint16_t poolCap;
    uint8_t  fromPool;   /* 1 = allocated from the shared pool, free on release */
#if FL_USE_EXPR_BC
    ExprCode_T *bc;    /* precompiled expressions; capacity is bcCap, NOT codeCap */
    int      bcCap;    /* statically FL_BC_MAX; from the pool when it falls back */
#endif
} Compiler_T;

#if FL_USE_EXPR_BC
/* Resolved bytecode for an instruction, or NULL when not precompiled. */
#define FL_BC_OF(c, ins)  (((ins)->bc >= 0) ? &((c)->bc[(ins)->bc]) : NULL)
#else
#define FL_BC_OF(c, ins)  ((const ExprCode_T *)NULL)
#endif

/**
 * @brief  初始化语句编译器（内部函数）
 * @param  c: 编译器上下文
 * @retval 0 成功；内存不足返�?-1
 * @note   �?FELIS_MALLOC 动态分配指令池与帧栈，容量�?
 *         FL_PROG_MAX �?FL_NEST_MAX�?
 */
/* Compiler backing store, statically allocated instead of malloc'd.
 *
 * The code/frames arrays are large (Inst_T[FL_PROG_MAX] is ~14 KB) and used by
 * every Compile(), which also nests: RunCode -> CallHandler -> Compile while
 * the caller's arrays are still live. Allocating those from the shared TLSF
 * arena fragmented it until CompilerInit started returning NULL, and the
 * symptom was "expression error" for user function calls on the target only.
 *
 * There is one slot per nesting level. FL_CALL_MAX bounds that nesting, so the
 * slot count is exact; running out means the call-depth guard should have fired
 * first. */
#define FL_COMPILER_SLOTS  2U

typedef struct
{
    Inst_T   code[FL_PROG_MAX];
    CFrame_T frames[FL_CFRAME_MAX];
    char     pool[FL_POOL_SIZE];
#if FL_USE_EXPR_BC
    ExprCode_T bc[FL_BC_MAX];     /* expression bytecode, was malloc per Compile */
#endif
    Compiler_T self;              /* the handle itself, so FL_Execute never mallocs */
    uint8_t  inUse;
} CompilerStore_T;

static CompilerStore_T s_CompilerStore[FL_COMPILER_SLOTS];

/* ---- text-pool accessors for Inst_T.text offsets ---- */

/** Read an instruction text. Never NULL; offset 0 is the empty string. */
/**
 * @brief  取得指令所引用文本在编译器文本池中的指针
 * @param  c 编译器
 * @param  ins 指令
 * @retval 文本指针；无效返回空串
 */
static const char *CInsText(const Compiler_T *c, const Inst_T *ins)
{
    if (c == NULL || c->pool == NULL || ins == NULL || ins->text >= c->poolUsed)
    {
        return "";
    }
    return c->pool + ins->text;
}

/** Copy text into the pool and point the instruction at it.
 *  Returns 0 on success, -1 when the pool is exhausted (the statement did not
 *  fit), which CEmit turns into a compile error instead of truncating it. */
/**
 * @brief  把文本拷贝进编译器文本池并让指令指向它
 * @note   池空间不足时返回 -1（由 CEmit 转为编译错误，绝不截断）。
 * @param  c 编译器
 * @param  ins 指令
 * @param  text 文本
 * @retval 0 成功；-1 池已满
 */
static int CSetText(Compiler_T *c, Inst_T *ins, const char *text)
{
    size_t len;

    if (c == NULL || ins == NULL || c->pool == NULL) return -1;
    if (text == NULL || text[0] == 0) { ins->text = 0U; return 0; }
    len = strlen(text);
    if ((size_t)c->poolUsed + len + 1U > (size_t)c->poolCap)
    {
        ins->text = 0U;
        return -1;
    }
    ins->text = c->poolUsed;
    memcpy(c->pool + c->poolUsed, text, len + 1U);
    c->poolUsed = (uint16_t)(c->poolUsed + len + 1U);
    return 0;
}

/* Borrow a compiler slot for a top-level command.
 *
 * The handle itself lives in the slot (CompilerStore_T.self), so FL_Execute
 * does not allocate anything: it used to FELIS_MALLOC(sizeof(Compiler_T)) per
 * command, which is only ~40 bytes but marks the pool busy, and the pool was
 * already near full from the dictionary/string traffic ScriptBind keeps alive.
 * Returns NULL when every slot is taken (a command inside a running function
 * chain); the caller then reports an error instead of silently misbehaving. */
static void CompilerFree(Compiler_T *c);

/**
 * @brief  从编译器槽位数组中申请一个空闲槽
 * @retval 编译器指针；全部占用返回 NULL
 */
static Compiler_T *CompilerAcquire(void)

{
    int i;

    for (i = 0; i < (int)FL_COMPILER_SLOTS; i++)
    {
        if (s_CompilerStore[i].inUse == 0U)
        {
            memset(&s_CompilerStore[i].self, 0, sizeof(Compiler_T));
            return &s_CompilerStore[i].self;
        }
    }
    return NULL;
}

/** Release a slot taken by CompilerAcquire (frees its resources first). */
/**
 * @brief  释放编译器槽位及其存储
 * @param  c 编译器指针
 * @retval 无
 */
static void CompilerRelease(Compiler_T *c)
{
    if (c == NULL) return;
    CompilerFree(c);
}

/**
 * @brief  初始化编译器槽：清零状态、绑定代码/帧/文本池并标记占用
 * @param  c 编译器指针
 * @retval 0 成功；-1 无空闲槽
 */
static int CompilerInit(Compiler_T *c)
{
    int i;

    memset(c, 0, sizeof(*c));
    c->codeCap = FL_PROG_MAX;
    c->frameCap = FL_CFRAME_MAX;
    for (i = 0; i < (int)FL_COMPILER_SLOTS; i++)
    {
        if (s_CompilerStore[i].inUse == 0U)
        {
            s_CompilerStore[i].inUse = 1U;
            c->code = s_CompilerStore[i].code;
            c->frames = s_CompilerStore[i].frames;
            c->pool = s_CompilerStore[i].pool;
            c->poolCap = (uint16_t)sizeof(s_CompilerStore[i].pool);
            c->poolUsed = 1U;   /* offset 0 is reserved for "" */
#if FL_USE_EXPR_BC
            c->bc = s_CompilerStore[i].bc;
            c->bcCap = FL_BC_MAX;
#endif
            break;
        }
    }
    /* No static slot free: deeper nesting than the static slots cover. Fall
     * back to the shared pool for this level. Two static slots handle the
     * common case (top level plus one function call), which is what removes the
     * fragmentation that used to break even the first call; deeper nesting is
     * rare and the pool can usually serve it once the frequent path is static. */
    if (c->code == NULL)
    {
        c->code = (Inst_T *)FELIS_MALLOC(sizeof(Inst_T) * (size_t)c->codeCap);
        c->frames = (CFrame_T *)FELIS_MALLOC(sizeof(CFrame_T) * (size_t)c->frameCap);
        c->pool = (char *)FELIS_MALLOC(FL_POOL_SIZE);
        c->poolCap = (uint16_t)FL_POOL_SIZE;
        c->bcCap = FL_BC_MAX;
        c->poolUsed = 1U;
        c->fromPool = 1;
        if (c->code == NULL || c->frames == NULL || c->pool == NULL)
        {
            FELIS_FREE(c->code);
            FELIS_FREE(c->frames);
            FELIS_FREE(c->pool);
            c->code = NULL;
            c->frames = NULL;
            c->pool = NULL;
            return -1;
        }
    }
    /* bc pool is allocated lazily, only for programs that loop. */
    if (c->code == NULL || c->frames == NULL || c->pool == NULL)
    {
        return -1;
    }
    return 0;
}

/* Release the backing slot found by CompilerInit. */
/**
 * @brief  释放编译器槽位持有的存储（区分池分配与静态分配两条路径）
 * @param  c: 编译器槽指针
 * @retval 无
 */
static void CompilerReleaseStore(Compiler_T *c)
{
    int i;

    if (c->fromPool != 0U)
    {
        FELIS_FREE(c->code);
        FELIS_FREE(c->frames);
        FELIS_FREE(c->pool);
    }
    else
    {
        for (i = 0; i < (int)FL_COMPILER_SLOTS; i++)
        {
            if (c->code == s_CompilerStore[i].code)
            {
                s_CompilerStore[i].inUse = 0U;
                break;
            }
        }
    }
    c->code = NULL;
    c->frames = NULL;
    c->pool = NULL;
    c->poolUsed = 0U;
    c->fromPool = 0U;
}

/**
 * @brief  释放语句编译器资源（内部函数�?
 * @param  c: 编译器上下文
 * @retval �?
 * @note   同时释放惰性分配的字节码池及其持有引用�?
 */
static void CompilerFree(Compiler_T *c)
{
#if FL_USE_EXPR_BC
    int i;
    if (c->bc != NULL)
    {
        for (i = 0; i < c->bcCap; i++) Felis_FreeExprCode(&c->bc[i]);
    }
    /* bc is static storage inside the slot; do not FELIS_FREE it. */
    c->bc = NULL;
#endif
    /* code/frames live in s_CompilerStore now: mark the slot free, do not free
     * the memory itself (it is static storage, not pool memory). */
    CompilerReleaseStore(c);
}

/**
 * @brief  追加一条语句指令（内部函数�?
 * @param  c: 编译器上下文
 * @param  op: 指令类别
 * @param  sub: 子类�?
 * @param  a: 附加参数
 * @param  lhs: 赋值左值文�?
 * @param  text: 语句原文
 * @retval 0 成功；容量超限返�?-1
 */
static int CEmit(Compiler_T *c, uint8_t op, uint8_t sub, int a,
                 const char *lhs, const char *text)
{
    Inst_T *ins;
    if (c->count >= c->codeCap) return -1;
    ins = &c->code[c->count];
    ins->op = op;
    ins->sub = sub;
    ins->a = (int16_t)a;
#if FL_USE_EXPR_BC
    ins->bc = -1;
#endif
    snprintf(ins->lhs, sizeof(ins->lhs), "%s", (lhs != NULL) ? lhs : "");
    /* pool exhausted means the program is too big; treat it as a compile error
     * rather than silently truncating the statement */
    if (CSetText(c, ins, text) != 0) return -1;
    return c->count++;
}

/** Read one statement from the top frame into stmt (skipping separators). */
/**
 * @brief  从帧源码当前位置提取下一条完整语句（跳过空白与分号，处理嵌套）
 * @param  fr 帧
 * @param  stmt 输出语句缓冲
 * @param  cap 缓冲容量
 * @retval 1 取到语句；0 源码结束
 */
static int NextStatement(CFrame_T *fr, char *stmt, int cap)
{
    const char *p = fr->src + fr->pos;
    const char *start;
    int depth = 0, paren = 0;
    char quote = 0;
    int n;
    while (*p == ' ' || *p == '\t' || *p == ';' || *p == '\n' || *p == '\r') p++;
    if (*p == '\0') { fr->pos = (int)(p - fr->src); return 0; }
    start = p;
    while (*p != '\0')
    {
        char ch = *p;
        if (quote)
        {
            if (ch == '\\' && p[1] != '\0') { p += 2; continue; }
            if (ch == quote) quote = 0;
            p++;
            continue;
        }
        if (ch == '"' || ch == '\'') { quote = ch; p++; continue; }
        if (ch == '(') paren++;
        else if (ch == ')') { if (paren > 0) paren--; }
        else if (ch == '{') depth++;
        else if (ch == '}') { if (depth > 0) depth--; }
        else if ((ch == ';' || ch == '\n') && depth <= 0 && paren <= 0) break;
        p++;
    }
    n = (int)(p - start);
    if (n > cap - 1) n = cap - 1;
    memcpy(stmt, start, (size_t)n);
    stmt[n] = '\0';
    fr->pos = (int)(p - fr->src);
    if (*p != '\0') fr->pos++;
    return 1;
}

/** Identify assignment operator in a statement. Returns 0 none, 1 :=,
 *  2 += ... 7 |= . Sets pLhsEnd to index after lvalue and pExpr to expr start. */
/**
 * @brief  解析赋值语句，定位左值结束与表达式起点
 * @note   支持 $name 与 $name[expr] 形式。
 * @param  stmt 语句
 * @param  pLhsEnd 输出左值结束位置
 * @param  pExpr 输出表达式起点
 * @retval 赋值操作编码（非 0）；非赋值返回 0
 */
static int ParseAssign(const char *stmt, int *pLhsEnd, int *pExpr)
{
    int i = 0;
    if (stmt[0] != '$') return 0;
    i = 1;
    while (IsIdentChar(stmt[i])) i++;
    /* optional index lvalue: $name[expr] */
    if (stmt[i] == '[')
    {
        int rb = FindMatching(stmt, i, '[', ']');
        if (rb < 0) return 0;
        i = rb + 1;
    }
    /* comma-separated plain $names: $a, $b := expr */
    {
        int j = i, multi = 0;
        while (stmt[j] == ' ' || stmt[j] == '\t') j++;
        while (stmt[j] == ',')
        {
            j++;
            while (stmt[j] == ' ' || stmt[j] == '\t') j++;
            if (stmt[j] != '$') break;
            j++;
            while (IsIdentChar(stmt[j])) j++;
            if (stmt[j] == '[')
            {
                int rb = FindMatching(stmt, j, '[', ']');
                if (rb < 0) return 0;
                j = rb + 1;
            }
            multi = 1;
            while (stmt[j] == ' ' || stmt[j] == '\t') j++;
        }
        if (multi) i = j;
    }
    while (stmt[i] == ' ' || stmt[i] == '	') i++;
    if (stmt[i] == ':' && stmt[i + 1] == '=')
    {
        *pLhsEnd = i; *pExpr = i + 2; return 1;
    }
    if ((stmt[i] == '+' || stmt[i] == '-' || stmt[i] == '*' || stmt[i] == '/' ||
         stmt[i] == '%' || stmt[i] == '&' || stmt[i] == '|') && stmt[i + 1] == '=')
    {
        int op = 0;
        switch (stmt[i])
        {
        case '+': op = 2; break; case '-': op = 3; break;
        case '*': op = 4; break; case '/': op = 5; break;
        case '%': op = 6; break; case '&': op = 7; break;
        case '|': op = 8; break;
        }
        *pLhsEnd = i; *pExpr = i + 2; return op;
    }
    return 0;
}

/** Detect an expression statement (method call or function call) that should
 *  be evaluated for side effects instead of run as a command. A method call
 *  looks like $x.name(...); a function call is ident(...). */
/**
 * @brief  判断语句是否为表达式语句（如 $v.f(...) 或函数调用）
 * @param  stmt 语句
 * @retval 1 是表达式语句；0 否
 */
static int IsExprStatement(const char *stmt)
{
    const char *p = stmt;
    int identEnd;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '$')
    {
        /* variable followed by .name( */
        p++;
        while (*p != '\0' && IsIdentChar(*p)) p++;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '.') return 1;
        return 0;
    }
    identEnd = 0;
    while (IsIdentChar(p[identEnd])) identEnd++;
    if (identEnd > 0)
    {
        const char *q = p + identEnd;
        while (*q == ' ' || *q == '\t') q++;
        if (*q == '(') return 1;
    }
    return 0;
}

/** Initialize a compiler frame: -1 is the "empty" sentinel for patch heads. */
/**
 * @brief  初始化控制流帧：清零并把所有跳转链头置为 -1
 * @param  fr 帧指针
 * @retval 无
 */
static void InitFrame(CFrame_T *fr)
{
    memset(fr, 0, sizeof(*fr));
    fr->jz = -1;
    fr->jmpEnd = -1;
    fr->loopTop = -1;
    fr->stepPc = -1;
    fr->breakHead = -1;
    fr->contHead = -1;
}

/** Patch all pending break/continue jumps in a frame. */
/**
 * @brief  回填帧中所有待定的 break/continue 跳转目标
 * @param  c 编译器
 * @param  fr 帧
 * @param  endPc 循环结束 PC
 * @retval 无
 */
static void PatchLoops(Compiler_T *c, CFrame_T *fr, int endPc)
{
    int i = fr->breakHead;
    while (i >= 0)
    {
        int next = c->code[i].a;
        c->code[i].a = (int16_t)endPc;
        i = next;
    }
    i = fr->contHead;
    while (i >= 0)
    {
        int next = c->code[i].a;
        c->code[i].a = (int16_t)((fr->stepPc >= 0) ? fr->stepPc : fr->loopTop);
        i = next;
    }
}

/** Finalize a frame as it is popped. May push a new frame (else block). */
/**
 * @brief  收尾当前控制流帧：按类型回填跳转、编译 else 分支等
 * @param  c 编译器
 * @retval 无
 */
static void FinalizeFrame(Compiler_T *c)
{
    CFrame_T *fr = &c->frames[c->sp];
    int endPc = c->count;
    switch (fr->type)
    {
    case CF_IF:
        if (fr->hasElse)
        {
            int jmpPos;
            char buf[FL_BLOCK_BUF_SIZE];
            snprintf(buf, sizeof(buf), "%s", fr->elseSrc);
            c->code[fr->jz].a = (int16_t)(c->count + 1); /* after the JMP */
            jmpPos = CEmit(c, I_JMP, 0, -1, NULL, NULL);
            /* Reuse this frame for the else block; do not push. */
            memset(fr, 0, sizeof(*fr));
            snprintf(fr->src, sizeof(fr->src), "%s", buf);
            fr->pos = 0;
            fr->type = CF_ELSE;
            fr->jmpEnd = jmpPos;
            return; /* sp unchanged, current frame is now CF_ELSE */
        }
        else if (fr->jz >= 0) c->code[fr->jz].a = (int16_t)endPc;
        break;
    case CF_ELSE:
        if (fr->jmpEnd >= 0) c->code[fr->jmpEnd].a = (int16_t)endPc;
        break;
    case CF_WHILE:
        CEmit(c, I_JMP, 0, fr->loopTop, NULL, NULL);
        endPc = c->count; /* after the back-JMP */
        if (fr->jz >= 0) c->code[fr->jz].a = (int16_t)endPc;
        PatchLoops(c, fr, endPc);
        break;
    case CF_LOOP:
        CEmit(c, I_JMP, 0, fr->loopTop, NULL, NULL);
        endPc = c->count;
        PatchLoops(c, fr, endPc);
        break;
    case CF_FOR:
        if (fr->stepText[0] != '\0')
        {
            fr->stepPc = CEmit(c, (fr->stepOp != 0) ? I_ASSIGN : I_EVAL,
                               (uint8_t)fr->stepOp, -1, fr->stepLhs, fr->stepText);
        }
        CEmit(c, I_JMP, 0, fr->loopTop, NULL, NULL);
        endPc = c->count; /* after the back-JMP */
        if (fr->jz >= 0) c->code[fr->jz].a = (int16_t)endPc;
        PatchLoops(c, fr, endPc);
        break;
    default:
        break;
    }
    c->sp--;
}

/** Split for(...) header into init/cond/step. */
/**
 * @brief  按引号外的分号把 for 头部拆分为 init/cond/step 三段
 * @param  hdr for 头部文本
 * @param  initOut 输出 init
 * @param  condOut 输出 cond
 * @param  stepOut 输出 step
 * @retval 无
 */
static void SplitForHeader(const char *hdr, char initOut[128],
                           char condOut[128], char stepOut[128])
{
    int p1 = -1, p2 = -1;
    int i;
    char quote = 0;
    for (i = 0; hdr[i] != '\0'; i++)
    {
        char c = hdr[i];
        if (quote) { if (c == quote && hdr[i - 1] != '\\') quote = 0; continue; }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == ';') { if (p1 < 0) p1 = i; else { p2 = i; break; } }
    }
    if (p1 < 0) { TrimCopy(hdr, (int)strlen(hdr), initOut, 128); condOut[0] = 0; stepOut[0] = 0; return; }
    TrimCopy(hdr, p1, initOut, 128);
    if (p2 < 0)
    {
        TrimCopy(hdr + p1 + 1, (int)strlen(hdr) - p1 - 1, condOut, 128);
        stepOut[0] = 0;
    }
    else
    {
        TrimCopy(hdr + p1 + 1, p2 - p1 - 1, condOut, 128);
        TrimCopy(hdr + p2 + 1, (int)strlen(hdr) - p2 - 1, stepOut, 128);
    }
}

/* forward: fill a for-frame's step clause without emitting code */
/**
 * @brief  把 for 的 init/step 子句解析成赋值操作码存入帧
 * @param  text: 子句文本
 * @param  pOp: 输出操作码
 * @param  pLhs: 输出左值缓冲
 * @param  pExpr: 输出表达式缓冲
 * @retval 无
 */
static void EmitClauseToFrame(const char *text, int *pOp, char *pLhs, char *pExpr);

/** Emit an init/step clause: assignment if it parses, else bare eval. */
/**
 * @brief  编译 for 的 init/step 子句：能解析为赋值则发赋值操作码，否则发求值
 * @param  c 编译器
 * @param  text 子句文本
 * @param  pOp 输出操作码
 * @param  pLhs 输出左值
 * @retval 0 成功；-1 子句为空
 */
static int EmitClause(Compiler_T *c, const char *text, int *pOp, char *pLhs)
{
    int lhsEnd = 0, expr = 0;
    int op = ParseAssign(text, &lhsEnd, &expr);
    char lhs[FL_I_LHS], ex[FL_I_TEXT];
    if (text[0] == '\0') { pOp[0] = 0; pLhs[0] = 0; return -1; }
    if (op != 0)
    {
        TrimCopy(text, lhsEnd, lhs, sizeof(lhs));
        TrimCopy(text + expr, (int)strlen(text) - expr, ex, sizeof(ex));
        pOp[0] = op - 1; /* store as 0 := , 1 += ... */
        snprintf(pLhs, FL_I_LHS, "%s", lhs);
        CEmit(c, I_ASSIGN, (uint8_t)(op - 1), -1, lhs, ex);
    }
    else
    {
        pOp[0] = 0;
        pLhs[0] = 0;
        CEmit(c, I_EVAL, 0, -1, NULL, text);
    }
    return 0;
}

/* ---- module / namespace expansion (compile-time, recursive bounded) ---- */
#define FL_MOD_DEPTH_MAX 2
#define FL_MOD_EXPAND_SIZE 640
/* Layer buffers: index = recursion depth. FL_MOD_TMP is a dedicated staging
 * buffer so the prefix step never aliases the recursive-expansion buffer. */
#define FL_MOD_TMP (FL_MOD_DEPTH_MAX + 1)
static char s_ModExpand[FL_MOD_DEPTH_MAX + 2][FL_MOD_EXPAND_SIZE];

/**
 * @brief  判断模块名标识符字符（内部函数）
 * @param  c: 输入字符
 * @retval 是字母、数字或下划线返回非 0
 */
static int ModIsIdent(char c)
{
    return (isalnum((unsigned char)c) != 0) || c == '_';
}

/* Prefix every top-level `func NAME` in src with "prefix." into dst. */
/**
 * @brief  把源码中 func 定义的函数名改写为模块点分前缀名
 * @param  src 源文本
 * @param  dst 输出缓冲
 * @param  cap 输出容量
 * @param  prefix 模块前缀
 * @retval 0 成功；-1 溢出
 */
static int ModPrefixFuncs(const char *src, char *dst, size_t cap, const char *prefix)
{
    size_t o = 0;
    const char *p = src;
    while (*p != '\0')
    {
        if (o >= cap - 1) return -1;
        /* detect keyword "func" at a statement boundary */
        if (strncmp(p, "func", 4) == 0 && !ModIsIdent(p[4]) &&
            (p == src || !ModIsIdent(p[-1])))
        {
            const char *q = p + 4;
            size_t n, k;
            /* ensure a statement separator before this func so consecutive
             * definitions do not merge into a single statement */
            if (o > 0 && dst[o - 1] != ';' && dst[o - 1] != '\n' && dst[o - 1] != '{')
            {
                if (o >= cap - 1) return -1;
                dst[o++] = ';';
            }
            /* keep the `func` keyword itself */
            if (o + 4 >= cap) return -1;
            for (k = 0; k < 4; k++) dst[o++] = p[k];
            while (*q == ' ' || *q == '\t') { if (o < cap - 1) dst[o++] = *q; q++; }
            n = 0;
            while (ModIsIdent(q[n])) n++;
            if (n > 0)
            {
                if (o + strlen(prefix) + 1 >= cap) return -1;
                for (k = 0; k < strlen(prefix); k++) dst[o++] = prefix[k];
                dst[o++] = '.';
                for (k = 0; k < n && o < cap - 1; k++) dst[o++] = q[k];
                p = q + n;
            }
            else
            {
                p = p + 4;
            }
            continue;
        }
        dst[o++] = *p++;
    }
    dst[o] = '\0';
    return 0;
}

/* Expand `module NAME { body }` into prefixed top-level definitions.
 * Recurses for nested modules with a hard depth limit. Each recursion level
 * writes into its own buffer; prefixing stages through FL_MOD_TMP so no two
 * src/dst operands ever alias. */
/**
 * @brief  展开源码中的 module 语法为点分名（受深度限制防止无限递归）
 * @param  src: 源文本
 * @param  dst: 输出缓冲
 * @param  cap: 输出容量
 * @param  depth: 当前递归深度
 * @retval 0 成功；-1 溢出或超深
 */
static int ModExpand(const char *src, char *dst, size_t cap, int depth)
{
    const char *p = src;
    size_t o = 0;
    if (depth > FL_MOD_DEPTH_MAX) return -1;
    while (*p != '\0')
    {
        if (o >= cap - 1) return -1;
        if (strncmp(p, "module", 6) == 0 && !ModIsIdent(p[6]) &&
            (p == src || !ModIsIdent(p[-1])))
        {
            const char *q = p + 6, *name, *nb;
            int end;
            char modname[32];
            char inner[FL_MOD_EXPAND_SIZE];
            size_t k, seg;
            while (*q == ' ' || *q == '\t') q++;
            name = q;
            while (ModIsIdent(*q)) q++;
            if (q == name) return -1;
            {
                size_t nl = (size_t)(q - name);
                if (nl >= sizeof(modname)) return -1;
                memcpy(modname, name, nl); modname[nl] = '\0';
            }
            while (*q == ' ' || *q == '\t') q++;
            if (*q != '{') return -1;
            nb = q;
            end = FindMatching(nb, 0, '{', '}');
            if (end < 0) return -1;
            {
                size_t bl = (size_t)(end - 1);
                if (bl >= sizeof(inner)) return -1;
                memcpy(inner, nb + 1, bl); inner[bl] = '\0';
            }
            /* stage 1: recursively expand module body into its own layer */
            if (ModExpand(inner, s_ModExpand[depth + 1],
                          sizeof(s_ModExpand[depth + 1]), depth + 1) != 0) return -1;
            /* stage 2: prefix func names through the dedicated temp buffer */
            if (ModPrefixFuncs(s_ModExpand[depth + 1], s_ModExpand[FL_MOD_TMP],
                               sizeof(s_ModExpand[FL_MOD_TMP]), modname) != 0) return -1;
            /* stage 3: append prefixed result to THIS dst */
            seg = strlen(s_ModExpand[FL_MOD_TMP]);
            if (o + seg >= cap) return -1;
            for (k = 0; k < seg; k++) dst[o++] = s_ModExpand[FL_MOD_TMP][k];
            p = nb + end + 1;
            continue;
        }
        dst[o++] = *p++;
    }
    dst[o] = '\0';
    return 0;
}

/** Compile a program into bytecode. Returns 0 on OK. */
/**
 * @brief  编译脚本：先展开 module 语法，再逐条语句编译为字节码
 * @param  program 脚本源码
 * @param  c 编译器
 * @retval 0 成功；-1 编译错误
 */
static int Compile(const char *program, Compiler_T *c)
{
    char stmt[300];
    const char *source = program;
    if (strstr(program, "module") != NULL)
    {
        if (ModExpand(program, s_ModExpand[FL_MOD_DEPTH_MAX],
                      sizeof(s_ModExpand[FL_MOD_DEPTH_MAX]), 0) == 0)
            source = s_ModExpand[FL_MOD_DEPTH_MAX];
        else
        {
            CMD_PrintErr(s_ActiveCtx ? s_ActiveCtx->comX : 0, "module expansion error\r\n");
            return -1;
        }
    }
    if (CompilerInit(c) != 0) return -1;
    c->poolUsed = 1U;   /* offset 0 stays reserved for "" */
    c->pool[0] = '\0';
    InitFrame(&c->frames[0]);
    snprintf(c->frames[0].src, sizeof(c->frames[0].src), "%s", source);
    c->frames[0].pos = 0;
    c->frames[0].type = CF_ROOT;
    c->sp = 0;

    while (c->sp >= 0)
    {
        int kwLen;
        const char *p;
        if (!NextStatement(&c->frames[c->sp], stmt, (int)sizeof(stmt)))
        {
            if (c->frames[c->sp].type == CF_ROOT) { c->sp = -1; break; }
            FinalizeFrame(c);
            continue;
        }
        p = stmt;
        SkipSpaces(&p);
        kwLen = 0;
        while (IsIdentChar(p[kwLen])) kwLen++;

        /* keyword statements */
        if (kwLen == 4 && strncmp(p, "func", 4) == 0)
        {
#if !FL_ALLOW_USER_FUNC
            /* User-defined functions are disabled in felis_config.h. Report it
             * here, at the declaration itself, so the error names the feature
             * instead of surfacing later as "unknown function". */
            CMD_PrintErr(s_ActiveCtx ? s_ActiveCtx->comX : 0,
                         "func is disabled in this build (FL_ALLOW_USER_FUNC=0)\r\n");
            return -1;
#endif
#if FL_ALLOW_USER_FUNC
            int np = 4, rp, lb, rb, i;
            char fname[FL_FUNC_NAME];
            char header[128];
            FuncDef_T *fd = NULL;
            while (p[np] == ' ' || p[np] == '\t') np++;
            {
                int e = np;
                while (IsIdentChar(p[e]) || p[e] == '.') e++;
                if (e == np) { CMD_PrintErr(s_ActiveCtx ? s_ActiveCtx->comX : 0, "bad func name\r\n"); return -1; }
                TrimCopy(p + np, e - np, fname, sizeof(fname));
            }
            while (p[np] != '\0' && p[np] != '(') np++;
            rp = FindMatching(p, np, '(', ')');
            rb = FindBlock(p, (rp >= 0) ? rp : np, &lb);
            if (rp < 0 || rb < 0) { CMD_PrintErr(s_ActiveCtx ? s_ActiveCtx->comX : 0, "bad func header\r\n"); return -1; }
            TrimCopy(p + np + 1, rp - np - 1, header, sizeof(header));
            for (i = 0; i < s_FuncCount; i++)
            {
                if (strcmp(s_Funcs[i].name, fname) == 0) { fd = &s_Funcs[i]; break; }
            }
            if (fd == NULL)
            {
                if (s_FuncCount >= FL_FUNC_MAX) { CMD_PrintErr(s_ActiveCtx ? s_ActiveCtx->comX : 0, "func table full\r\n"); return -1; }
                fd = &s_Funcs[s_FuncCount++];
            }
            memset(fd, 0, sizeof(*fd));
            snprintf(fd->name, sizeof(fd->name), "%s", fname);
            fd->paramCount = 0;
            {
                const char *q = header;
                while (*q != '\0' && fd->paramCount < FL_FUNC_PARAMS)
                {
                    const char *tok = q;
                    const char *comma = strchr(q, ',');
                    int end = (comma != NULL) ? (int)(comma - q) : (int)strlen(q);
                    while (*q != '\0' && q < tok + end) q++;
                    while (tok < q && (*tok == ' ' || *tok == '\t')) tok++;
                    if (*tok == '$')
                    {
                        int k = 0;
                        fd->params[fd->paramCount][k++] = '$';
                        tok++;
                        while (IsIdentChar(*tok) && k < FL_FUNC_NAME - 1)
                            fd->params[fd->paramCount][k++] = *tok++;
                        fd->params[fd->paramCount][k] = '\0';
                        fd->paramCount++;
                    }
                    if (comma != NULL) q = comma + 1;
                    else break;
                }
            }
            TrimCopy(p + lb + 1, rb - lb - 1, fd->body, sizeof(fd->body));
            continue;
#endif /* FL_ALLOW_USER_FUNC */
        }
        if (kwLen == 6 && strncmp(p, "return", 6) == 0)
        {
            char ex[FL_I_TEXT];
            const char *e = p + 6;
            SkipSpaces(&e);
            snprintf(ex, sizeof(ex), "%s", e);
            CEmit(c, I_RET, 0, -1, NULL, ex);
            continue;
        }
        if (kwLen == 5 && strncmp(p, "guard", 5) == 0)
        {
            char cond[128];
            const char *e = p + 5;
            SkipSpaces(&e);
            snprintf(cond, sizeof(cond), "%s", e);
            CEmit(c, I_GUARD, 0, -1, NULL, cond);
            continue;
        }
        /* global $a, $b: mark names as writable globals for this call.
         * Emitted as its own instruction so the check happens at run time,
         * when the function is actually executing. */
        if (kwLen == 6 && strncmp(p, "global", 6) == 0)
        {
            const char *e = p + 6;
            char gnames[FL_I_TEXT];
            SkipSpaces(&e);
            snprintf(gnames, sizeof(gnames), "%s", e);
            CEmit(c, I_GLOBAL, 0, -1, NULL, gnames);
            continue;
        }
        if (kwLen == 2 && strncmp(p, "if", 2) == 0)
        {
            int lp = 0, rp, lb, rb;
            char cond[128], body[FL_BLOCK_BUF_SIZE];
            while (p[lp] != '\0' && p[lp] != '(') lp++;
            rp = FindMatching(p, lp, '(', ')');
            rb = FindBlock(p, (rp >= 0) ? rp : lp, &lb);
            if (rp < 0 || rb < 0) { CMD_PrintErr(s_ActiveCtx ? s_ActiveCtx->comX : 0, "bad if\r\n"); return -1; }
            TrimCopy(p + lp + 1, rp - lp - 1, cond, sizeof(cond));
            TrimCopy(p + lb + 1, rb - lb - 1, body, sizeof(body));
            {
                CFrame_T *nf;
                int jzPos = CEmit(c, I_JZ, 0, -1, NULL, cond);
                int after = rb + 1;
                const char *e = p + after;
                SkipSpaces(&e);
                if (strncmp(e, "else", 4) == 0)
                {
                    int elb = 0, erb;
                    while (e[elb] != '\0' && e[elb] != '{') elb++;
                    erb = FindBlock(e, elb, NULL);
                    if (erb >= 0)
                    {
                        if (c->sp + 1 >= c->frameCap) return -1;
                        c->sp++;
                        nf = &c->frames[c->sp];
                        InitFrame(nf);
                        snprintf(nf->src, sizeof(nf->src), "%s", body);
                        nf->pos = 0; nf->type = CF_IF; nf->jz = jzPos; nf->hasElse = 1;
                        TrimCopy(e + elb + 1, erb - elb - 1, nf->elseSrc, sizeof(nf->elseSrc));
                        continue;
                    }
                }
                if (c->sp + 1 >= c->frameCap) return -1;
                c->sp++;
                nf = &c->frames[c->sp];
                InitFrame(nf);
                snprintf(nf->src, sizeof(nf->src), "%s", body);
                nf->pos = 0; nf->type = CF_IF; nf->jz = jzPos; nf->hasElse = 0;
            }
            continue;
        }
        if (kwLen == 4 && strncmp(p, "loop", 4) == 0)
        {
            int lb, rb;
            char body[FL_BLOCK_BUF_SIZE];
            rb = FindBlock(p, 0, &lb);
            if (rb < 0) return -1;
            TrimCopy(p + lb + 1, rb - lb - 1, body, sizeof(body));
            {
                CFrame_T *nf;
                int top = c->count; /* no leading JZ: unconditional loop */
                if (c->sp + 1 >= c->frameCap) return -1;
                c->sp++;
                nf = &c->frames[c->sp];
                InitFrame(nf);
                snprintf(nf->src, sizeof(nf->src), "%s", body);
                nf->pos = 0; nf->type = CF_LOOP; nf->loopTop = top;
            }
            continue;
        }
        if (kwLen == 5 && strncmp(p, "while", 5) == 0)
        {
            int lp = 0, rp, lb, rb;
            char cond[128], body[FL_BLOCK_BUF_SIZE];
            while (p[lp] != '\0' && p[lp] != '(') lp++;
            rp = FindMatching(p, lp, '(', ')');
            rb = FindBlock(p, (rp >= 0) ? rp : lp, &lb);
            if (rp < 0 || rb < 0) return -1;
            TrimCopy(p + lp + 1, rp - lp - 1, cond, sizeof(cond));
            TrimCopy(p + lb + 1, rb - lb - 1, body, sizeof(body));
            {
                CFrame_T *nf;
                int top = c->count;
                int jzPos = CEmit(c, I_JZ, 0, -1, NULL, cond);
                if (c->sp + 1 >= c->frameCap) return -1;
                c->sp++;
                nf = &c->frames[c->sp];
                InitFrame(nf);
                snprintf(nf->src, sizeof(nf->src), "%s", body);
                nf->pos = 0; nf->type = CF_WHILE; nf->jz = jzPos; nf->loopTop = top;
            }
            continue;
        }
        if (kwLen == 3 && strncmp(p, "for", 3) == 0)
        {
            int lp = 0, rp, lb, rb;
            char hdr[200], initS[128], condS[128], stepS[128], body[FL_BLOCK_BUF_SIZE];
            while (p[lp] != '\0' && p[lp] != '(') lp++;
            rp = FindMatching(p, lp, '(', ')');
            rb = FindBlock(p, (rp >= 0) ? rp : lp, &lb);
            if (rp < 0 || rb < 0) return -1;
            TrimCopy(p + lp + 1, rp - lp - 1, hdr, sizeof(hdr));
            TrimCopy(p + lb + 1, rb - lb - 1, body, sizeof(body));
            SplitForHeader(hdr, initS, condS, stepS);
            {
                CFrame_T *nf;
                int top, jzPos;
                int iOp; char iLhs[FL_I_LHS];
                EmitClause(c, initS, &iOp, iLhs);
                top = c->count;
                if (condS[0] == '\0')
                    jzPos = -1; /* unconditional: no JZ */
                else
                    jzPos = CEmit(c, I_JZ, 0, -1, NULL, condS);
                if (c->sp + 1 >= c->frameCap) return -1;
                c->sp++;
                nf = &c->frames[c->sp];
                InitFrame(nf);
                snprintf(nf->src, sizeof(nf->src), "%s", body);
                nf->pos = 0; nf->type = CF_FOR; nf->jz = jzPos; nf->loopTop = top;
                if (condS[0] == '\0')
                {
                    /* force patch target irrelevant; break uses endPc anyway */
                    nf->jz = -1;
                }
                EmitClauseToFrame(stepS, &nf->stepOp, nf->stepLhs, nf->stepText);
            }
            continue;
        }
        if (kwLen == 5 && strncmp(p, "break", 5) == 0)
        {
            int pos = CEmit(c, I_JMP, 0, -1, NULL, NULL);
            CFrame_T *loop = NULL;
            int s = c->sp;
            while (s >= 0)
            {
                if (c->frames[s].type == CF_WHILE || c->frames[s].type == CF_FOR ||
                    c->frames[s].type == CF_LOOP)
                { loop = &c->frames[s]; break; }
                s--;
            }
            if (loop != NULL)
            {
                c->code[pos].a = (int16_t)loop->breakHead;
                loop->breakHead = pos;
            }
            continue;
        }
        if (kwLen == 8 && strncmp(p, "continue", 8) == 0)
        {
            int pos = CEmit(c, I_JMP, 0, -1, NULL, NULL);
            CFrame_T *loop = NULL;
            int s = c->sp;
            while (s >= 0)
            {
                if (c->frames[s].type == CF_WHILE || c->frames[s].type == CF_FOR ||
                    c->frames[s].type == CF_LOOP)
                { loop = &c->frames[s]; break; }
                s--;
            }
            if (loop != NULL)
            {
                c->code[pos].a = (int16_t)loop->contHead;
                loop->contHead = pos;
            }
            continue;
        }
        if (kwLen == 5 && strncmp(p, "after", 5) == 0)
        {
            /* after <ms> {block} -> I_TIMER mode 0. Reuse one source slot. */
            int msStart = 5;
            int lb = 0, rb;
            char msText[32], src[FL_TIMER_SRC_SIZE];
            while (p[msStart] == ' ' || p[msStart] == '\t') msStart++;
            lb = 0;
            while (p[lb] != '\0' && p[lb] != '{') lb++;
            rb = FindBlock(p, lb, NULL);
            if (rb < 0) return -1;
            TrimCopy(p + msStart, lb - msStart, msText, sizeof(msText));
            TrimCopy(p + lb + 1, rb - lb - 1, src, sizeof(src));
            {
                char tbuf[FL_I_TEXT];
                snprintf(tbuf, sizeof(tbuf), "%s|%s", msText, src);
                CEmit(c, I_TIMER, 0, -1, NULL, tbuf);
            }
            continue;
        }
        if (kwLen == 5 && strncmp(p, "every", 5) == 0)
        {
            int msStart = 5;
            int lb = 0, rb;
            char msText[32], src[FL_TIMER_SRC_SIZE];
            while (p[msStart] == ' ' || p[msStart] == '\t') msStart++;
            lb = 0;
            while (p[lb] != '\0' && p[lb] != '{') lb++;
            rb = FindBlock(p, lb, NULL);
            if (rb < 0) return -1;
            TrimCopy(p + msStart, lb - msStart, msText, sizeof(msText));
            TrimCopy(p + lb + 1, rb - lb - 1, src, sizeof(src));
            {
                char tbuf[FL_I_TEXT];
                snprintf(tbuf, sizeof(tbuf), "%s|%s", msText, src);
                CEmit(c, I_TIMER, 1, -1, NULL, tbuf);
            }
            continue;
        }

        /* plain statement: assignment, expression statement or command */
        {
            int lhsEnd = 0, expr = 0;
            int op = ParseAssign(stmt, &lhsEnd, &expr);
            if (op != 0)
            {
                char lhs[FL_I_LHS], ex[FL_I_TEXT];
                TrimCopy(stmt, lhsEnd, lhs, sizeof(lhs));
                TrimCopy(stmt + expr, (int)strlen(stmt) - expr, ex, sizeof(ex));
                CEmit(c, I_ASSIGN, (uint8_t)(op - 1), -1, lhs, ex);
            }
            else if (IsExprStatement(stmt))
            {
                /* method call with side effects ($a.push(4)) or a bare
                 * function call: evaluate as an expression, not a command. */
                CEmit(c, I_EVAL, 0, -1, NULL, stmt);
            }
            else
            {
                CEmit(c, I_CMD, 0, -1, NULL, stmt);
            }
        }
    }

#if FL_USE_EXPR_BC
    /* Precompile expressions only for programs that loop. A straight-line
     * program evaluates each expression once, so paying for parsing+flattening
     * up front is a net loss; those stay on the dynamic path. Looping programs
     * re-evaluate the same expressions many times and gain the most. With
     * FL_USE_EXPR_BC disabled this whole stage is compiled out and every
     * expression runs through the dynamic parse-and-evaluate path. */
    {
        int i, hasLoop = 0;
        for (i = 0; i < c->count; i++)
        {
            if (c->code[i].op == I_JMP && c->code[i].a <= i) { hasLoop = 1; break; }
        }
        if (hasLoop)
        {
            /* bc now comes from the static slot (see CompilerStore_T): the
             * array is ~14 KB and a nested call needs three of them alive at
             * once (FL_Check, FL_Execute, CallHandler), which alone exceeded
             * the pool. */
            if (c->bc != NULL)
            {
                for (i = 0; i < c->bcCap; i++) c->bc[i].count = -1;
                /* Also bounded by bcCap: instruction index i is used as the bc
                 * index, so instructions past bcCap simply stay uncompiled and fall
                 * back to the dynamic path (ins->bc keeps -1). */
                for (i = 0; i < c->count && i < c->bcCap; i++)
                {
                    Inst_T *ins = &c->code[i];
                    if ((ins->op == I_ASSIGN || ins->op == I_EVAL ||
                         ins->op == I_JZ || ins->op == I_GUARD) &&
                        CInsText(c, ins)[0] != '\0')
                    {
                        if (Felis_CompileExprCode(CInsText(c, ins), &c->bc[i]) == 0)
                            ins->bc = (int16_t)i;
                    }
                }
            }
        }
    }
#endif /* FL_USE_EXPR_BC */
    return 0;
}

/* helper used by Compile: fill a frame's step clause without emitting code */
/**
 * @brief  把 for 子句解析结果填入帧缓冲（不立即发射字节码）
 * @param  text 子句文本
 * @param  pOp 输出操作码
 * @param  pLhs 输出左值
 * @param  pExpr 输出表达式
 * @retval 无
 */
static void EmitClauseToFrame(const char *text, int *pOp, char *pLhs, char *pExpr)
{
    int lhsEnd = 0, expr = 0;
    int op = ParseAssign(text, &lhsEnd, &expr);
    if (text[0] == '\0') { pOp[0] = 0; pLhs[0] = 0; pExpr[0] = 0; return; }
    if (op != 0)
    {
        TrimCopy(text, lhsEnd, pLhs, FL_I_LHS);
        TrimCopy(text + expr, (int)strlen(text) - expr, pExpr, 128);
        pOp[0] = op - 1;
    }
    else
    {
        pOp[0] = 0;
        pLhs[0] = 0;
        snprintf(pExpr, 128, "%s", text);
    }
}

/* ------------------------------------------------------------------ */
/* VM execution                                                        */
/* ------------------------------------------------------------------ */

static int RegisterTimer(Context_T *ctx, int periodic, const char *payload);

/** Evaluate a comma-separated expression list at top level into a tuple.
 *  Used by multi-value return. A single expression returns a plain value. */
/**
 * @brief  求值逗号分隔的多表达式，组装为元组值
 * @param  ctx 执行上下文
 * @param  text 表达式文本
 * @param  out 输出元组值
 * @retval 0 成功；-1 失败
 */
static int EvalMultiExpr(Context_T *ctx, const char *text, FLVal_T *out)
{
    char expanded[512];
    int start = 0, i, depth = 0, quote = 0, nitem = 0;
    FLVal_T tuple;
    ExpandExpression(ctx, text, expanded, sizeof(expanded));
    for (i = 0; expanded[i] != '\0'; i++)
    {
        char c = expanded[i];
        if (quote) { if (c == '\\' && expanded[i+1]) { i++; continue; } if (c == quote) quote = 0; continue; }
        if (c == '"' || c == '\'') { quote = c; continue; }
        if (c == '(' || c == '[' || c == '{') depth++;
        else if (c == ')' || c == ']' || c == '}') depth--;
        else if (c == ',' && depth == 0) nitem++;
    }
    if (nitem == 0) return EvalExpr(expanded, out);
    tuple = FLVal_MakeTuple((uint32_t)(nitem + 1));
    if (tuple.tuple == NULL) return -1;
    start = 0; depth = 0; quote = 0;
    {
        int slot = 0;
        for (i = 0; ; i++)
        {
            char c = expanded[i];
            int split = 0;
            if (c != '\0')
            {
                if (quote) { if (c == '\\' && expanded[i+1]) { i++; continue; } if (c == quote) quote = 0; continue; }
                if (c == '"' || c == '\'') { quote = c; continue; }
                if (c == '(' || c == '[' || c == '{') depth++;
                else if (c == ')' || c == ']' || c == '}') depth--;
                else if (c == ',' && depth == 0) split = 1;
            }
            if (split || c == '\0')
            {
                char part[256];
                int len = i - start;
                if (len > 255) len = 255;
                memcpy(part, expanded + start, (size_t)len); part[len] = '\0';
                {
                    FLVal_T pv;
                    FLVal_Reset(&pv);
                    if (EvalExpr(part, &pv) != 0) { FLVal_Clear(&tuple); return -1; }
                    FLVal_TupleSetAt(tuple.tuple, (uint32_t)slot, &pv);
                    FLVal_Clear(&pv);
                }
                slot++;
                start = i + 1;
                if (c == '\0') break;
            }
        }
    }
    FLVal_Copy(out, &tuple);
    FLVal_Clear(&tuple);
    return 0;
}
/**
 * @brief  执行语句字节码主循环（内部函数）
 * @param  ctx: 通道上下�?
 * @param  c: 已完成编译的编译�?
 * @param  pRet: 输出顶层返回值（可为 NULL�?
 * @retval 0 成功；负数表示运行错�?
 * @note   线性扫描指令流：赋值、表达式求值、条件跳转�?
 *         循环回边、guard 与重定向均在此处理�?
 */
/* ---- ָ��Ԥ�㣨Lua ʽ hook �������棩 ----
 *
 * Ϊʲô��Ҫ����ԭ�е� FL_LOOP_ITER_MAX ֻ��"�����ת����"������
 * backwards ��ÿ�� RunCode ֡����һ�� ���� Ƕ�׺������ø��Զ���һǧ�ζ�ȡ�
 * һ���������������á�����ѭ���������ܶ���ָ������ƹ�����
 *
 * �������"ȫ��ָ��Ԥ��"��һ�����붥��ִ�У��͸�һ����ָ�������ޣ�
 * ����Ƕ��֡������һ�����������������ֹ����ִ�С�
 *
 * ���壺
 *   s_BudgetLimit == 0  ���ޣ�Ĭ�ϣ���Ϊ��֮ǰ��ȫһ�£�
 *   s_BudgetLeft  �ݼ����� 0 ʱ�� ctx->propagate �� VM ����˳�
 *
 * Ƕ�׵��ã�CallHandler �ٽ� RunCode����������Ԥ�� ���� ֻ���������һ�Ρ�
 */
static uint32_t s_BudgetLimit = 0U;
static uint32_t s_BudgetLeft  = 0U;
static uint8_t  s_BudgetDepth = 0U;

/**
 * @brief ���õ��νű�ִ�е�ָ��������
 * @param limit ���ޣ�0 ��ʾ������
 * @note  �� CMD_StrProcess �� FL_Input ֮ǰ���ã�ִ�н������Զ����㡣
 *        0 ��Ĭ��ֵ��������ɰ汾��ȫ��ͬ����Ϊ��
 */
void FL_SetExecLimit(uint32_t limit)
{
    s_BudgetLimit = limit;
}

/**
 * @brief  获取单次执行的指令预算上限
 * @retval 指令预算上限
 */
uint32_t FL_GetExecLimit(void)
{
    return s_BudgetLimit;
}

/**
 * @brief  执行编译后的字节码：设置活动上下文、初始化指令预算并逐条执行
 * @note   嵌套调用共享同一预算，防止死循环耗尽。
 * @param  ctx 执行上下文
 * @param  c 编译器
 * @param  pRet 输出返回值
 * @retval 0 成功；非 0 错误码
 */
static int RunCode(Context_T *ctx, Compiler_T *c, FLVal_T *pRet)
{
    int pc = 0;
    int backwards = 0;
    int rc = 0;
    Context_T *prevCtx = s_ActiveCtx;
    s_ActiveCtx = ctx;

    /* ֻ����������ʱ����Ԥ�㣻Ƕ��֡����ͬһ��ʣ���� */
    if (s_BudgetDepth == 0U)
    {
        s_BudgetLeft = s_BudgetLimit;
    }

    /* Ԥ���Ѻľ������֡"�뿪"֮������߻������ٽ��µ�֡
     * ��������ִ���ߵ�����һ������ + RunCode ·������
     * ����ֱ�Ӳ���ѭ��������ֹ״̬һ·����ȥ�� */
    if (s_BudgetLimit != 0U && s_BudgetLeft == 0U && s_BudgetDepth > 0U)
    {
        s_ActiveCtx = prevCtx;
        return rc;
    }

    s_BudgetDepth++;
    while (pc >= 0 && pc < c->count)
    {
        /* lightweight error propagation: `?` / `guard` set this flag; abort
         * the current bytecode frame and return (value, err) to the caller. */
        if (ctx->propagate)
        {
            ctx->propagate = 0;
            if (pRet != NULL)
            {
                /* caller frame: propagate (nil, err) upward */
                FLVal_T pair = FLVal_MakeTuple(2);
                FLVal_T nilv = FLVal_MakeNil();
                FLVal_TupleSetAt(pair.tuple, 0, &nilv);
                FLVal_TupleSetAt(pair.tuple, 1, &ctx->lastError);
                FLVal_Copy(pRet, &pair);
                FLVal_Clear(&pair); FLVal_Clear(&nilv);
            }
            else
            {
                /* top-level: unhandled error -> stderr */
                char msg[128];
                ValueToString(&ctx->lastError, msg, sizeof(msg));
                CMD_PrintErr(ctx->comX, "error: %s\r\n", msg);
            }
            ctx->status = -1;
            break;
        }
        /* ---- ָ��Ԥ���飨ÿִ��һ����һ�Σ�----
         * ����ȡָ��֮ǰ����֤����ֹ������������������á�
         * limit==0 ʱֻ��һ�� uint32 �жϣ�-O1 �¿����ɺ��ԡ� */
        if (s_BudgetDepth > 0U && s_BudgetLeft != 0U)
        {
            if (s_BudgetLeft == 1U)
            {
                s_BudgetLeft = 0U;
                CMD_PrintErr(ctx->comX, "script aborted: instruction limit reached\r\n");
                pc = c->count;      /* �뿪��ǰ֡ */
                break;
            }
            s_BudgetLeft--;
        }

        Inst_T *ins = &c->code[pc];
        switch (ins->op)
        {
        case I_NOP:
            pc++;
            break;
        case I_ASSIGN:
            rc = DoAssign(ctx, ins->lhs, ins->sub, CInsText(c, ins), FL_BC_OF(c, ins));
            if (rc == 0 && strcmp(ins->lhs, "$stdio") != 0 &&
                strcmp(ins->lhs, "$stderr") != 0)
                ctx->status = 0;
            else if (rc != 0) ctx->status = -1;
            pc++;
            break;
        case I_EVAL:
        {
            char expanded[256];
            FelisValueData_T v;
            const ExprCode_T *bc = FL_BC_OF(c, ins);
            if (bc == NULL || bc->count < 0)
                ExpandExpression(ctx, CInsText(c, ins), expanded, sizeof(expanded));
            if (EvalExprBc(bc, expanded, &v) != 0) ctx->status = -1;
            pc++;
            break;
        }
        case I_CMD:
            rc = ExecCommandLine(ctx, CInsText(c, ins), NULL, 0U);
            ctx->status = rc;
            pc++;
            break;
        case I_JZ:
        {
            char expanded[256];
            FelisValueData_T v;
            const ExprCode_T *bc = FL_BC_OF(c, ins);
            if (bc == NULL || bc->count < 0)
                ExpandExpression(ctx, CInsText(c, ins), expanded, sizeof(expanded));
            if (EvalExprBc(bc, expanded, &v) != 0)
            {
                CMD_PrintErr(ctx->comX, "condition error: %s\r\n", CInsText(c, ins));
                pc = ins->a;
            }
            else if (!ExprTruthy(&v))
            {
                pc = ins->a;
            }
            else pc++;
            break;
        }
        case I_GUARD:
        {
            char expanded[256];
            FelisValueData_T v;
            const ExprCode_T *bc = FL_BC_OF(c, ins);
            if (bc == NULL || bc->count < 0)
                ExpandExpression(ctx, CInsText(c, ins), expanded, sizeof(expanded));
            if (EvalExprBc(bc, expanded, &v) != 0 || !ExprTruthy(&v))
            {
                FLVal_T msg;
                FLVal_Reset(&msg);
                msg.kind = FELISV_STR;
                msg.str = FLStr_New("guard failed", (size_t)-1);
                FLVal_Clear(&ctx->lastError);
                FLVal_Copy(&ctx->lastError, &msg);
                FLVal_Clear(&msg);
                ctx->propagate = 1;
                ctx->status = -1;
            }
            pc++;
            break;
        }
        case I_JMP:
            if (ins->a <= pc) backwards++;
            if (backwards > FL_LOOP_ITER_MAX)
            {
                CMD_PrintErr(ctx->comX, "loop iteration limit\r\n");
                pc = c->count;
            }
            else pc = ins->a;
            break;
        case I_TIMER:
            RegisterTimer(ctx, ins->sub, CInsText(c, ins));
            pc++;
            break;
        case I_GLOBAL:
            /* Record each named variable as global for the rest of this call.
             * Names already in the variable table are matched by index so the
             * rollback can skip exactly those slots. */
            {
                const char *q = CInsText(c, ins);
                while (*q != '\0' && ctx->globalCount < FL_GLOBAL_MAX)
                {
                    char gname[24];
                    size_t k = 0;
                    int gi;

                    while (*q == ' ' || *q == '\t' || *q == ',') q++;
                    if (*q == '\0') break;
                    if (*q == '$') gname[k++] = *q++;
                    while (IsIdentChar(*q) && k < sizeof(gname) - 1U) gname[k++] = *q++;
                    gname[k] = '\0';
                    if (k <= 1U) continue;   /* bare '$' or empty */

                    gi = UserVarEnsure(ctx, gname);
                    if (gi >= 0)
                    {
                        ctx->globals[ctx->globalCount++] = (uint16_t)gi;
                    }
                }
            }
            pc++;
            break;
        case I_RET:
            if (pRet != NULL)
            {
                FLVal_Reset(pRet);
                if (CInsText(c, ins)[0] != '\0')
                {
                    if (EvalMultiExpr(ctx, CInsText(c, ins), pRet) != 0) ctx->status = -1;
                }
            }
            pc = c->count; /* leave the current bytecode frame */
            break;
        default:
            pc++;
            break;
        }
    }
    s_ActiveCtx = prevCtx;
    if (s_BudgetDepth > 0U)
    {
        s_BudgetDepth--;
    }
    return rc;
}

/* ------------------------------------------------------------------ */
/* timer helpers                                                       */
/* ------------------------------------------------------------------ */

/**
 * @brief  注册定时任务（内部函数）
 * @param  ctx: 通道上下�?
 * @param  periodic: �?0 表示周期任务（every），否则为单次（after�?
 * @param  payload: "毫秒|程序" 形式的载�?
 * @retval 0 成功；定时器表满或格式错误返�?-1
 */
static int RegisterTimer(Context_T *ctx, int periodic, const char *payload)
{
    const char *bar = strchr(payload, '|');
    char msText[32];
    long ms;
    int slot = -1;
    int i;
    uint32_t ticks;
    if (bar == NULL) return -1;
    TrimCopy(payload, (int)(bar - payload), msText, sizeof(msText));
    ms = strtol(msText, NULL, 10);
    if (ms <= 0 || ms > 655350) { CMD_PrintErr(ctx->comX, "bad timer period\r\n"); return -1; }
    ticks = (uint32_t)((ms + 9) / 10);
    if (ticks < 1) ticks = 1;
    for (i = 0; i < FL_TIMER_COUNT; i++)
    {
        if (!s_Timers[i].used) { slot = i; break; }
    }
    if (slot < 0)
    {
        CMD_PrintErr(ctx->comX, "timer table full\r\n");
        ctx->status = -1;
        return -1;
    }
    s_Timers[slot].used = 1;
    s_Timers[slot].periodic = periodic;
    s_Timers[slot].period = ticks;
    s_Timers[slot].countdown = ticks;
    s_Timers[slot].comX = ctx->comX;
    snprintf(s_Timers[slot].src, sizeof(s_Timers[slot].src), "%s", bar + 1);
    return 0; /* registration does not change $? */
}

/* Function call handler registered with the expression evaluator. Handles
 * builtin constructors and user-defined functions. Nesting is bounded by
 * FL_CALL_MAX; each level uses a compiled bytecode frame, never C recursion
 * through the parser (the parser itself is table driven). */
/**
 * @brief  查询用户函数表中是否存在指定名字的函数
 * @param  name: 函数名
 * @retval 1 存在；0 不存在
 */
static int FuncExists(const char *name)
{
    int i;
    if (name == NULL) return 0;
    for (i = 0; i < s_FuncCount; i++)
        if (strcmp(s_Funcs[i].name, name) == 0) return 1;
    return 0;
}

/* Called by the `?` postfix: record the error and request propagation. */
/**
 * @brief  错误汇聚回调（供 ? 后缀调用）：记录错误并请求向上传播
 * @param  err: 错误值
 * @retval 无
 */
static void ErrorSink(const FLVal_T *err)
{
    Context_T *ctx = s_ActiveCtx;
    if (ctx == NULL) return;
    FLVal_Clear(&ctx->lastError);
    if (err != NULL) FLVal_Copy(&ctx->lastError, err);
    else ctx->lastError = FLVal_MakeNil();
    ctx->propagate = 1;
}

/**
 * @brief  函数调用回调实现（内部函数）
 * @param  name: 函数�?
 * @param  args: 实参数组
 * @param  argc: 实参个数
 * @param  out: 输出返回�?
 * @retval 0 成功；未定义调用返回 -1
 * @note   命令与函数统一路由：先查用户函数表与命令表�?
 *         再尝试内置调用�?
 */
/* Copy the variable table (and $? status) so the call can be undone. */
static void VarSnapshotTake(Context_T *ctx, VarSnapshot_T *snap)
{
    int i;

    memset(snap, 0, sizeof(*snap));
    for (i = 0; i < (int)FL_VAR_COUNT; i++)
    {
        snap->slots[i].used = ctx->vars[i].used;
        snap->slots[i].hash = ctx->vars[i].hash;
        FLVal_Reset(&snap->slots[i].val);
        if (ctx->vars[i].used != 0)
        {
            FLVal_Copy(&snap->slots[i].val, &ctx->vars[i].val);
        }
    }
}

/* Undo every change a function body made to the variable table: slots that
 * were absent are removed again, slots that existed get their old value back.
 * Names are left in place on purpose - a removed slot keeps its name string so
 * the next UserVarEnsure() reusing that slot overwrites it anyway, and clearing
 * it would only churn the name table. */
/* True when slot `i` was declared `global` by the running function body, in
 * which case the rollback must leave it alone. */
/**
 * @brief  判断变量槽 i 是否在本层被 global 声明（豁免返回时回滚）
 * @param  ctx: 执行上下文
 * @param  i: 变量槽下标
 * @retval 1 是全局声明；0 否
 */
static int VarIsDeclaredGlobal(const Context_T *ctx, int i)
{
    int k;

    for (k = 0; k < (int)ctx->globalCount; k++)
    {
        if ((int)ctx->globals[k] == i)
        {
            return 1;
        }
    }
    return 0;
}

/**
 * @brief  函数返回时恢复变量快照（global 声明的变量穿透写回调用者）
 * @param  ctx: 执行上下文
 * @param  snap: 进入函数时保存的快照
 * @retval 无
 */
static void VarSnapshotRestore(Context_T *ctx, VarSnapshot_T *snap)
{
    int i;

    for (i = 0; i < (int)FL_VAR_COUNT; i++)
    {
        if (VarIsDeclaredGlobal(ctx, i) != 0)
        {
            /* opt-in: the body meant to write through to the caller */
            FLVal_Clear(&snap->slots[i].val);
            continue;
        }
        FLVal_Clear(&ctx->vars[i].val);
        if (snap->slots[i].used != 0)
        {
            /* occupied before the call: restore the old value */
            FLVal_Copy(&ctx->vars[i].val, &snap->slots[i].val);
            ctx->vars[i].used = 1;
            ctx->vars[i].hash = snap->slots[i].hash;
        }
        else
        {
            /* free before the call: drop whatever the body created.
             * The name string is left as-is; UserVarEnsure() overwrites it
             * when the slot is reused, so clearing it would be wasted work. */
            ctx->vars[i].used = 0;
            ctx->vars[i].hash = 0;
        }
        FLVal_Clear(&snap->slots[i].val);
    }
}

/* Record a run-time error so the script can see it through err(). Used by the
 * call path (depth limit, body failure) where there is no expression result to
 * carry an error code. `propagate` is deliberately left alone: the caller gets
 * -1 from the call and decides, rather than having statements skipped. */
/**
 * @brief  设置用户函数调用的错误状态与错误信息
 * @param  ctx: 执行上下文
 * @param  msg: 错误文本
 * @retval 无
 */
static void CallHandlerSetError(Context_T *ctx, const char *msg)
{
    FLVal_T v;
    size_t len = strlen(msg);

    FLVal_Reset(&v);
    v.kind = FELISV_STR;
    v.str = FLStr_New(msg, len);
    ctx->status = -1;
    if (v.str == NULL)
    {
        return;
    }
    FLVal_Clear(&ctx->lastError);
    FLVal_Copy(&ctx->lastError, &v);
    FLVal_Clear(&v);
}


/**
 * @brief  函数调用分发：内置函数、用户函数（含一层嵌套）统一入口
 * @param  name: 函数名
 * @param  args: 实参数组
 * @param  argc: 实参个数
 * @param  out: 返回值
 * @retval 0 成功；负数失败
 * @note   用户函数执行时需再次编译函数体，受编译器槽位限制不支持递归。
 */
static int CallHandler(const char *name, FLVal_T *args, int argc, FLVal_T *out)
{
    Context_T *ctx = s_ActiveCtx;
    FLVal_T builtin;
    int fi = -1;
    int i;

    if (ctx == NULL || name == NULL) return -1;

    if (strcmp(name, "int") == 0)
    {
        FLVal_Reset(out);
        if (argc != 1)
        {
            CMD_PrintErr(ctx->comX, "int() expects 1 argument\r\n");
            return -1;
        }
        out->kind = FELISV_INT;
        if (args[0].kind == FELISV_INT)
        {
            out->i = args[0].i;
        }
        else if (args[0].kind == FELISV_FLOAT)
        {
            out->i = FELIS_INT_FROM_I32((int32_t)args[0].f);
        }
        else if (args[0].kind == FELISV_STR && args[0].str != NULL)
        {
            char *end = NULL;
            long v = strtol(args[0].str->data, &end, 0);
            if (end == args[0].str->data)
            {
                CMD_PrintErr(ctx->comX, "int() bad number\r\n");
                return -1;
            }
            out->i = FELIS_INT_FROM_I32((int32_t)v);
        }
        else
        {
            CMD_PrintErr(ctx->comX, "int() needs number or str\r\n");
            return -1;
        }
        return 0;
    }

    if (strcmp(name, "array") == 0)
    {
        builtin = FLVal_MakeArray();
        for (i = 0; i < argc; i++) FLVal_ArrayPush(&builtin, &args[i]);
        FLVal_Copy(out, &builtin); FLVal_Clear(&builtin); return 0;
    }
    if (strcmp(name, "dict") == 0)
    {
        builtin = FLVal_MakeDict();
        for (i = 0; i + 1 < argc; i += 2)
        {
            FLStr_T *k = FLVal_ToStr(&args[i]);
            if (k != NULL) { FLVal_DictSet(&builtin, k->data, &args[i + 1]); FLStr_Release(k); }
        }
        FLVal_Copy(out, &builtin); FLVal_Clear(&builtin); return 0;
    }
    if (strcmp(name, "set") == 0)
    {
        builtin = FLVal_MakeSet();
        for (i = 0; i < argc; i++)
        {
            FLStr_T *k = FLVal_ToStr(&args[i]);
            if (k != NULL) { FLVal_SetAdd(&builtin, k->data); FLStr_Release(k); }
        }
        FLVal_Copy(out, &builtin); FLVal_Clear(&builtin); return 0;
    }
    if (strcmp(name, "tuple") == 0)
    {
        builtin = FLVal_MakeTuple((uint32_t)argc);
        for (i = 0; i < argc; i++) FLVal_TupleSetAt(builtin.tuple, (uint32_t)i, &args[i]);
        FLVal_Copy(out, &builtin); FLVal_Clear(&builtin); return 0;
    }
    /* drop($name): release the value held by a variable and mark the slot free.
     * Returns 1 if the variable existed, 0 otherwise.
     *
     * This is the explicit way to give memory back: a value is otherwise freed
     * only when its refcount hits zero, and a script that keeps overwriting
     * `$big` with new arrays leaves the old ones to be reclaimed whenever the
     * name is next assigned. `drop` makes that immediate, which matters on the
     * target where the pool is small.
     *
     * Accepts the variable name as a string ("x" or "$x") because the argument
     * is evaluated normally; `drop($x)` would pass the *value*, not the name. */
    if (strcmp(name, "drop") == 0)
    {
        const char *vname = NULL;
        int idx;
        FLVal_Reset(out);
        if (argc != 1 || args[0].kind != FELISV_STR || args[0].str == NULL)
        {
            CMD_PrintErr(ctx->comX, "drop() needs a variable name string, e.g. drop(\"x\")\r\n");
            return -1;
        }
        vname = args[0].str->data;
        {
            char full[24];
            if (vname[0] == '$') snprintf(full, sizeof(full), "%s", vname);
            else snprintf(full, sizeof(full), "$%s", vname);
            /* drop("func") / drop("funcs") removes every user-defined
             * function. Useful because the function table is static and the
             * body buffers are large; a script that defines many helpers on
             * the fly can reclaim that table explicitly. */
            if (strcmp(full, "$func") == 0 || strcmp(full, "$funcs") == 0)
            {
                int n = (int)s_FuncCount;   /* every live slot counts */
                memset(s_Funcs, 0, sizeof(s_Funcs));
                s_FuncCount = 0;
                out->kind = FELISV_INT;
                out->i = (FELIS_INT_T)n;
                return 0;
            }
            idx = UserVarIndex(ctx, full);
            if (idx >= 0)
            {
                /* never drop the write-only streams or $?/$# */
                if (strcmp(full, "$?") == 0 || strcmp(full, "$#") == 0 ||
                    strcmp(full, "$stdio") == 0 || strcmp(full, "$stderr") == 0)
                {
                    out->kind = FELISV_INT;
                    out->i = 0;
                    return 0;
                }
                FLVal_Clear(&ctx->vars[idx].val);
                ctx->vars[idx].used = 0;
                ctx->vars[idx].hash = 0;
                out->kind = FELISV_INT;
                out->i = 1;
                return 0;
            }
        }
        /* not a variable: fall back to the function table so that
         * drop("f") also removes a user function by name. */
        {
            int k;
            for (k = 0; k < (int)s_FuncCount; k++)
            {
                if (strcmp(s_Funcs[k].name, vname) == 0 ||
                    (vname[0] == '$' && strcmp(s_Funcs[k].name, vname + 1) == 0))
                {
                    int m = k;
                    /* compact the table so later lookups stay correct */
                    for (; m + 1 < (int)s_FuncCount; m++)
                    {
                        s_Funcs[m] = s_Funcs[m + 1];
                    }
                    memset(&s_Funcs[m], 0, sizeof(s_Funcs[0]));
                    s_FuncCount--;
                    out->kind = FELISV_INT;
                    out->i = 1;
                    return 0;
                }
            }
        }
        out->kind = FELISV_INT;
        out->i = 0;
        return 0;
    }

    if (strcmp(name, "err") == 0)
    {
        FLVal_Reset(out);
        if (ctx->lastError.kind == FELISV_NIL || ctx->lastError.kind == FELISV_INT)
        {
            out->kind = FELISV_NIL;
        }
        else
        {
            FLVal_Copy(out, &ctx->lastError);
        }
        return 0;
    }

    for (i = 0; i < s_FuncCount; i++)
    {
        if (strcmp(s_Funcs[i].name, name) == 0) { fi = i; break; }
    }
    if (fi < 0)
    {
        CMD_PrintErr(ctx->comX, "unknown function: %s\r\n", name);
        return -1;
    }
    /* Depth guard. Hitting it is a run-time error the script can observe:
     * SetLastError() records it in $lastError so `if (err() != nil)` reacts,
     * instead of the call silently yielding 0 and the caller treating that as
     * a real result (a recursive factorial used to return 0 for n >= 9). */
    if (s_CallDepth >= FL_CALL_MAX)
    {
        CMD_PrintErr(ctx->comX, "error: call depth limit (%u) exceeded in %s\r\n",
                     (unsigned)FL_CALL_MAX, name);
        CallHandlerSetError(ctx, "call depth limit");
        return -1;
    }

    {
        FuncDef_T *fd = &s_Funcs[fi];
        /* Snapshot the whole table so the body is properly scoped: locals it
         * creates disappear, and globals it touches are restored. */
        VarSnapshot_T *snap = (VarSnapshot_T *)FELIS_MALLOC(sizeof(VarSnapshot_T));
        Compiler_T fc;
        FLVal_T ret;
        int rc;

        uint8_t gsave = ctx->globalCount;
        if (snap == NULL) { CallHandlerSetError(ctx, "out of memory"); return -1; }
        VarSnapshotTake(ctx, snap);

        for (i = 0; i < (int)fd->paramCount; i++)
        {
            int idx = UserVarEnsure(ctx, fd->params[i]);
            if (idx < 0)
            {
                break;
            }
            /* argc may be smaller than paramCount: missing args become nil */
            if (i < argc) FLVal_Copy(&ctx->vars[idx].val, &args[i]);
            else FLVal_Reset(&ctx->vars[idx].val);
            ctx->vars[idx].used = 1;
        }

        FLVal_Reset(&ret);
        s_CallDepth++;
        rc = Compile(fd->body, &fc);
        if (rc == 0)
        {
            rc = RunCode(ctx, &fc, &ret);
            }
        /* CompilerFree must run on BOTH paths: CompilerInit has already taken
         * a static slot (or pool memory) by the time Compile can fail, and
         * skipping the release leaked that slot. The leak showed up as the pool
         * peak climbing to ~31 KB after one failed call while live stayed at
         * 3 KB, so every later call failed too. */
        CompilerFree(&fc);
        s_CallDepth--;

        /* Keep the innermost error: an unwinding recursive call must not
     * overwrite the original cause with "function body failed". */
    if (rc != 0 && ctx->lastError.kind == FELISV_NIL)
    {
        CallHandlerSetError(ctx, "function body failed");
    }

        /* Restore LAST: the return value was copied out of `ret`, which is a
         * local FLVal_T and unaffected by the table rollback. */
        VarSnapshotRestore(ctx, snap);
        FELIS_FREE(snap);
        ctx->globalCount = gsave;

        if (rc != 0)
        {
            FLVal_Clear(&ret);
            return -1;
        }
        if (out != NULL) FLVal_Copy(out, &ret);
        FLVal_Clear(&ret);
        return 0;
    }
}

/**
 * @brief  timer 内置命令处理函数
 * @param  comX: 串口�?
 * @param  argc: 参数个数（含命令名）
 * @param  argv: 参数列表
 * @retval 0 成功；负数表示错�?
 * @note   子命令经 FL_TimerTick �?10ms 节拍驱动，须由外�?
 *         调度器周期调用�?
 */
static int CmdTimer(uint16_t comX, int argc, char **argv)
{
    int i;
    if (argc < 2) { CMD_PrintErr(comX, "usage: timer list|del <id>|clear\r\n"); return -1; }
    if (strcasecmp(argv[1], "list") == 0)
    {
        for (i = 0; i < FL_TIMER_COUNT; i++)
        {
            if (s_Timers[i].used)
                CMD_Printf(comX, "%d %s %u %u com%u\r\n", i,
                           s_Timers[i].periodic ? "every" : "after",
                           s_Timers[i].period, s_Timers[i].countdown,
                           (unsigned)s_Timers[i].comX);
        }
        return 0;
    }
    if (strcasecmp(argv[1], "clear") == 0)
    {
        FL_TimerClear();
        return 0;
    }
    if (strcasecmp(argv[1], "del") == 0 && argc >= 3)
    {
        int id = atoi(argv[2]);
        if (id >= 0 && id < FL_TIMER_COUNT && s_Timers[id].used)
        {
            memset(&s_Timers[id], 0, sizeof(s_Timers[id]));
            return 0;
        }
        CMD_PrintErr(comX, "bad timer id\r\n");
        return -1;
    }
    CMD_PrintErr(comX, "unknown timer op\r\n");
    return -1;
}

/* ------------------------------------------------------------------ */
/* public API                                                          */
/* ------------------------------------------------------------------ */

/**
 * @brief  初始化引擎并注册内置 echo/timer 命令
 * @param  �?
 * @retval �?
 * @note   清空各通道上下文与函数表后写入内置注册项；
 *         全局只需调用一次，内存分配器须先配置�?
 */
void FL_Init(void)
{
    int i;
    if (s_Inited) return;
    memset(s_Cmds, 0, sizeof(s_Cmds));
    memset(s_Ctx, 0, sizeof(s_Ctx));
    memset(s_Timers, 0, sizeof(s_Timers));
    memset(s_Funcs, 0, sizeof(s_Funcs));
    s_CmdCount = 0;
    s_FuncCount = 0;
    s_CallDepth = 0;
    s_ActiveCtx = NULL;
    for (i = 0; i < FL_COM_COUNT; i++)
    {
        s_Ctx[i].comX = (uint16_t)i;
        s_Ctx[i].lastError = FLVal_MakeNil();
        s_Ctx[i].propagate = 0;
    }
    Felis_SetVarReader(VarReader);
    Felis_SetCallHandler(CallHandler);
    Felis_SetFuncExists(FuncExists);
    Felis_SetErrorSink(ErrorSink);
    FL_RegisterCommand("echo", CmdEcho);
    FL_RegisterCommand("timer", CmdTimer);
    FL_RegisterCommand("gc", CmdGc);
    s_Inited = 1;
}

/**
 * @brief  注册可从脚本调用的点分名 C 函数�?
 * @param  table: {"名称", 函数} 表数�?
 * @param  count: 表项个数
 * @retval 0 成功；表满返�?-1
 */
int FL_RegisterCFuncs(const ShCFuncEntry_T *table, int count)
{
    return Felis_RegisterCFuncTable((const ShCFuncEntry_T *)table, count);
}

/**
 * @brief  注册（或替换）一条命�?
 * @param  name: 命令�?
 * @param  func: 处理函数
 * @retval 0 成功；命令表已满返回 -1
 * @note   匹配忽略大小写；同名重复注册时覆盖旧处理函数�?
 */
int FL_RegisterCommand(const char *name, ShCommandFunc_T func)
{
    int i;
    if (name == NULL || func == NULL) return -1;
    for (i = 0; i < s_CmdCount; i++)
    {
        if (strcasecmp(s_Cmds[i].name, name) == 0)
        {
            s_Cmds[i].func = func;
            return 0;
        }
    }
    if (s_CmdCount >= FL_CMD_MAX) return -1;
    s_Cmds[s_CmdCount].name = name;
    s_Cmds[s_CmdCount].func = func;
    s_CmdCount++;
    return 0;
}

/* System variables share one namespace with user variables. A value set by
 * the application is seeded into every channel's variable table so scripts on
 * any channel can read it. Scripts may still overwrite it like any variable. */
/**
 * @brief  确保变量名带 $ 前缀（没有则补上）
 * @param  dst: 输出缓冲
 * @param  cap: 缓冲容量
 * @param  name: 输入名字
 * @retval 无
 */
static void EnsureDollarName(char *dst, size_t cap, const char *name)
{
    if (name == NULL) { dst[0] = '\0'; return; }
    if (name[0] == '$') snprintf(dst, cap, "%s", name);
    else snprintf(dst, cap, "$%s", name);
}

/**
 * @brief  声明外部提供的（系统）变量及其类�?
 * @param  name: 变量名（可含或不含前缀 $�?
 * @param  type: 类型码：'i' 整数�?f' 浮点�?s' 字符串�?a' 数组�?
 *         'd' 字典�?e' 集合�?t' 元组�?n' nil
 * @retval 0 成功；声明表已满返回 -1
 */
int FL_DeclareVar(const char *name, char type)
{
    int i;
    char full[24];
    if (name == NULL || name[0] == '\0') return -1;
    EnsureDollarName(full, sizeof(full), name);
    for (i = 0; i < s_DeclCount; i++)
        if (strcmp(s_Decls[i].name, full) == 0) { s_Decls[i].type = type; return 0; }
    if (s_DeclCount >= FL_DECL_MAX) return -1;
    snprintf(s_Decls[s_DeclCount].name, 24, "%s", full);
    s_Decls[s_DeclCount].type = type;
    s_DeclCount++;
    return 0;
}

/**
 * @brief  向所有通道播撒系统变量�?
 * @param  name: 变量名（可含或不含前缀 $�?
 * @param  value: 任意 FLVal_T 值（可为集合类型�?
 * @retval �?
 * @note   各通道各持一份引用计数副本，值须为只读语义使用�?
 */
void FL_SetSystemValue(const char *name, const FLVal_T *value)
{
    char full[24];
    int ch;
    if (value == NULL) return;
    EnsureDollarName(full, sizeof(full), name);
    for (ch = 0; ch < FL_COM_COUNT; ch++)
    {
        int idx = UserVarEnsure(&s_Ctx[ch], full);
        if (idx >= 0) FLVal_Copy(&s_Ctx[ch].vars[idx].val, value);
    }
}

/**
 * @brief  向所有通道播撒整数型系统变量�?
 * @param  name: 变量名（可含或不含前缀 $�?
 * @param  value: 整数�?
 * @retval �?
 */
void FL_SetSystemInt(const char *name, int32_t value)
{
    FLVal_T v;
    FLVal_Reset(&v);
    v.kind = FELISV_INT;
    v.i = FELIS_INT_FROM_I32(value);
    FL_SetSystemValue(name, &v);
    FLVal_Clear(&v);
}

/* ---- static checker implementation ---- */
#define FL_CHECK_VARS 64

typedef struct
{
    char   vars[FL_CHECK_VARS][24];
    int    varCount;
    int    errors;
    uint16_t comX;
} CheckCtx_T;

/**
 * @brief  静态检查中登记局部变量（内部函数�?
 * @param  cc: 检查上下文
 * @param  name: 变量�?
 * @retval �?
 */
static void CkAddVar(CheckCtx_T *cc, const char *name)
{
    int i;
    if (name == NULL || name[0] != '$') return;
    for (i = 0; i < cc->varCount; i++)
        if (strcmp(cc->vars[i], name) == 0) return;
    if (cc->varCount >= FL_CHECK_VARS) return;
    snprintf(cc->vars[cc->varCount], 24, "%s", name);
    cc->varCount++;
}

/**
 * @brief  判断是否为内置变量（内部函数�?
 * @param  name: 变量名（不含前缀 $�?
 * @retval 是内置变量返回非 0
 */
static int CkIsBuiltinVar(const char *name)
{
    return strcmp(name, "$?") == 0 || strcmp(name, "$#") == 0 ||
           strcmp(name, "$stdio") == 0 || strcmp(name, "$stderr") == 0;
}

/**
 * @brief  判断变量是否已声明或登记（内部函数）
 * @param  cc: 检查上下文
 * @param  name: 变量�?
 * @retval 已知返回�?0
 */
static int CkVarKnown(CheckCtx_T *cc, const char *name)
{
    int i;
    if (CkIsBuiltinVar(name)) return 1;
    for (i = 0; i < cc->varCount; i++)
        if (strcmp(cc->vars[i], name) == 0) return 1;
    for (i = 0; i < s_DeclCount; i++)
    {
        char full[24];
        EnsureDollarName(full, sizeof(full), s_Decls[i].name);
        if (strcmp(full, name) == 0) return 1;
    }
    for (i = 0; i < FL_VAR_COUNT; i++)
    {
        if (s_Ctx[0].vars[i].used && s_Ctx[0].names[i][0] != '\0' &&
            strcmp(s_Ctx[0].names[i], name) == 0) return 1;
    }
    for (i = 0; i < s_FuncCount; i++)
    {
        int k;
        for (k = 0; k < s_Funcs[i].paramCount; k++)
            if (strcmp(s_Funcs[i].params[k], name) == 0) return 1;
    }
    return 0;
}

/**
 * @brief  静态检查变量回调（内部函数�?
 * @param  name: 变量�?
 * @param  ud: 检查上下文
 * @retval 0 放行；未知变量返�?-1 并输出诊�?
 */
static int CkOnVar(const char *name, void *ud)
{
    CheckCtx_T *cc = (CheckCtx_T *)ud;
    if (!CkVarKnown(cc, name))
    {
        CMD_PrintErr(cc->comX, "check: undefined variable %s\r\n", name);
        cc->errors++;
    }
    return 0;
}

/**
 * @brief  判断是否为内置函数（内部函数�?
 * @param  name: 函数�?
 * @retval 是内置函数返回非 0
 */
static int CkIsBuiltinFunc(const char *name)
{
    return strcmp(name, "int") == 0 || strcmp(name, "array") == 0 ||
           strcmp(name, "dict") == 0 || strcmp(name, "set") == 0 ||
           strcmp(name, "tuple") == 0 || strcmp(name, "err") == 0 ||
           strcmp(name, "drop") == 0;
}

/**
 * @brief  静态检查调用回调（内部函数�?
 * @param  name: 函数�?
 * @param  argc: 参数个数
 * @param  ud: 检查上下文
 * @retval 0 放行；未知函数返�?-1 并输出诊�?
 */
static int CkOnCall(const char *name, int argc, void *ud)
{
    CheckCtx_T *cc = (CheckCtx_T *)ud;
    int i;
    if (CkIsBuiltinFunc(name) || Felis_HasCFunc(name)) return 0;
    for (i = 0; i < s_FuncCount; i++)
    {
        if (strcmp(s_Funcs[i].name, name) == 0)
        {
            if (argc != s_Funcs[i].paramCount)
            {
                CMD_PrintErr(cc->comX,
                    "check: %s expects %d args, got %d\r\n",
                    name, s_Funcs[i].paramCount, argc);
                cc->errors++;
            }
            return 0;
        }
    }
    CMD_PrintErr(cc->comX, "check: undefined function %s\r\n", name);
    cc->errors++;
    return 0;
}

/**
 * @brief  静态检查中预先收集赋值左值（内部函数�?
 * @param  cc: 检查上下文
 * @param  lhs: 赋值左值文�?
 * @retval �?
 * @note   左值先登记再检查右值，避免自引用误报�?
 */
static void CkCollectLhs(CheckCtx_T *cc, const char *lhs)
{
    char base[24];
    int lb;
    const char *q;
    if (lhs == NULL) return;
    q = lhs;
    while (*q != '\0')
    {
        const char *s, *e;
        while (*q == ' ' || *q == '	') q++;
        if (*q == '\0') break;
        s = q;
        e = q;
        while (*e != '\0' && *e != ',') e++;
        if (*s == '$')
        {
            lb = (int)strcspn(s, "[");
            if (lb > (int)(e - s)) lb = (int)(e - s);
            while (lb > 0 && (s[lb - 1] == ' ' || s[lb - 1] == '	')) lb--;
            TrimCopy(s, lb, base, sizeof(base));
            CkAddVar(cc, base);
        }
        if (*e == ',') q = e + 1; else break;
    }
}

/**
 * @brief  静态检查一段语句文本（内部函数�?
 * @param  cc: 检查上下文
 * @param  text: 语句文本
 * @retval �?
 */
static void CkCheckText(CheckCtx_T *cc, const char *text)
{
    int rc;
    if (text == NULL || text[0] == '\0') return;
    rc = Felis_CheckExpr(text, CkOnVar, CkOnCall, cc);
    if (rc == -1)
    {
        CMD_PrintErr(cc->comX, "expression error: %s\r\n", text);
        cc->errors++;
    }
    /* rc == -2: unparseable by the pure expression grammar (e.g. command
     * substitution) - leave it to the runtime expander, do not flag. */
}

/**
 * @brief  静态检查文本内的插值与命令替换（内部函数）
 * @param  cc: 检查上下文
 * @param  text: 待检查文�?
 * @retval �?
 * @note   双引号插值内的表达式�?Felis_CheckExpr 复查�?
 */
static void CkCheckInterps(CheckCtx_T *cc, const char *text)
{
    const char *p = text;
    if (p == NULL) return;
    {
        const char *r = text;
        while (*r != '\0')
        {
            if (*r == '>')
            {
                const char *q = r + 1;
                if (*q == '>') q++;
                while (*q == ' ' || *q == '\t') q++;
                if (*q == '$')
                {
                    char v[24];
                    int n = 0;
                    while ((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') ||
                           (*q >= '0' && *q <= '9') || *q == '_' || *q == '$' || *q == '?')
                    {
                        if (n < 23) v[n++] = *q;
                        q++;
                    }
                    v[n] = '\0';
                    CkAddVar(cc, v);
                }
            }
            r++;
        }
    }
    while (*p != '\0')
    {
        if (*p == '{')
        {
            int rb = FindMatching(p, 0, '{', '}');
            if (rb < 0) break;
            {
                char expr[128];
                int len = rb - 1;
                if (len > 127) len = 127;
                memcpy(expr, p + 1, (size_t)len);
                expr[len] = '\0';
                CkCheckText(cc, expr);
            }
            p += rb + 1;
        }
        else p++;
    }
}

/**
 * @brief  对程序做静态分析而不执行
 * @param  program: 程序文本
 * @retval 发现的问题数�? 表示无问题）
 * @note   逐语句编译解析并复查变量与函数引用，
 *         诊断信息输出�?stderr�?
 */
int FL_Check(const char *program)
{
    CheckCtx_T cc;
    Compiler_T c;
    /* Snapshot on the heap, not the stack: FuncDef_T is ~480 bytes, so
     * FL_FUNC_MAX of them is ~7.7 KB - most of the 12 KB stack by itself. With
     * this array on the stack, FL_Check -> Compile -> RunCode -> CallHandler ->
     * Compile overflowed and every `$r := f(x)` failed on the target while
     * working on the host (where the stack is 8 MB). */
    FuncDef_T *funcSnap;
    int funcCountSnap;
    int i;
    if (program == NULL) return 0;
    memset(&cc, 0, sizeof(cc));
    cc.comX = s_ActiveCtx ? s_ActiveCtx->comX : 0;
    funcSnap = (FuncDef_T *)FELIS_MALLOC(sizeof(FuncDef_T) * FL_FUNC_MAX);
    if (funcSnap == NULL) return 0;   /* no memory: skip the check, not the program */
    funcCountSnap = s_FuncCount;
    memcpy(funcSnap, s_Funcs, sizeof(FuncDef_T) * FL_FUNC_MAX);

    if (Compile(program, &c) != 0)
    {
        CMD_PrintErr(cc.comX, "check: compile error\r\n");
        /* Compile already took a compiler slot (or pool memory) before it
         * failed, so it must be released here too. Skipping this leaked one
         * static slot per failed check, and since FL_Check runs before every
         * FL_Execute, two user function calls exhausted the slots and every
         * later call failed with "expression error". */
        CompilerFree(&c);
        memcpy(s_Funcs, funcSnap, sizeof(FuncDef_T) * FL_FUNC_MAX);
        s_FuncCount = funcCountSnap;
        FELIS_FREE(funcSnap);
        return 1;
    }

    /* first pass: collect assignment targets as known variables */
    for (i = 0; i < c.count; i++)
    {
        if (c.code[i].op == I_ASSIGN) CkCollectLhs(&cc, c.code[i].lhs);
    }
    /* second pass: check every expression-bearing instruction */
    for (i = 0; i < c.count; i++)
    {
        Inst_T *ins = &c.code[i];
        if (ins->op == I_ASSIGN)
        {
            CkCollectLhs(&cc, ins->lhs);
            CkCheckText(&cc, CInsText(&c, ins));
        }
        else if (ins->op == I_EVAL || ins->op == I_JZ || ins->op == I_RET ||
                 ins->op == I_GUARD)
        {
            CkCheckText(&cc, CInsText(&c, ins));
        }
        else if (ins->op == I_CMD || ins->op == I_TIMER)
        {
            CkCheckInterps(&cc, CInsText(&c, ins));
        }
    }

    if (cc.varCount > FL_VAR_COUNT)
    {
        CMD_PrintErr(cc.comX, "check: %d variables exceed budget of %d\r\n",
                     cc.varCount, FL_VAR_COUNT);
        cc.errors++;
    }
    CompilerFree(&c);
    FELIS_FREE(funcSnap);
    /* Do NOT roll the function table back here. Compile() above registered the
     * func definitions found in `program`, and those are meant to persist:
     * FL_Check runs before FL_Execute's own Compile, so rolling back would
     * drop the definitions the very next compile needs. Defining a function on
     * one command and calling it from a later one used to fail with
     * "undefined function".
     *
     * (The snapshot is still taken above and restored on the compile-error
     * path, where the table must not keep a half-parsed definition.) */
    return cc.errors;
}

/**
 * @brief  开关执行期静态检�?
 * @param  on: �?0 开启（默认开启）
 * @retval �?
 */
void FL_SetCheckEnabled(int on) { s_CheckEnabled = (on != 0); }

/**
 * @brief  获取指定通道上一条命令的状态（$?�?
 * @param  comX: 串口�?
 * @retval 状态�?
 */
int32_t FL_GetStatus(uint16_t comX)
{
    if (comX >= FL_COM_COUNT) return 0;
    return s_Ctx[comX].status;
}

/**
 * @brief  立即执行一段完整程�?
 * @param  comX: 串口�?
 * @param  program: 完整程序文本
 * @retval 0 成功；负数表示错�?
 * @note   执行前运行静态检查（开启时），不通过则拒绝执行�?
 */
int FL_Execute(uint16_t comX, const char *program)
{
    Compiler_T *c;
    int rc;
    if (comX >= FL_COM_COUNT) return -1;
    if (s_CheckEnabled && FL_Check(program) != 0) return -1;
    /* Take a compiler slot; the handle itself lives in the slot (see
     * CompilerStore_T), so a plain command never touches the pool. */
    c = CompilerAcquire();
    if (c == NULL)
    {
        /* Every slot is taken. That means a nested command tried to run while a
         * function call chain still holds its compilers - say so instead of
         * failing silently, because the symptom (no output at all) looks like a
         * crash. */
        CMD_PrintErr(comX, "no compiler slot free (%u in use)\r\n", (unsigned)FL_COMPILER_SLOTS);
        return -1;
    }
    if (Compile(program, c) != 0)
    {
        CompilerRelease(c);
        return -1;
    }
    rc = RunCode(&s_Ctx[comX], c, NULL);
    CompilerRelease(c);
    return rc;
}

/** Count block-brace delta on one input line (skip quotes). */
/**
 * @brief  统计一行文本中花括号的净增量（忽略引号内与转义字符）
 * @param  line 文本行
 * @retval 花括号净增量（开为正、闭为负）
 */
static int CountBraceDelta(const char *line)
{
    int d = 0;
    char quote = 0;
    const char *p = line;
    while (*p != '\0')
    {
        char c = *p;
        if (quote)
        {
            if (c == '\\' && p[1] != '\0') { p += 2; continue; }
            if (c == quote) quote = 0;
        }
        else
        {
            if (c == '"' || c == '\'') quote = c;
            else if (c == '{') d++;
            else if (c == '}') d--;
            else if (c == '#') break;
        }
        p++;
    }
    return d;
}

/**
 * @brief  送入一行输�?
 * @param  comX: 串口�?
 * @param  line: 命令行文�?
 * @retval 0 成功；负数表示错�?
 * @note   支持懒块收集：检测到大括号开块后缓存行，
 *         收到收尾大括号时整块编译执行；abort 中止收集�?
 */
int FL_Input(uint16_t comX, const char *line)
{
    Context_T *ctx;
    int delta;
    if (comX >= FL_COM_COUNT) return -1;
    ctx = &s_Ctx[comX];

    if (!ctx->collecting)
    {
        delta = CountBraceDelta(line);
        if (delta > 0)
        {
            ctx->collecting = 1;
            ctx->depth = delta;
            ctx->len = 0;
            ctx->lines = 0;
            CMD_Printf(comX, "...> ");
        }
        else
        {
            return FL_Execute(comX, line);
        }
    }
    else
    {
        if (strcmp(line, "abort") == 0)
        {
            ctx->collecting = 0;
            ctx->depth = 0;
            ctx->len = 0;
            ctx->status = -2;
            return 0;
        }
        delta = CountBraceDelta(line);
        ctx->depth += delta;
    }

    if (ctx->len + (int)strlen(line) + 1 < FL_BLOCK_BUF_SIZE &&
        ctx->lines < FL_BLOCK_MAX_LINES)
    {
        int n = snprintf(ctx->buf + ctx->len, (size_t)(FL_BLOCK_BUF_SIZE - ctx->len),
                         "%s\n", line);
        ctx->len += n;
        ctx->lines++;
    }
    else
    {
        CMD_PrintErr(comX, "block buffer overflow\r\n");
        ctx->collecting = 0;
        ctx->depth = 0;
        ctx->len = 0;
        return -1;
    }

    if (ctx->depth <= 0)
    {
        char program[FL_BLOCK_BUF_SIZE];
        int rc;
        memcpy(program, ctx->buf, (size_t)ctx->len);
        program[ctx->len] = '\0';
        ctx->collecting = 0;
        ctx->depth = 0;
        ctx->len = 0;
        /* after/every blocks register instead of executing immediately;
         * the compiler already turns them into I_TIMER, so normal flow is fine. */
        rc = FL_Execute(comX, program);
        return rc;
    }
    return 0;
}

/**
 * @brief  推进全部定时任务一�?10ms 节拍
 * @param  �?
 * @retval �?
 * @note   到期任务�?FL_Execute 在当前上下文执行�?
 *         周期任务自动重置倒计时，单次任务执行后移除�?
 */
void FL_TimerTick(void)
{
    int i;
    for (i = 0; i < FL_TIMER_COUNT; i++)
    {
        Timer_T *t = &s_Timers[i];
        if (!t->used) continue;
        if (t->countdown > 0) t->countdown--;
        if (t->countdown == 0)
        {
            FL_Execute(t->comX, t->src);
            if (t->periodic) t->countdown = t->period;
            else memset(t, 0, sizeof(*t));
        }
    }
}

/**
 * @brief  清除全部定时任务
 * @param  �?
 * @retval �?
 */
void FL_TimerClear(void)
{
    memset(s_Timers, 0, sizeof(s_Timers));
}
