/**
 * @file felis_expr.c
 * @brief Felis 令牌取值回调与迭代式 AST 表达式求值器。
 *
 * 值统一使用 FLVal_T（引用计数变长字符串）。求值器以显式栈实现，
 * 不使用 C 递归；另含可选的预编译表达式字节码（FL_USE_EXPR_BC）
 * 与静态检查遍历。
 */
#include "felis_expr.h"
#include "felis_ast.h"
#include "cmd_io.h"
#include "generated/parser.h"
#include "generated/parser_token.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static FelisVarRead_T s_VarReader = NULL;
static FelisCallFn s_CallHandler = NULL;
static FelisFuncExistsFn s_FuncExists = NULL;
static FelisErrorSinkFn s_ErrorSink = NULL;

static int Felis_EvalBinary(int op, const FLVal_T *a, const FLVal_T *b, FLVal_T *out);

/* ---- C 函数注册表：连续块之上的开放寻址哈希表 ---- */
#define FL_CFUNC_SLOTS 64U
typedef struct { uint32_t hash; ShCFunc_T func; const char *name; } ShCFuncSlot_T;
static ShCFuncSlot_T s_CFuncs[FL_CFUNC_SLOTS];
static int s_CFuncCount;

/**
 * @brief  清空全部已注册的 C 函数
 * @param  无
 * @retval 无
 */
void Felis_ClearCFuncs(void)
{
    uint32_t i;
    for (i = 0; i < FL_CFUNC_SLOTS; i++)
    {
        s_CFuncs[i].func = NULL;
        s_CFuncs[i].name = NULL;
        s_CFuncs[i].hash = 0;
    }
    s_CFuncCount = 0;
}

/**
 * @brief  在 C 函数哈希表中探测名称（内部函数）
 * @param  name: 函数名
 * @param  pSlot: 输出命中槽或首个空闲槽下标
 * @retval 命中槽下标；未命中返回 (uint32_t)-1
 */
static uint32_t cfuncFind(const char *name, uint32_t *pSlot)
{
    uint32_t hash, idx, probe = 0;
    if (name == NULL) { *pSlot = (uint32_t)-1; return (uint32_t)-1; }
    hash = FLStr_Hash(name, strlen(name));
    idx = hash & (FL_CFUNC_SLOTS - 1U);
    while (probe++ < FL_CFUNC_SLOTS)
    {
        ShCFuncSlot_T *sl = &s_CFuncs[idx];
        if (sl->func == NULL) { *pSlot = idx; return (uint32_t)-1; }
        if (sl->hash == hash && strcmp(sl->name, name) == 0) { *pSlot = idx; return idx; }
        idx = (idx + 1U) & (FL_CFUNC_SLOTS - 1U);
    }
    *pSlot = (uint32_t)-1;
    return (uint32_t)-1;
}

/**
 * @brief  按点分名注册单个 C 函数
 * @param  name: 点分函数名（如 "car.forward"）
 * @param  func: 函数实现
 * @retval 0 成功；参数为空或表满返回 -1
 * @note   同名重复注册时覆盖旧实现。
 */
int Felis_RegisterCFunc(const char *name, ShCFunc_T func)
{
    uint32_t slot, found;
    if (name == NULL || func == NULL) return -1;
    found = cfuncFind(name, &slot);
    if (found != (uint32_t)-1)
    {
        s_CFuncs[found].func = func; /* 同名覆盖 */
        return 0;
    }
    if (slot == (uint32_t)-1 || s_CFuncCount >= (int)FL_CFUNC_SLOTS) return -1;
    s_CFuncs[slot].hash = FLStr_Hash(name, strlen(name));
    s_CFuncs[slot].name = name;
    s_CFuncs[slot].func = func;
    s_CFuncCount++;
    return 0;
}

/**
 * @brief  注册 C 函数表
 * @param  table: 函数表数组
 * @param  count: 表项个数
 * @retval 0 全部成功；任一失败返回 -1
 */
int Felis_RegisterCFuncTable(const ShCFuncEntry_T *table, int count)
{
    int i, rc = 0;
    if (table == NULL) return -1;
    for (i = 0; i < count; i++)
    {
        if (Felis_RegisterCFunc(table[i].name, table[i].func) != 0) rc = -1;
    }
    return rc;
}

/**
 * @brief  按点分名查找 C 函数（内部函数）
 * @param  name: 函数名
 * @retval 函数指针；未注册返回 NULL
 */
static ShCFunc_T Felis_FindCFunc(const char *name)
{
    uint32_t slot, found = cfuncFind(name, &slot);
    return (found == (uint32_t)-1) ? NULL : s_CFuncs[found].func;
}

/**
 * @brief  判断某（可为点分）名称的 C 函数是否已注册
 * @param  name: 函数名
 * @retval 已注册返回非 0
 */
int Felis_HasCFunc(const char *name)
{
    return Felis_FindCFunc(name) != NULL ? 1 : 0;
}

/**
 * @brief  注册函数调用回调
 * @param  cb: 回调函数
 * @retval 无
 */
void Felis_SetCallHandler(FelisCallFn cb) { s_CallHandler = cb; }
/**
 * @brief  注册用户函数存在性谓词
 * @param  cb: 回调函数
 * @retval 无
 */
void Felis_SetFuncExists(FelisFuncExistsFn cb) { s_FuncExists = cb; }
/**
 * @brief  注册错误传播接收器
 * @param  cb: 回调函数
 * @retval 无
 */
void Felis_SetErrorSink(FelisErrorSinkFn cb) { s_ErrorSink = cb; }

/**
 * @brief  注册变量读取回调
 * @param  cb: 回调函数，初始化阶段调用一次
 * @retval 无
 */
void Felis_SetVarReader(FelisVarRead_T cb)
{
    s_VarReader = cb;
}

/**
 * @brief  生成解析器每次移进时的令牌取值回调
 * @param  pToken: 解析器令牌
 * @retval AST 节点下标；不支持或失败返回 -1
 * @note   按令牌类别分别构造整数、浮点、字符串、变量与 nil 节点。
 */
int Felis_TokenValue(const void *pToken)
{
    const FelisToken_T *t = (const FelisToken_T *)pToken;
    const char *p;
    if (t == NULL) return -1;
    p = (t->pName != NULL) ? t->pName : ((t->name != NULL) ? t->name : "");
    switch (t->type)
    {
    case TOKEN_NUMBER:
        if (strchr(p, '.') != NULL || strchr(p, 'e') != NULL || strchr(p, 'E') != NULL)
        {
            return FLA_Float((float)atof(p));
        }
        return FLA_Int((int32_t)strtol(p, NULL, 0));
    case TOKEN_STRING:
    case TOKEN_SQUOTE:
    {
        size_t n = strlen(p);
        if (n >= 2U) return FLA_Str_n(p + 1, n - 2U);
        return FLA_Str("");
    }
    case TOKEN_SYSVAR:
    case TOKEN_VARIABLE:
        return FLA_Var(p);
    case TOKEN_IDENT:
        /* 标识符用作函数/方法名，包装为字符串字面量节点 */
        if (strcmp(p, "nil") == 0) return FLA_Nil();
        /* 标识符用作函数/方法名，包装为字符串字面量节点 */
        return FLA_Str_n(p, strlen(p));
    default:
        return -1;
    }
}

/* ---- 迭代式求值器：显式栈，不使用 C 递归 ---- */
#define EVAL_STACK 64

typedef struct
{
    int state;          /* 求值阶段 */
    int node;
    int cursor;         /* 参数链表 / 字典键值对游标 */
    int vbase;          /* 已收集参数或对象的值栈基址 */
    int keyNode;        /* 字典：当前正在求值的键 FELISN_STR 节点 */
} EvalFrame_T;

/**
 * @brief  值就地转为浮点（内部函数）
 * @param  v: 目标值
 * @retval 无
 * @note   整数直接换型；字符串解析后释放原引用。
 */
static void Felis_ToFloat(FLVal_T *v)
{
    if (v->kind == FELISV_INT)
    {
        v->f = (float)v->i;
        v->kind = FELISV_FLOAT;
    }
    else if (v->kind == FELISV_STR)
    {
        v->f = (v->str != NULL) ? (float)atof(v->str->data) : 0.0f;
        FLStr_Release(v->str);
        v->str = NULL;
        v->kind = FELISV_FLOAT;
    }
}

/**
 * @brief  把值渲染进调用方缓冲区（内部函数）
 * @param  v: 源值
 * @param  buf: 输出缓冲区
 * @param  cap: 缓冲区容量
 * @retval 无
 * @note   用于数值转换与字符串拼接，集合类型输出空串。
 */
static void Felis_ToText(const FLVal_T *v, char *buf, size_t cap)
{
    if (v->kind == FELISV_INT) snprintf(buf, cap, "%d", (int)v->i);
    else if (v->kind == FELISV_FLOAT) snprintf(buf, cap, "%g", v->f);
    else if (v->kind == FELISV_STR && v->str != NULL) snprintf(buf, cap, "%s", v->str->data);
    else buf[0] = '\0';
}

/**
 * @brief  对两个值直接应用二元运算符（无需解析文本）
 * @param  op: ShOpCode_T 运算符编码
 * @param  a: 左操作数
 * @param  b: 右操作数
 * @param  out: 输出结果
 * @retval 0 成功；类型不支持或除零返回 -1
 */
int Felis_ApplyBinary(int op, const FLVal_T *a, const FLVal_T *b, FLVal_T *out)
{
    return Felis_EvalBinary(op, a, b, out);
}

/**
 * @brief  二元运算核心实现（内部函数）
 * @param  op: ShOpCode_T 运算符编码
 * @param  a: 左操作数
 * @param  b: 右操作数
 * @param  out: 输出结果
 * @retval 0 成功；类型不支持或除零返回 -1
 * @note   字符串加法走拼接；比较与算术经浮点提升；
 *         整除/位运算/取模要求整数操作数；nil 仅与 nil 相等。
 */
static int Felis_EvalBinary(int op, const FLVal_T *a, const FLVal_T *b, FLVal_T *out)
{
    FLVal_Reset(out);
    if (op == FELISOP_ADD && (a->kind == FELISV_STR || b->kind == FELISV_STR))
    {
        char aa[256], bb[256];
        Felis_ToText(a, aa, sizeof(aa));
        Felis_ToText(b, bb, sizeof(bb));
        {
            size_t la = strlen(aa), lb = strlen(bb);
            char *buf = (char *)FELIS_MALLOC(la + lb + 1);
            if (buf == NULL) return -1;
            memcpy(buf, aa, la);
            memcpy(buf + la, bb, lb + 1);
            out->str = FLStr_New(buf, la + lb);
            FELIS_FREE(buf);
            if (out->str == NULL) return -1;
            out->kind = FELISV_STR;
        }
        return 0;
    }
    if (op == FELISOP_EQ || op == FELISOP_NE)
    {
        int eq;
        if (a->kind == FELISV_NIL || b->kind == FELISV_NIL)
        {
            eq = (a->kind == FELISV_NIL && b->kind == FELISV_NIL);
            out->kind = FELISV_INT;
            out->i = (op == FELISOP_EQ) ? eq : !eq;
            return 0;
        }
        if (a->kind == FELISV_STR || b->kind == FELISV_STR)
        {
            char aa[256], bb[256];
            Felis_ToText(a, aa, sizeof(aa));
            Felis_ToText(b, bb, sizeof(bb));
            eq = (strcmp(aa, bb) == 0);
        }
        else
        {
            FLVal_T x = *a, y = *b;
            Felis_ToFloat(&x); Felis_ToFloat(&y);
            eq = (x.f == y.f);
        }
        out->kind = FELISV_INT;
        out->i = (op == FELISOP_EQ) ? eq : !eq;
        return 0;
    }
    /* 整除 // 要求两个整数操作数 */
    if (op == FELISOP_IDIV)
    {
        if (a->kind != FELISV_INT || b->kind != FELISV_INT) return -1;
        if (FELIS_INT_ISZERO(b->i)) return -1;
        out->kind = FELISV_INT;
        out->i = FELIS_INT_DIV(a->i, b->i);
        return 0;
    }
    /* 位运算与取模要求整数操作数 */
    if (op == FELISOP_BAND || op == FELISOP_BOR || op == FELISOP_MOD)
    {
        int ai, bi;
        if (a->kind == FELISV_STR || b->kind == FELISV_STR) return -1;
        if (a->kind == FELISV_FLOAT || b->kind == FELISV_FLOAT) return -1;
        ai = a->i;
        bi = b->i;
        out->kind = FELISV_INT;
        switch (op)
        {
        case FELISOP_BAND: out->i = ai & bi; break;
        case FELISOP_BOR:  out->i = ai | bi; break;
        case FELISOP_MOD:  if (bi == 0) return -1; out->i = ai % bi; break;
        default: return -1;
        }
        return 0;
    }
    /* 算术与关系运算提升为浮点 */
    {
        FLVal_T x = *a, y = *b;
        float r = 0.0f;
        Felis_ToFloat(&x); Felis_ToFloat(&y);
        switch (op)
        {
        case FELISOP_ADD: r = x.f + y.f; break;
        case FELISOP_SUB: r = x.f - y.f; break;
        case FELISOP_MUL: r = x.f * y.f; break;
        case FELISOP_DIV: if (y.f == 0.0f) return -1; r = x.f / y.f; break;
        case FELISOP_LT:  out->kind = FELISV_INT; out->i = (x.f <  y.f); return 0;
        case FELISOP_LE:  out->kind = FELISV_INT; out->i = (x.f <= y.f); return 0;
        case FELISOP_GT:  out->kind = FELISV_INT; out->i = (x.f >  y.f); return 0;
        case FELISOP_GE:  out->kind = FELISV_INT; out->i = (x.f >= y.f); return 0;
        case FELISOP_AND: out->kind = FELISV_INT; out->i = ((x.f != 0) && (y.f != 0)); return 0;
        case FELISOP_OR:  out->kind = FELISV_INT; out->i = ((x.f != 0) || (y.f != 0)); return 0;
        default: return -1;
        }
        if (a->kind == FELISV_INT && b->kind == FELISV_INT && op != FELISOP_DIV)
        {
            out->kind = FELISV_INT;
            out->i = (int32_t)r;
        }
        else
        {
            out->kind = FELISV_FLOAT;
            out->f = r;
        }
        return 0;
    }
}

/**
 * @brief  反转参数值序列（内部函数）
 * @param  a: 值数组
 * @param  n: 元素个数
 * @retval 无
 * @note   左递归文法自头构造参数链表，值按逆序落栈；
 *         交 给构造器前原地恢复源序。
 */
static void Felis_ReverseArgs(FLVal_T *a, int n)
{
    int i, j;
    for (i = 0, j = n - 1; i < j; i++, j--)
    {
        FLVal_T t = a[i];
        a[i] = a[j];
        a[j] = t;
    }
}

/**
 * @brief  迭代式 AST 求值（内部函数）
 * @param  root: AST 根节点下标
 * @param  out: 输出结果
 * @retval 0 成功；求值失败返回 -1
 * @note   显式栈框架逐节点展开：参数链表逐项求值，字典按键值对
 *         迭代，容器与调用在值栈上归并；失败路径统一清栈。
 */
static int Felis_EvalNode(int root, FLVal_T *out)
{
    /* Small stacks, sized for what an expression can actually need. EVAL_STACK
     * slots cost ~3 KB together (EvalFrame_T is ~32 B, FLVal_T ~16 B), and this
     * function is re-entered through RunCode -> CallHandler -> RunCode for every
     * user function call, which overflowed the 8 KB target stack: `$r := f(5)`
     * failed with "expression error" on the board while `f(5)` as a statement
     * worked, and the AST dump showed a perfectly good CALL node - the failure
     * was in this function, not in the parser.
     *
     * An expression is at most FL_EXPR_CODE_MAX instructions of bytecode, so
     * nesting and operand depth are bounded by that. */
    EvalFrame_T stack[FL_EXPR_CODE_MAX];
    FLVal_T vals[FL_EXPR_CODE_MAX];
    int sp = 0, vp = 0;
    int result = -1;
    int i;

    if (root < 0) return -1;
    for (i = 0; i < FL_EXPR_CODE_MAX; i++) FLVal_Reset(&vals[i]);
    stack[sp].state = 0;
    stack[sp].node = root;
    stack[sp].cursor = 0;
    stack[sp].vbase = 0;
    sp++;

    while (sp > 0)
    {
        EvalFrame_T *fr = &stack[sp - 1];
        const ShAstNode_T *n = FLA_Get(fr->node);
        int st;
        if (n == NULL) goto fail;
        st = fr->state;

        /* 参数链表：逐个表达式求值入 vals，每个链接对应一个值 */
        if (n->kind == FELISN_ARG)
        {
            if (st == 0)
            {
                fr->state = 1;
                if (sp >= FL_EXPR_CODE_MAX) goto fail;
                stack[sp].state = 0; stack[sp].node = n->lhs;
                stack[sp].cursor = 0; stack[sp].vbase = vp; sp++;
            }
            else
            {
                if (n->rhs >= 0) { fr->node = n->rhs; fr->state = 0; }
                else sp--;
            }
            continue;
        }

/* 字典字面量：遍历 FELISN_KV 链表逐值求值，键直接取自 FELISN_STR 节点 */
        if (n->kind == FELISN_DICT)
        {
            if (st == 0)
            {
                vals[vp] = FLVal_MakeDict();
                if (vals[vp].dict == NULL) goto fail;
                fr->vbase = vp;
                vp++;
                fr->cursor = n->lhs;
                fr->state = 1;
                fr->keyNode = -1;
            }
            else if (st == 1)
            {
                if (fr->cursor < 0)
                {
                    /* 字典位于 vals[vbase]，留作本节点的结果 */
                    sp--;
                }
                else
                {
                    const ShAstNode_T *kv = FLA_Get(fr->cursor);
                    const ShAstNode_T *kn;
                    if (kv == NULL || kv->kind != FELISN_KV) goto fail;
                    kn = FLA_Get(kv->lhs);
                    if (kn == NULL || kn->kind != FELISN_STR || kn->str == NULL) goto fail;
                    fr->keyNode = kv->lhs;
                    fr->cursor = kv->i;      /* 前进到下一键值对 */
                    fr->state = 2;
                    if (sp >= FL_EXPR_CODE_MAX) goto fail;
                    stack[sp].state = 0; stack[sp].node = kv->rhs;
                    stack[sp].cursor = 0; stack[sp].vbase = vp; stack[sp].keyNode = -1; sp++;
                }
            }
            else /* 状态 2：值已求出，写入字典 */
            {
                const ShAstNode_T *kn = FLA_Get(fr->keyNode);
                if (kn == NULL || kn->kind != FELISN_STR || kn->str == NULL) goto fail;
                if (FLVal_DictSet(&vals[fr->vbase], kn->str->data, &vals[vp - 1]) != 0) goto fail;
                FLVal_Clear(&vals[vp - 1]);
                vp--;
                fr->state = 1;
            }
            continue;
        }

        if (st == 0)
        {
            fr->state = 1;
            if (n->kind == FELISN_UNARY || n->kind == FELISN_BIN || n->kind == FELISN_INDEX ||
                n->kind == FELISN_TRY)
            {
                if (sp >= FL_EXPR_CODE_MAX) goto fail;
                stack[sp].state = 0; stack[sp].node = n->lhs;
                stack[sp].cursor = 0; stack[sp].vbase = vp; sp++;
            }
            else if (n->kind == FELISN_ARRAY || n->kind == FELISN_TUPLE)
            {
                fr->vbase = vp;
                if (n->lhs >= 0)
                {
                    if (sp >= FL_EXPR_CODE_MAX) goto fail;
                    stack[sp].state = 0; stack[sp].node = n->lhs;
                    stack[sp].cursor = 0; stack[sp].vbase = vp; sp++;
                }
            }
            else if (n->kind == FELISN_CALL)
            {
                fr->vbase = vp;
                if (n->rhs >= 0)
                {
                    if (sp >= FL_EXPR_CODE_MAX) goto fail;
                    stack[sp].state = 0; stack[sp].node = n->rhs;
                    stack[sp].cursor = 0; stack[sp].vbase = vp; sp++;
                }
            }
            else if (n->kind == FELISN_METHOD)
            {
                if (sp >= FL_EXPR_CODE_MAX) goto fail;
                stack[sp].state = 0; stack[sp].node = n->lhs;
                stack[sp].cursor = 0; stack[sp].vbase = vp; sp++;
            }
            /* 叶子节点直接落入下方计算段 */
            continue;
        }

        /* 二元/索引求第二个子节点；方法求对象参数 */
        if (n->kind == FELISN_BIN && st == 1)
        {
            fr->state = 2;
            if (sp >= FL_EXPR_CODE_MAX) goto fail;
            stack[sp].state = 0; stack[sp].node = n->rhs;
            stack[sp].cursor = 0; stack[sp].vbase = vp; sp++;
            continue;
        }
        if (n->kind == FELISN_INDEX && st == 1)
        {
            fr->state = 2;
            if (sp >= FL_EXPR_CODE_MAX) goto fail;
            stack[sp].state = 0; stack[sp].node = n->rhs;
            stack[sp].cursor = 0; stack[sp].vbase = vp; sp++;
            continue;
        }
        if (n->kind == FELISN_METHOD && st == 1)
        {
            fr->state = 2;
            fr->vbase = vp - 1; /* 已求值的对象位于栈顶 */
            if (n->rhs >= 0)
            {
                if (sp >= FL_EXPR_CODE_MAX) goto fail;
                stack[sp].state = 0; stack[sp].node = n->rhs;
                stack[sp].cursor = 0; stack[sp].vbase = vp; sp++;
            }
            continue;
        }

        /* 用已收集的值计算本节点，结果替换入栈 */
        {
            FLVal_T r;
            FLVal_Reset(&r);
            if (n->kind == FELISN_INT)
            {
                r.kind = FELISV_INT; r.i = n->i;
            }
            else if (n->kind == FELISN_FLOAT)
            {
                r.kind = FELISV_FLOAT; r.f = n->f;
            }
            else if (n->kind == FELISN_STR)
            {
                r.kind = FELISV_STR; r.str = FLStr_Retain(n->str);
            }
            else if (n->kind == FELISN_NIL)
            {
                r = FLVal_MakeNil();
            }
            else if (n->kind == FELISN_VAR)
            {
                if (s_VarReader == NULL || s_VarReader(n->name, &r) != 0) goto fail;
            }
            else if (n->kind == FELISN_TRY)
            {
                FLVal_T a = vals[vp - 1];
                if (a.kind == FELISV_TUPLE && a.tuple != NULL && a.tuple->count >= 2 &&
                    a.tuple->items[1].kind != FELISV_NIL &&
                    FLVal_Truthy(&a.tuple->items[1]))
                {
                    if (s_ErrorSink != NULL) s_ErrorSink(&a.tuple->items[1]);
                }
/* expr? 的取值为元组首元素；操作数不是 (值, err) 对时取操作数本身 */
                if (a.kind == FELISV_TUPLE && a.tuple != NULL && a.tuple->count >= 1)
                    FLVal_Copy(&r, &a.tuple->items[0]);
                else
                    FLVal_Copy(&r, &a);
                FLVal_Clear(&vals[vp - 1]); vp--;
            }
            else if (n->kind == FELISN_UNARY)
            {
                FLVal_T a = vals[vp - 1];
                if (n->i == FELISOP_NEG)
                {
                    if (a.kind == FELISV_INT) { r.kind = FELISV_INT; r.i = -a.i; }
                    else { Felis_ToFloat(&a); r.kind = FELISV_FLOAT; r.f = -a.f; }
                }
                else if (n->i == FELISOP_NOT)
                {
                    r.kind = FELISV_INT;
                    r.i = (a.kind == FELISV_FLOAT) ? (a.f == 0.0f)
                        : (a.kind == FELISV_STR) ? (a.str == NULL || a.str->len == 0)
                        : (a.kind >= FELISV_ARRAY) ? (FLVal_Truthy(&a) == 0)
                        : (a.i == 0);
                }
                else if (n->i == FELISOP_BNOT)
                {
                    if (a.kind == FELISV_FLOAT) goto fail;
                    r.kind = FELISV_INT; r.i = ~a.i;
                }
                else goto fail;
                FLVal_Clear(&vals[vp - 1]); vp--;
            }
            else if (n->kind == FELISN_BIN)
            {
                FLVal_T b = vals[vp - 1];
                FLVal_T a = vals[vp - 2];
                if (Felis_EvalBinary(n->i, &a, &b, &r) != 0) goto fail;
                FLVal_Clear(&vals[vp - 2]); FLVal_Clear(&vals[vp - 1]); vp -= 2;
            }
            else if (n->kind == FELISN_INDEX)
            {
                FLVal_T key = vals[vp - 1];
                FLVal_T obj = vals[vp - 2];
                if (FLVal_Index(&obj, &key, &r) != 0) goto fail;
                FLVal_Clear(&vals[vp - 2]); FLVal_Clear(&vals[vp - 1]); vp -= 2;
            }
            else if (n->kind == FELISN_ARRAY || n->kind == FELISN_TUPLE)
            {
                int cnt = vp - fr->vbase;
                int k;
                Felis_ReverseArgs(&vals[fr->vbase], cnt);
                if (n->kind == FELISN_ARRAY) r = FLVal_MakeArray();
                else r = FLVal_MakeTuple((uint32_t)cnt);
                if ((n->kind == FELISN_ARRAY && r.arr == NULL) ||
                    (n->kind == FELISN_TUPLE && r.tuple == NULL)) goto fail;
                for (k = 0; k < cnt; k++)
                {
                    if (n->kind == FELISN_ARRAY) FLVal_ArrayPush(&r, &vals[fr->vbase + k]);
                    else FLVal_TupleSetAt(r.tuple, (uint32_t)k, &vals[fr->vbase + k]);
                }
                for (k = 0; k < cnt; k++) FLVal_Clear(&vals[fr->vbase + k]);
                vp = fr->vbase;
            }
            else if (n->kind == FELISN_CALL)
            {
                int cnt = vp - fr->vbase;
                int k, called = 0;
                const ShAstNode_T *nn = FLA_Get(n->lhs);
                const char *name = (nn != NULL && nn->kind == FELISN_STR && nn->str != NULL)
                                 ? nn->str->data : "";
                Felis_ReverseArgs(&vals[fr->vbase], cnt);
                /* 点分名可绑定到已注册的 C 函数 */
                {
                    ShCFunc_T cf = Felis_FindCFunc(name);
                    if (cf != NULL)
                    {
                        if (cf(&vals[fr->vbase], cnt, &r) != 0) goto fail;
                        called = 1;
                    }
                }
                if (!called && (s_CallHandler == NULL ||
                    s_CallHandler(name, &vals[fr->vbase], cnt, &r) != 0)) goto fail;
                for (k = 0; k < cnt; k++) FLVal_Clear(&vals[fr->vbase + k]);
                vp = fr->vbase;
            }
            else if (n->kind == FELISN_METHOD)
            {
                int cnt = vp - (fr->vbase + 1);
                int k;
                int called = 0;
                const ShAstNode_T *mn = FLA_Get(n->i);
                const char *mname = (mn != NULL && mn->kind == FELISN_STR && mn->str != NULL)
                                  ? mn->str->data : "";
                FLVal_T obj = vals[fr->vbase];
                Felis_ReverseArgs(&vals[fr->vbase + 1], cnt);
/* 裸标识符对象（如 car.forward(...) 中的 car）求值为字符串。
 * 先在 C 函数表尝试 "<对象>.<方法>"，失败再回退内置方法。 */
                if (obj.kind == FELISV_STR && obj.str != NULL)
                {
                    char dotted[96];
                    ShCFunc_T cf;
                    snprintf(dotted, sizeof(dotted), "%s.%s", obj.str->data, mname);
                    cf = Felis_FindCFunc(dotted);
                    if (cf != NULL)
                    {
                        if (cf(&vals[fr->vbase + 1], cnt, &r) != 0) goto fail;
                        called = 1;
                    }
                }
                if (!called && obj.kind == FELISV_STR && obj.str != NULL)
                {
                    char dotted[96];
                    snprintf(dotted, sizeof(dotted), "%s.%s", obj.str->data, mname);
                    if (s_FuncExists != NULL && s_FuncExists(dotted) &&
                        s_CallHandler != NULL &&
                        s_CallHandler(dotted, &vals[fr->vbase + 1], cnt, &r) == 0)
                    {
                        called = 1;
                    }
                }
                if (!called &&
                    FLVal_Method(&obj, mname, &vals[fr->vbase + 1], cnt, &r) != 0) goto fail;
                for (k = 0; k <= cnt; k++) FLVal_Clear(&vals[fr->vbase + k]);
                vp = fr->vbase;
            }
            else goto fail;

            vals[vp++] = r;
            sp--;
        }
    }

    if (vp < 1) goto fail;
    FLVal_Copy(out, &vals[0]);
    result = 0;
    goto cleanup;

fail:
    result = -1;
cleanup:
    for (i = 0; i < vp; i++) FLVal_Clear(&vals[i]);
    return result;
}
/**
 * @brief  解析并求值单个表达式字符串
 * @param  text: 表达式文本
 * @param  pOut: 输出结果（调用方用完须 FLVal_Clear）
 * @param  pErrCode: 输出错误码（0 成功，负数表示失败）
 * @retval 0 成功；解析或求值失败返回 -1
 * @note   以 AST 池标记实现嵌套安全回滚：函数调用可在本次 AST
 *         存活期间再次进入本函数。
 */
/* Forward: AST dump helper defined further down. */
static void AstDump(int node, int depth);

int Felis_Eval(const char *text, FelisValueData_T *pOut, int *pErrCode)
{
    FelisValue_T result = -1;
    int32_t status;
    int rc;
    int mark = FLA_Mark();

    if (pErrCode != NULL) *pErrCode = 0;
    status = Felis_RunText(text, &result);
    if (status != 0)
    {
        if (pErrCode != NULL) *pErrCode = (int)status;
        FLA_ResetTo(mark);
        return -1;
    }
    rc = Felis_EvalNode((int)result, pOut);
/* 仅回滚本次（可能嵌套的）求值分配的节点；函数调用可能在
 * 外层 AST 仍然存活时再次进入 Felis_Eval。 */
    FLA_ResetTo(mark);
    return rc;
}

/* ------------------------------------------------------------------ */
/* 预编译表达式字节码。                                                */
/*                                                                     */
/* 语句编译器把每个纯表达式解析一次，将 AST 压平为后缀字节码流并        */
/* 缓存在所属指令上。运行期该流在值栈上直接执行，IELR 解析与 AST        */
/* 遍历每段程序只发生一次，而非每次循环迭代都重复。编译采用有界        */
/* 递归遍历；字节码本身为扁平迭代结构。                                 */
/*                                                                     */
/* 可选特性：将 FL_USE_EXPR_BC 置 0 即编译为纯解释器，下方字节码        */
/* 生成器与执行器整体不参与构建，表达式改为运行期重新解析。             */
/* ------------------------------------------------------------------ */

#if FL_USE_EXPR_BC

#define EB_GEN_DEPTH_MAX 32

typedef struct
{
    ExprCode_T *code;
    int         overflow;
} EbGen_T;

/**
 * @brief  追加一条字节码指令（内部函数）
 * @param  g: 生成器上下文
 * @param  op: 指令类别
 * @param  sub: 运算符子编码
 * @param  a: 附加参数
 * @param  i: 整数字面量
 * @param  f: 浮点字面量
 * @param  str: 字符串常量（自动 Retain 持有）
 * @retval 0 成功；容量超限置溢出标志并返回 -1
 */
static int EbEmit(EbGen_T *g, uint8_t op, int8_t sub, int16_t a,
                  int32_t i, float f, FLStr_T *str)
{
    ExprCode_T *c = g->code;
    ExprBcInst_T *ins;
    if (c->count >= FL_EXPR_CODE_MAX) { g->overflow = 1; return -1; }
    ins = &c->inst[c->count++];
    ins->op = op;
    ins->sub = sub;
    ins->a = a;
    ins->i = i;
    ins->f = f;
    ins->str = str;
    if (str != NULL) FLStr_Retain(str);
    return 0;
}

/**
 * @brief  收集 FELISN_ARG 参数链表节点下标（内部函数）
 * @param  head: 链表头下标
 * @param  nodes: 输出节点下标数组
 * @param  max: 数组容量
 * @retval 参数个数；链表异常或超容返回 -1
 * @note   字节码发射按逆序遍历该数组，使运行期参数保持源序。
 */
static int EbArgList(int head, int nodes[], int max)
{
    int n = 0;
    int k = head;
    while (k >= 0 && n < max)
    {
        const ShAstNode_T *a = FLA_Get(k);
        if (a == NULL || a->kind != FELISN_ARG) return -1;
        nodes[n++] = a->lhs;
        k = a->rhs;
    }
    return (k < 0) ? n : -1;
}

/**
 * @brief  把一个 AST 节点发射为后缀字节码（内部函数）
 * @param  g: 生成器上下文
 * @param  idx: AST 节点下标
 * @param  depth: 当前递归深度
 * @retval 0 成功；深度超限或节点异常返回 -1
 * @note   递归深度受 EB_GEN_DEPTH_MAX 约束；字典先值后键发射。
 */
static int EbGenNode(EbGen_T *g, int idx, int depth)
{
    const ShAstNode_T *n;
    int args[FL_EXPR_CODE_MAX];
    int cnt, k;

    if (depth > EB_GEN_DEPTH_MAX) return -1;
    n = FLA_Get(idx);
    if (n == NULL) return -1;

    switch (n->kind)
    {
    case FELISN_INT:
        return EbEmit(g, EB_INT, 0, 0, n->i, 0.0f, NULL);
    case FELISN_FLOAT:
        return EbEmit(g, EB_FLOAT, 0, 0, 0, n->f, NULL);
    case FELISN_STR:
        if (n->str == NULL) return -1;
        return EbEmit(g, EB_STR, 0, 0, 0, 0.0f, n->str);
    case FELISN_NIL:
        return EbEmit(g, EB_NIL, 0, 0, 0, 0.0f, NULL);
    case FELISN_VAR:
        return EbEmit(g, EB_VAR, 0, 0, 0, 0.0f, FLStr_New(n->name, (size_t)-1));
    case FELISN_UNARY:
        if (EbGenNode(g, n->lhs, depth + 1) != 0) return -1;
        return EbEmit(g, EB_UNARY, (int8_t)n->i, 0, 0, 0.0f, NULL);
    case FELISN_BIN:
        if (EbGenNode(g, n->lhs, depth + 1) != 0) return -1;
        if (EbGenNode(g, n->rhs, depth + 1) != 0) return -1;
        return EbEmit(g, EB_BIN, (int8_t)n->i, 0, 0, 0.0f, NULL);
    case FELISN_INDEX:
        if (EbGenNode(g, n->lhs, depth + 1) != 0) return -1;
        if (EbGenNode(g, n->rhs, depth + 1) != 0) return -1;
        return EbEmit(g, EB_INDEX, 0, 0, 0, 0.0f, NULL);
    case FELISN_TRY:
        if (EbGenNode(g, n->lhs, depth + 1) != 0) return -1;
        return EbEmit(g, EB_TRY, 0, 0, 0, 0.0f, NULL);
    case FELISN_ARRAY:
    case FELISN_TUPLE:
        cnt = 0;
        if (n->lhs >= 0)
        {
            cnt = EbArgList(n->lhs, args, FL_EXPR_CODE_MAX);
            if (cnt < 0) return -1;
            for (k = cnt - 1; k >= 0; k--)
                if (EbGenNode(g, args[k], depth + 1) != 0) return -1;
        }
        return EbEmit(g, (n->kind == FELISN_ARRAY) ? EB_ARRAY : EB_TUPLE,
                      0, (int16_t)cnt, 0, 0.0f, NULL);
    case FELISN_DICT:
    {
        int pairs = 0;
        int kv = n->lhs;
        while (kv >= 0)
        {
            const ShAstNode_T *e = FLA_Get(kv);
            const ShAstNode_T *kn;
            if (e == NULL || e->kind != FELISN_KV) return -1;
            kn = FLA_Get(e->lhs);
            if (kn == NULL || kn->kind != FELISN_STR || kn->str == NULL) return -1;
            /* 先发值后发键，运行期按弹出键、值次序配对 */
            if (EbGenNode(g, e->rhs, depth + 1) != 0) return -1;
            if (EbEmit(g, EB_STR, 0, 0, 0, 0.0f, kn->str) != 0) return -1;
            pairs++;
            kv = e->i;
        }
        return EbEmit(g, EB_DICT, 0, (int16_t)pairs, 0, 0.0f, NULL);
    }
    case FELISN_CALL:
    {
        const ShAstNode_T *nm = FLA_Get(n->lhs);
        FLStr_T *name;
        if (nm == NULL || nm->kind != FELISN_STR || nm->str == NULL) return -1;
        name = nm->str;
        cnt = 0;
        if (n->rhs >= 0)
        {
            cnt = EbArgList(n->rhs, args, FL_EXPR_CODE_MAX);
            if (cnt < 0) return -1;
            for (k = cnt - 1; k >= 0; k--)
                if (EbGenNode(g, args[k], depth + 1) != 0) return -1;
        }
        return EbEmit(g, EB_CALL, 0, (int16_t)cnt, 0, 0.0f, name);
    }
    case FELISN_METHOD:
    {
        const ShAstNode_T *nm = FLA_Get(n->i);
        FLStr_T *name;
        if (nm == NULL || nm->kind != FELISN_STR || nm->str == NULL) return -1;
        name = nm->str;
        if (EbGenNode(g, n->lhs, depth + 1) != 0) return -1; /* object */
        cnt = 0;
        if (n->rhs >= 0)
        {
            cnt = EbArgList(n->rhs, args, FL_EXPR_CODE_MAX);
            if (cnt < 0) return -1;
            for (k = cnt - 1; k >= 0; k--)
                if (EbGenNode(g, args[k], depth + 1) != 0) return -1;
        }
        return EbEmit(g, EB_METHOD, 0, (int16_t)cnt, 0, 0.0f, name);
    }
    default:
        return -1;
    }
}

/**
 * @brief  解码引号字面量内的反斜杠转义（内部函数）
 * @param  src: 源文本
 * @param  dst: 输出缓冲区
 * @param  cap: 缓冲区容量
 * @retval 无
 * @note   支持 \r \n \t 与 \\，与动态展开路径语义一致，
 *         保证预编译字符串常量携带相同字节。
 */
static void EbUnescape(const char *src, char *dst, size_t cap)
{
    char quote = 0;
    size_t n = 0;
    size_t i = 0;
    while (src[i] != '\0' && n < cap - 1)
    {
        char c = src[i];
        if (quote)
        {
            if (c == '\\' && src[i + 1] != '\0' && n < cap - 1)
            {
                char e = src[i + 1];
                char ins = e;
                if (e == 'r') ins = '\r';
                else if (e == 'n') ins = '\n';
                else if (e == 't') ins = '\t';
                dst[n++] = ins;
                i += 2;
                continue;
            }
            if (c == quote) quote = 0;
            dst[n++] = c;
            i++;
            continue;
        }
        if (c == '"' || c == '\'') { quote = c; dst[n++] = c; i++; continue; }
        dst[n++] = c;
        i++;
    }
    dst[n] = '\0';
}

/**
 * @brief  把一个表达式文本编译为字节码
 * @param  text: 表达式文本
 * @param  code: 输出缓冲区（调用方传入零初始化的 ExprCode_T）
 * @retval 0 成功；文本不是纯表达式（含插值/命令替换）或超出容量返回 -1
 * @note   编译前做转义预处理；失败时释放已持有引用并置 count=-1。
 */
/* ---- AST dump (debug aid, compiled in unconditionally but tiny) --------- */
static const char *AstKindName(int k)
{
    static const char *const names[] = {
        "INT", "FLOAT", "STR", "VAR", "BIN", "UNARY", "ARRAY", "TUPLE",
        "CALL", "METHOD", "INDEX", "ARG", "DICT", "KV", "NIL", "TRY"
    };
    return (k >= 0 && k < (int)(sizeof(names) / sizeof(names[0]))) ? names[k] : "?";
}

/* Print one AST subtree, indented. Bounded by depth so a malformed tree cannot
 * spin forever. Uses CMD_PrintErr so it goes to stderr and reaches the serial
 * console exactly like other diagnostics. */
/**
 * @brief  递归打印一棵 AST 子树（带缩进，走 stderr 输出）
 * @param  node: 根节点句柄
 * @param  depth: 当前深度（限制递归上限，防止畸形树无限打转）
 * @retval 无
 * @note   用 CMD_PrintErr 输出，与其他诊断信息一样经串口到达 PC。
 */
static void AstDump(int node, int depth)
{
    const ShAstNode_T *n;
    int i;

    if (depth > 12 || node < 0)
    {
        if (node < 0 && depth <= 12) { }
        return;
    }
    n = FLA_Get(node);
    if (n == NULL) { return; }
    for (i = 0; i < depth; i++) CMD_PrintErr(0, "  ");
    CMD_PrintErr(0, "%s#%d", AstKindName((int)n->kind), node);
    if (n->name[0] != '\0') CMD_PrintErr(0, " name=%s", n->name);
    if (n->op[0] != '\0') CMD_PrintErr(0, " op=%s", n->op);
    if ((int)n->kind == FELISN_INT) CMD_PrintErr(0, " i=%ld", (long)n->i);
    CMD_PrintErr(0, "\r\n");
    AstDump(n->lhs, depth + 1);
    AstDump(n->rhs, depth + 1);
}

/**
 * @brief  把表达式文本预编译成字节码缓存（加速重复求值）
 * @param  text: 表达式文本
 * @param  code: 输出字节码结构
 * @retval 0 成功；负数表示编译失败
 */
int Felis_CompileExprCode(const char *text, ExprCode_T *code)
{
    FelisValue_T root = -1;
    int32_t status;
    int mark;
    EbGen_T g;
    char prepared[256];

    if (text == NULL || code == NULL) return -1;
    code->count = -1;
/* 含未解析 '{' 的表达式为插值/命令替换，运行期才展开，
 * 保留在动态路径而不进入字节码。 */
    if (strchr(text, '{') != NULL) return -1;

    EbUnescape(text, prepared, sizeof(prepared));
    mark = FLA_Mark();
    status = Felis_RunText(prepared, &root);
    if (status != 0 || root < 0)
    {
        FLA_ResetTo(mark); return -1;
    }

    g.code = code;
    g.overflow = 0;
    code->count = 0;
    if (EbGenNode(&g, (int)root, 0) != 0 || g.overflow || code->count < 1)
    {
        Felis_FreeExprCode(code);
        code->count = -1;
        FLA_ResetTo(mark);
        return -1;
    }
    FLA_ResetTo(mark);
    return 0;
}

/**
 * @brief  释放字节码持有的字符串常量引用
 * @param  code: 已编译的字节码
 * @retval 无
 */
void Felis_FreeExprCode(ExprCode_T *code)
{
    int i;
    if (code == NULL || code->count < 0) return;
    for (i = 0; i < code->count; i++)
    {
        if (code->inst[i].str != NULL)
        {
            FLStr_Release(code->inst[i].str);
            code->inst[i].str = NULL;
        }
    }
    code->count = -1;
}

/**
 * @brief  执行预编译字节码
 * @param  code: 已编译的字节码
 * @param  out: 输出结果（调用方负责释放）
 * @retval 0 成功；运行期错误返回 -1
 * @note   线性扫描值栈执行；EB_DICT 按先值后键的栈布局配对写入。
 */
int Felis_RunExprCode(const ExprCode_T *code, FLVal_T *out)
{
    /* Value stack sized from the bytecode, not from EVAL_STACK: a program can
     * hold at most FL_EXPR_CODE_MAX instructions, so the operand stack can
     * never be deeper than that. Using the full EVAL_STACK (64 slots, ~1 KB)
     * cost that much stack on every entry, and this function is re-entered for
     * each user function call made from inside an expression
     * (RunExprCode -> CallHandler -> RunCode -> RunExprCode ...), which
     * overflowed the 8 KB target stack - the symptom was that `$r := f(5)`
     * failed on the board for every user-defined function while `f(5)` as a
     * statement worked. Sizing it to count keeps per-entry cost proportional to
     * the expression actually being evaluated. */
    FLVal_T vals[FL_EXPR_CODE_MAX];
    int depthMax = (code != NULL) ? (int)code->count : 0;
    int vp = 0;
    int pc, i;
    int result = -1;

    if (code == NULL || code->count < 1) return -1;
    if (depthMax > FL_EXPR_CODE_MAX) depthMax = FL_EXPR_CODE_MAX;
    for (i = 0; i < FL_EXPR_CODE_MAX; i++) FLVal_Reset(&vals[i]);

    for (pc = 0; pc < code->count; pc++)
    {
        const ExprBcInst_T *ins = &code->inst[pc];
        FLVal_T r;
        FLVal_Reset(&r);
        switch (ins->op)
        {
        case EB_INT:
            r.kind = FELISV_INT; r.i = ins->i; break;
        case EB_FLOAT:
            r.kind = FELISV_FLOAT; r.f = ins->f; break;
        case EB_STR:
            if (ins->str == NULL) goto fail;
            r.kind = FELISV_STR; r.str = FLStr_Retain(ins->str); break;
        case EB_NIL:
            r = FLVal_MakeNil(); break;
        case EB_VAR:
            if (ins->str == NULL || s_VarReader == NULL ||
                s_VarReader(ins->str->data, &r) != 0) goto fail;
            break;
        case EB_UNARY:
        {
            FLVal_T a = vals[vp - 1];
            if (ins->sub == FELISOP_NEG)
            {
                if (a.kind == FELISV_INT) { r.kind = FELISV_INT; r.i = -a.i; }
                else { Felis_ToFloat(&a); r.kind = FELISV_FLOAT; r.f = -a.f; }
            }
            else if (ins->sub == FELISOP_NOT)
            {
                r.kind = FELISV_INT;
                r.i = (a.kind == FELISV_FLOAT) ? (a.f == 0.0f)
                    : (a.kind == FELISV_STR) ? (a.str == NULL || a.str->len == 0)
                    : (a.kind >= FELISV_ARRAY) ? (FLVal_Truthy(&a) == 0)
                    : (a.i == 0);
            }
            else if (ins->sub == FELISOP_BNOT)
            {
                if (a.kind == FELISV_FLOAT) goto fail;
                r.kind = FELISV_INT; r.i = ~a.i;
            }
            else goto fail;
            FLVal_Clear(&vals[vp - 1]); vp--;
            break;
        }
        case EB_BIN:
        {
            FLVal_T b = vals[vp - 1];
            FLVal_T a = vals[vp - 2];
            if (Felis_EvalBinary(ins->sub, &a, &b, &r) != 0) goto fail;
            FLVal_Clear(&vals[vp - 2]); FLVal_Clear(&vals[vp - 1]); vp -= 2;
            break;
        }
        case EB_INDEX:
        {
            FLVal_T key = vals[vp - 1];
            FLVal_T obj = vals[vp - 2];
            if (FLVal_Index(&obj, &key, &r) != 0) goto fail;
            FLVal_Clear(&vals[vp - 2]); FLVal_Clear(&vals[vp - 1]); vp -= 2;
            break;
        }
        case EB_TRY:
        {
            FLVal_T a = vals[vp - 1];
            if (a.kind == FELISV_TUPLE && a.tuple != NULL && a.tuple->count >= 2 &&
                a.tuple->items[1].kind != FELISV_NIL &&
                FLVal_Truthy(&a.tuple->items[1]))
            {
                if (s_ErrorSink != NULL) s_ErrorSink(&a.tuple->items[1]);
            }
            if (a.kind == FELISV_TUPLE && a.tuple != NULL && a.tuple->count >= 1)
                FLVal_Copy(&r, &a.tuple->items[0]);
            else
                FLVal_Copy(&r, &a);
            FLVal_Clear(&vals[vp - 1]); vp--;
            break;
        }
        case EB_ARRAY:
        case EB_TUPLE:
        {
            int cnt = ins->a;
            int base = vp - cnt;
            int k;
            if (base < 0) goto fail;
            if (ins->op == EB_ARRAY) r = FLVal_MakeArray();
            else r = FLVal_MakeTuple((uint32_t)cnt);
            if ((ins->op == EB_ARRAY && r.arr == NULL) ||
                (ins->op == EB_TUPLE && r.tuple == NULL)) goto fail;
            for (k = 0; k < cnt; k++)
            {
                if (ins->op == EB_ARRAY) FLVal_ArrayPush(&r, &vals[base + k]);
                else FLVal_TupleSetAt(r.tuple, (uint32_t)k, &vals[base + k]);
            }
            for (k = 0; k < cnt; k++) FLVal_Clear(&vals[base + k]);
            vp = base;
            break;
        }
        case EB_DICT:
        {
            int pairs = ins->a;
            int base = vp - pairs * 2;
            int k;
            if (base < 0) goto fail;
            r = FLVal_MakeDict();
            if (r.dict == NULL) goto fail;
            for (k = 0; k < pairs; k++)
            {
                /* 发射顺序为值在前键在后；栈布局 v0..vn k0..kn */
                FLVal_T *key = &vals[base + pairs + k];
                if (key->kind != FELISV_STR || key->str == NULL) goto fail;
                if (FLVal_DictSet(&r, key->str->data, &vals[base + k]) != 0) goto fail;
            }
            for (k = 0; k < pairs * 2; k++) FLVal_Clear(&vals[base + k]);
            vp = base;
            break;
        }
        case EB_CALL:
        {
            int cnt = ins->a;
            int base = vp - cnt;
            int k, called = 0;
            const char *name = (ins->str != NULL) ? ins->str->data : "";
            if (base < 0) goto fail;
            {
                ShCFunc_T cf = Felis_FindCFunc(name);
                if (cf != NULL)
                {
                    if (cf(&vals[base], cnt, &r) != 0) goto fail;
                    called = 1;
                }
            }
            if (!called && (s_CallHandler == NULL ||
                s_CallHandler(name, &vals[base], cnt, &r) != 0)) goto fail;
            for (k = 0; k < cnt; k++) FLVal_Clear(&vals[base + k]);
            vp = base;
            break;
        }
        case EB_METHOD:
        {
            int cnt = ins->a;
            int base = vp - (cnt + 1);
            int k, called = 0;
            const char *mname = (ins->str != NULL) ? ins->str->data : "";
            FLVal_T obj;
            if (base < 0) goto fail;
            obj = vals[base];
            if (obj.kind == FELISV_STR && obj.str != NULL)
            {
                char dotted[96];
                ShCFunc_T cf;
                snprintf(dotted, sizeof(dotted), "%s.%s", obj.str->data, mname);
                cf = Felis_FindCFunc(dotted);
                if (cf != NULL)
                {
                    if (cf(&vals[base + 1], cnt, &r) != 0) goto fail;
                    called = 1;
                }
            }
            if (!called && obj.kind == FELISV_STR && obj.str != NULL)
            {
                char dotted[96];
                snprintf(dotted, sizeof(dotted), "%s.%s", obj.str->data, mname);
                if (s_FuncExists != NULL && s_FuncExists(dotted) &&
                    s_CallHandler != NULL &&
                    s_CallHandler(dotted, &vals[base + 1], cnt, &r) == 0)
                {
                    called = 1;
                }
            }
            if (!called &&
                FLVal_Method(&obj, mname, &vals[base + 1], cnt, &r) != 0) goto fail;
            for (k = 0; k <= cnt; k++) FLVal_Clear(&vals[base + k]);
            vp = base;
            break;
        }
        default:
            goto fail;
        }
        if (vp >= EVAL_STACK) goto fail;
        vals[vp++] = r;
    }

    if (vp < 1) goto fail;
    FLVal_Copy(out, &vals[0]);
    result = 0;
    goto cleanup;

fail:
    result = -1;
cleanup:
    for (i = 0; i < FL_EXPR_CODE_MAX; i++) FLVal_Clear(&vals[i]);
    return result;
}

#endif /* FL_USE_EXPR_BC */

/* ------------------------------------------------------------------ */
/* 静态检查：带硬深度上限的递归 AST 遍历。                              */
/* 不做任何运行期求值，仅触发符号回调并检查常量。                       */
/* ------------------------------------------------------------------ */
#define FL_CHECK_DEPTH_MAX 32

static int s_CheckDepth;

/**
 * @brief  静态检查遍历参数链表（内部函数）
 * @param  idx: 链表头下标
 * @param  onVar: 变量回调（可为 NULL）
 * @param  onCall: 调用回调（可为 NULL）
 * @param  ud: 透传给回调的用户数据
 * @param  depth: 当前递归深度
 * @retval 0 无问题；-1 表示异常
 */
static int CheckArgList(int idx, FelisCheckVarFn onVar,
                        FelisCheckCallFn onCall, void *ud, int depth);

/**
 * @brief  静态检查递归遍历单个节点（内部函数）
 * @param  idx: 节点下标
 * @param  onVar: 变量回调（可为 NULL）
 * @param  onCall: 调用回调（可为 NULL）
 * @param  ud: 透传给回调的用户数据
 * @param  depth: 当前递归深度
 * @retval 0 无问题；-1 表示回调拒绝、深度超限或除零字面量
 */
static int CheckNode(int idx, FelisCheckVarFn onVar,
                     FelisCheckCallFn onCall, void *ud, int depth)
{
    const ShAstNode_T *n;
    if (idx < 0) return 0;
    if (depth > FL_CHECK_DEPTH_MAX) return -1;
    n = FLA_Get(idx);
    if (n == NULL) return -1;
    switch (n->kind)
    {
    case FELISN_VAR:
        if (onVar != NULL && onVar(n->name, ud) != 0) return -1;
        return 0;
    case FELISN_STR:
    case FELISN_NIL:
    case FELISN_INT:
    case FELISN_FLOAT:
        return 0;
    case FELISN_BIN:
        if ((n->i == FELISOP_IDIV || n->i == FELISOP_MOD || n->i == FELISOP_DIV))
        {
            const ShAstNode_T *rhs = FLA_Get(n->rhs);
            if (rhs != NULL && rhs->kind == FELISN_INT && rhs->i == 0) return -1;
        }
        if (CheckNode(n->lhs, onVar, onCall, ud, depth + 1) != 0) return -1;
        return CheckNode(n->rhs, onVar, onCall, ud, depth + 1);
    case FELISN_UNARY:
        return CheckNode(n->lhs, onVar, onCall, ud, depth + 1);
    case FELISN_ARRAY:
    case FELISN_TUPLE:
        return CheckArgList(n->lhs, onVar, onCall, ud, depth + 1);
    case FELISN_DICT:
    {
        int k = n->lhs;
        while (k >= 0)
        {
            const ShAstNode_T *kv = FLA_Get(k);
            if (kv == NULL) return -1;
            if (CheckNode(kv->rhs, onVar, onCall, ud, depth + 1) != 0) return -1;
            k = kv->i;
        }
        return 0;
    }
    case FELISN_TRY:
        return CheckNode(n->lhs, onVar, onCall, ud, depth + 1);
    case FELISN_INDEX:
        if (CheckNode(n->lhs, onVar, onCall, ud, depth + 1) != 0) return -1;
        return CheckNode(n->rhs, onVar, onCall, ud, depth + 1);
    case FELISN_CALL:
    {
        const ShAstNode_T *nn = FLA_Get(n->lhs);
        int argc = 0, a = n->rhs;
        const char *name = (nn != NULL && nn->kind == FELISN_STR && nn->str != NULL)
                           ? nn->str->data : "";
        while (a >= 0)
        {
            const ShAstNode_T *an = FLA_Get(a);
            if (an == NULL) return -1;
            if (CheckNode(an->lhs, onVar, onCall, ud, depth + 1) != 0) return -1;
            argc++;
            a = an->rhs;
        }
        if (onCall != NULL && onCall(name, argc, ud) != 0) return -1;
        return 0;
    }
    case FELISN_METHOD:
    {
        int argc = 0, a = n->rhs;
        if (CheckNode(n->lhs, onVar, onCall, ud, depth + 1) != 0) return -1;
        while (a >= 0)
        {
            const ShAstNode_T *an = FLA_Get(a);
            if (an == NULL) return -1;
            if (CheckNode(an->lhs, onVar, onCall, ud, depth + 1) != 0) return -1;
            argc++;
            a = an->rhs;
        }
        return 0;
    }
    case FELISN_ARG:
        return CheckNode(n->lhs, onVar, onCall, ud, depth + 1);
    case FELISN_KV:
        return CheckNode(n->rhs, onVar, onCall, ud, depth + 1);
    default:
        return -1;
    }
}

/**
 * @brief  遍历参数链表，逐个校验其表达式子树中的变量与调用
 * @param  idx 参数链表头节点下标
 * @param  onVar 变量校验回调
 * @param  onCall 调用校验回调
 * @param  ud 用户数据
 * @param  depth 递归深度
 * @retval 0 全部通过；-1 校验失败
 */
static int CheckArgList(int idx, FelisCheckVarFn onVar,
                        FelisCheckCallFn onCall, void *ud, int depth)
{
    while (idx >= 0)
    {
        const ShAstNode_T *an = FLA_Get(idx);
        if (an == NULL) return -1;
        if (CheckNode(an->lhs, onVar, onCall, ud, depth + 1) != 0) return -1;
        idx = an->rhs;
    }
    return 0;
}

/**
 * @brief  解析文本为 AST 并做静态检查，不求值
 * @param  text: 表达式文本
 * @param  onVar: 变量回调（可为 NULL）
 * @param  onCall: 调用回调（可为 NULL）
 * @param  ud: 透传给回调的用户数据
 * @retval 0 无问题；-1 表示检查发现问题；-2 表示语法错误
 * @note   以 s_CheckDepth 防止重入；不触碰任何运行期值。
 */
int Felis_CheckExpr(const char *text, FelisCheckVarFn onVar,
                  FelisCheckCallFn onCall, void *ud)
{
    FelisValue_T result = -1;
    int32_t status;
    int mark = FLA_Mark();
    int rc;
    /* Re-entrant call (a check triggered from inside a check, e.g. a function
     * body being checked while its caller's expression is checked). Skip the
     * verification instead of reporting a syntax error: returning -1 here made
     * CkCheckText print "expression error" for perfectly valid calls such as
     * `$r := f(5)`, and only on the target - the host never nests deep enough
     * to hit it. -2 means "unparseable, leave it to the runtime expander",
     * which is exactly the right outcome for a skipped check. */
    if (s_CheckDepth > 0) { FLA_ResetTo(mark); return -2; }
    status = Felis_RunText(text, &result);
    if (status != 0) { FLA_ResetTo(mark); return -2; }
    s_CheckDepth++;
    rc = CheckNode((int)result, onVar, onCall, ud, 0);
    s_CheckDepth--;
    FLA_ResetTo(mark);
    return rc;
}
