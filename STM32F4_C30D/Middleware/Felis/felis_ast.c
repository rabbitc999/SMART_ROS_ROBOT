/**
 * @file felis_ast.c
 * @brief Felis 表达式解析器的静态 AST 节点池。
 *
 * 节点来自全局静态数组，容量由 FL_AST_MAX 限定；池生命周期由
 * FLA_Mark / FLA_ResetTo 管理：解析完成求值之后按标记回滚，使
 * 同一段内存可被后续表达式复用。字符串字面量以 FLStr 引用计数
 * 持有，节点释放时同步归还。
 */
#include "felis_ast.h"

#include <string.h>
#include <stdlib.h>

static ShAstNode_T s_Nodes[FL_AST_MAX];
static int s_Used;

/**
 * @brief  重置 AST 池
 * @param  无
 * @retval 无
 * @note   释放全部节点持有的字符串字面量引用并清零已用计数。
 */
void FLA_Reset(void)
{
    int i;
    for (i = 0; i < s_Used; i++)
    {
        if (s_Nodes[i].str != NULL)
        {
            FLStr_Release(s_Nodes[i].str);
            s_Nodes[i].str = NULL;
        }
    }
    s_Used = 0;
}

/**
 * @brief  记录当前池位置
 * @param  无
 * @retval 当前池位置标记，供 FLA_ResetTo() 回滚使用
 */
int FLA_Mark(void)
{
    return s_Used;
}

/**
 * @brief  回滚池到标记位置
 * @param  mark: FLA_Mark() 返回的标记
 * @retval 无
 * @note   标记被钳位到 [0, s_Used]；仅释放标记之后的节点，
 *         外层求值持有的更早节点不受影响。
 */
void FLA_ResetTo(int mark)
{
    int i;
    if (mark < 0) mark = 0;
    if (mark > s_Used) mark = s_Used;
    for (i = mark; i < s_Used; i++)
    {
        if (s_Nodes[i].str != NULL)
        {
            FLStr_Release(s_Nodes[i].str);
            s_Nodes[i].str = NULL;
        }
    }
    s_Used = mark;
}

/**
 * @brief  从池中分配一个空白节点（内部函数）
 * @param  无
 * @retval 节点下标；池满返回 -1
 * @note   分配时将子节点下标初始化为 -1，其余字段清零。
 */
static int FLA_Alloc(void)
{
    if (s_Used >= FL_AST_MAX)
    {
        return -1;
    }
    memset(&s_Nodes[s_Used], 0, sizeof(ShAstNode_T));
    s_Nodes[s_Used].lhs = -1;
    s_Nodes[s_Used].rhs = -1;
    return s_Used++;
}

/**
 * @brief  构造整数字面量节点
 * @param  v: 整数值
 * @retval 节点下标；池满返回 -1
 * @note   同时写入浮点视图，便于按需统一取值。
 */
int FLA_Int(int32_t v)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_INT;
    s_Nodes[n].i = v;
    s_Nodes[n].f = (float)v;
    return n;
}

/**
 * @brief  构造浮点字面量节点
 * @param  v: 浮点值
 * @retval 节点下标；池满返回 -1
 */
int FLA_Float(float v)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_FLOAT;
    s_Nodes[n].f = v;
    s_Nodes[n].i = (int32_t)v;
    return n;
}

/**
 * @brief  构造定长字符串字面量节点
 * @param  s: 字符串内容（可为 NULL）
 * @param  n: 字符串长度
 * @retval 节点下标；池满或内存不足返回 -1
 * @note   字符串以 FLStr_New() 引用计数持有，随节点释放归还。
 */
int FLA_Str_n(const char *s, size_t n)
{
    int idx = FLA_Alloc();
    if (idx < 0) return -1;
    s_Nodes[idx].kind = FELISN_STR;
    s_Nodes[idx].str = FLStr_New(s, n);
    if (s_Nodes[idx].str == NULL) { s_Used--; return -1; }
    return idx;
}

/**
 * @brief  构造以 '\0' 结尾的字符串字面量节点
 * @param  s: 字符串内容（可为 NULL，视为空串）
 * @retval 节点下标；池满或内存不足返回 -1
 */
int FLA_Str(const char *s)
{
    return FLA_Str_n(s, (s != NULL) ? strlen(s) : 0);
}

/**
 * @brief  构造变量引用节点
 * @param  name: 变量名（可为 NULL）
 * @retval 节点下标；池满返回 -1
 * @note   超过 FL_AST_VARNAME 的名称截断存储。
 */
int FLA_Var(const char *name)
{
    int n = FLA_Alloc();
    size_t len;
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_VAR;
    if (name == NULL)
    {
        s_Nodes[n].name[0] = '\0';
        return n;
    }
    len = strlen(name);
    if (len >= FL_AST_VARNAME) len = FL_AST_VARNAME - 1U;
    memcpy(s_Nodes[n].name, name, len);
    s_Nodes[n].name[len] = '\0';
    return n;
}

/**
 * @brief  运算符编码转显示文本（内部函数）
 * @param  op: ShOpCode_T 运算符编码
 * @retval 对应的运算符文本；未知编码返回 "?"
 */
static const char *FLA_OpText(int op)
{
    switch (op)
    {
    case FELISOP_ADD: return "+";
    case FELISOP_SUB: return "-";
    case FELISOP_MUL: return "*";
    case FELISOP_DIV: return "/";
    case FELISOP_IDIV: return "//";
    case FELISOP_MOD: return "%";
    case FELISOP_BAND: return "&";
    case FELISOP_BOR: return "|";
    case FELISOP_BNOT: return "~";
    case FELISOP_EQ: return "==";
    case FELISOP_NE: return "!=";
    case FELISOP_LT: return "<";
    case FELISOP_LE: return "<=";
    case FELISOP_GT: return ">";
    case FELISOP_GE: return ">=";
    case FELISOP_AND: return "&&";
    case FELISOP_OR: return "||";
    case FELISOP_NOT: return "!";
    case FELISOP_NEG: return "-";
    default: return "?";
    }
}

/**
 * @brief  构造二元运算节点
 * @param  op: ShOpCode_T 运算符编码
 * @param  lhs: 左操作数节点下标
 * @param  rhs: 右操作数节点下标
 * @retval 节点下标；池满返回 -1
 */
int FLA_Bin(int op, int lhs, int rhs)
{
    int n = FLA_Alloc();
    const char *txt;
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_BIN;
    s_Nodes[n].i = op;
    s_Nodes[n].lhs = lhs;
    s_Nodes[n].rhs = rhs;
    txt = FLA_OpText(op);
    strncpy(s_Nodes[n].op, txt, FL_AST_OPNAMELEN - 1);
    s_Nodes[n].op[FL_AST_OPNAMELEN - 1] = '\0';
    return n;
}

/**
 * @brief  构造一元运算节点
 * @param  op: ShOpCode_T 运算符编码（NOT/NEG/BNOT 等）
 * @param  operand: 操作数节点下标
 * @retval 节点下标；池满返回 -1
 */
int FLA_Unary(int op, int operand)
{
    int n = FLA_Alloc();
    const char *txt;
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_UNARY;
    s_Nodes[n].i = op;
    s_Nodes[n].lhs = operand;
    txt = FLA_OpText(op);
    strncpy(s_Nodes[n].op, txt, FL_AST_OPNAMELEN - 1);
    s_Nodes[n].op[FL_AST_OPNAMELEN - 1] = '\0';
    return n;
}

/**
 * @brief  构造数组字面量节点
 * @param  arglist: FELISN_ARG 参数链表头下标
 * @retval 节点下标；池满返回 -1
 */
int FLA_Array(int arglist)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_ARRAY;
    s_Nodes[n].lhs = arglist;
    return n;
}

/**
 * @brief  构造元组字面量节点
 * @param  arglist: FELISN_ARG 参数链表头下标
 * @retval 节点下标；池满返回 -1
 */
int FLA_Tuple(int arglist)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_TUPLE;
    s_Nodes[n].lhs = arglist;
    return n;
}

/**
 * @brief  构造函数调用节点
 * @param  nameNode: 保存函数名的 FELISN_STR 节点下标
 * @param  arglist: FELISN_ARG 参数链表头下标
 * @retval 节点下标；池满返回 -1
 */
int FLA_Call(int nameNode, int arglist)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_CALL;
    s_Nodes[n].lhs = nameNode;   /* 保存函数名的 FELISN_STR 节点 */
    s_Nodes[n].rhs = arglist;
    return n;
}

/**
 * @brief  构造方法调用节点（obj.method(args)）
 * @param  obj: 对象表达式节点下标
 * @param  nameNode: 保存方法名的 FELISN_STR 节点下标
 * @param  arglist: FELISN_ARG 参数链表头下标
 * @retval 节点下标；池满返回 -1
 * @note   方法名节点下标保存在 i 字段中。
 */
int FLA_Method(int obj, int nameNode, int arglist)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_METHOD;
    s_Nodes[n].lhs = obj;
    s_Nodes[n].rhs = arglist;
    /* 方法名节点下标存入 i 字段 */
    s_Nodes[n].i = nameNode;
    return n;
}

/**
 * @brief  构造索引访问节点（obj[key]）
 * @param  obj: 对象表达式节点下标
 * @param  key: 键表达式节点下标
 * @retval 节点下标；池满返回 -1
 */
int FLA_Index(int obj, int key)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_INDEX;
    s_Nodes[n].lhs = obj;
    s_Nodes[n].rhs = key;
    return n;
}

/**
 * @brief  构造参数链表节点
 * @param  expr: 本参数表达式节点下标
 * @param  next: 下一参数节点下标，末项为 -1
 * @retval 节点下标；池满返回 -1
 * @note   文法自头插入构造（FLA_Arg($3,$1)），求值前需反转链表恢复源序。
 */
int FLA_Arg(int expr, int next)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_ARG;
    s_Nodes[n].lhs = expr;
    s_Nodes[n].rhs = next;
    return n;
}

/**
 * @brief  构造键值对节点
 * @param  key: 保存键文本的 FELISN_STR 节点下标
 * @param  value: 值表达式节点下标
 * @param  next: 下一键值对节点下标，末项为 -1
 * @retval 节点下标；池满返回 -1
 */
int FLA_KV(int key, int value, int next)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_KV;
    s_Nodes[n].lhs = key;      /* 保存键文本的 FELISN_STR 节点 */
    s_Nodes[n].rhs = value;    /* 值表达式 */
    s_Nodes[n].i = next;       /* 下一键值对节点，末项为 -1 */
    return n;
}

/**
 * @brief  构造字典字面量节点
 * @param  kvlist: FELISN_KV 键值对链表头下标
 * @retval 节点下标；池满返回 -1
 */
int FLA_Dict(int kvlist)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_DICT;
    s_Nodes[n].lhs = kvlist;   /* FELISN_KV 键值对链表 */
    return n;
}

/**
 * @brief  构造 nil 字面量节点
 * @param  无
 * @retval 节点下标；池满返回 -1
 */
int FLA_Nil(void)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_NIL;
    return n;
}

/**
 * @brief  构造错误传播节点（? 后缀）
 * @param  operand: 操作数表达式节点下标
 * @retval 节点下标；池满返回 -1
 * @note   求值产生 (值, (err)) 二元组，err 非 nil 时交给错误接收器。
 */
int FLA_Try(int operand)
{
    int n = FLA_Alloc();
    if (n < 0) return -1;
    s_Nodes[n].kind = FELISN_TRY;
    s_Nodes[n].lhs = operand;
    return n;
}

/**
 * @brief  按下标读取节点
 * @param  index: 节点下标
 * @retval 节点指针；下标越界返回 NULL
 */
const ShAstNode_T *FLA_Get(int index)
{
    if (index < 0 || index >= s_Used) return NULL;
    return &s_Nodes[index];
}
