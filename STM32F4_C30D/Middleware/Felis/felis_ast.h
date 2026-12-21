/**
 * @file felis_ast.h
 * @brief Felis 表达式解析器的 AST 节点池。
 *        节点存储为静态数组；字符串字面量为引用计数的变长 ShStr。
 */
#ifndef __SH_AST_H
#define __SH_AST_H

#include <stdint.h>
#include <stddef.h>
#include "felis_value.h"

#ifdef __cplusplus
extern "C" {
#endif

/* AST 池容量与字段长度上限 */
#define FL_AST_MAX        64
#define FL_AST_VARNAME    24
#define FL_AST_OPNAMELEN  12

/* 运算符编码（使用数值编码，使生成文法的语义动作无需字符串字面量） */
typedef enum
{
    FELISOP_ADD = 0, FELISOP_SUB, FELISOP_MUL, FELISOP_DIV, FELISOP_IDIV, FELISOP_MOD,
    FELISOP_BAND, FELISOP_BOR, FELISOP_BNOT,
    FELISOP_EQ, FELISOP_NE, FELISOP_LT, FELISOP_LE, FELISOP_GT, FELISOP_GE,
    FELISOP_AND, FELISOP_OR, FELISOP_NOT, FELISOP_NEG
} ShOpCode_T;

/* AST 节点类别；各字段的取值含义见 ShAstNode_T 注释 */
typedef enum
{
    FELISN_INT = 0,
    FELISN_FLOAT,
    FELISN_STR,
    FELISN_VAR,
    FELISN_BIN,
    FELISN_UNARY,
    FELISN_ARRAY,    /* 数组字面量：      lhs=参数链表 */
    FELISN_TUPLE,    /* 元组字面量：      lhs=参数链表 */
    FELISN_CALL,     /* 函数调用：        str=名称, lhs=名称节点, rhs=参数链表 */
    FELISN_METHOD,   /* obj.method(args)：lhs=对象, rhs=参数链表, i=名称节点 */
    FELISN_INDEX,    /* 索引 obj[key]：   lhs=对象, rhs=键 */
    FELISN_ARG,      /* 参数链表节点：    lhs=表达式, rhs=下一项 */
    FELISN_DICT,     /* 字典字面量：      lhs=键值对链表 */
    FELISN_KV,       /* 键值对：          lhs=键(FELISN_STR), rhs=值, i=下一项 */
    FELISN_NIL,      /* nil 字面量：无载荷 */
    FELISN_TRY       /* 错误传播后缀 ?：  lhs=操作数（产生 (值,(err)) 对） */
} ShAstKind_T;

/* 扁平索引式 AST 节点；子节点以池内下标表示，-1 表示无 */
typedef struct
{
    ShAstKind_T kind;
    int32_t     i;        /* 整数值 / 令牌运算符编码 / 关联节点下标 */
    float       f;        /* 浮点值 */
    char        name[FL_AST_VARNAME]; /* 变量名（FELISN_VAR） */
    FLStr_T    *str;      /* 字符串字面量（FELISN_STR），引用计数持有 */
    int         lhs;      /* 左子节点下标，无则 -1 */
    int         rhs;      /* 右子节点下标，无则 -1 */
    char        op[FL_AST_OPNAMELEN]; /* 运算符文本，如 "+"、"==" */
} ShAstNode_T;

/**
 * @brief  解析前重置 AST 池
 * @param  无
 * @retval 无
 * @note   释放池内全部节点持有的字符串字面量引用，并将已用计数清零。
 */
void FLA_Reset(void);

/**
 * @brief  记录当前池位置，用于嵌套求值的局部回滚
 * @param  无
 * @retval 当前池位置标记
 */
int FLA_Mark(void);

/**
 * @brief  回滚池到标记位置
 * @param  mark: FLA_Mark() 返回的标记
 * @retval 无
 * @note   释放标记之后分配的节点及其字符串字面量；标记之前的节点
 *         （归外层求值所有）不受影响。
 */
void FLA_ResetTo(int mark);

/* 节点构造函数：返回节点下标；池溢出返回 -1 */
/**
 * @brief  构造整数字面量节点
 * @param  v: 整数值
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Int(int32_t v);
/**
 * @brief  构造浮点字面量节点
 * @param  v: 浮点值
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Float(float v);
/**
 * @brief  构造字符串字面量节点（以零结尾串复制）
 * @param  s: 字符串指针
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Str(const char *s);
/**
 * @brief  构造字符串字面量节点（指定长度，可含二进制）
 * @param  s: 字符串指针
 * @param  n: 字节数
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Str_n(const char *s, size_t n);
/**
 * @brief  构造变量引用节点
 * @param  name: 变量名
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Var(const char *name);
/**
 * @brief  构造二元运算节点
 * @param  op: 运算符编码
 * @param  lhs: 左子节点下标
 * @param  rhs: 右子节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Bin(int op, int lhs, int rhs);
/**
 * @brief  构造一元运算节点
 * @param  op: 运算符编码
 * @param  operand: 操作数节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Unary(int op, int operand);
/**
 * @brief  构造数组字面量节点
 * @param  arglist: 参数链表节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Array(int arglist);
/**
 * @brief  构造元组字面量节点
 * @param  arglist: 参数链表节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Tuple(int arglist);
/**
 * @brief  构造函数调用节点
 * @param  nameNode: 函数名节点下标
 * @param  arglist: 参数链表节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Call(int nameNode, int arglist);
/**
 * @brief  构造方法调用 obj.method(args) 节点
 * @param  obj: 对象表达式节点下标
 * @param  nameNode: 方法名节点下标
 * @param  arglist: 参数链表节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Method(int obj, int nameNode, int arglist);
/**
 * @brief  构造索引 obj[key] 节点
 * @param  obj: 对象表达式节点下标
 * @param  key: 键表达式节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Index(int obj, int key);
/**
 * @brief  构造参数链表节点（单向链接到下一项）
 * @param  expr: 参数表达式节点下标
 * @param  next: 下一项节点下标，-1 结束
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Arg(int expr, int next);
/**
 * @brief  构造字典键值对节点
 * @param  key: 键节点下标
 * @param  value: 值节点下标
 * @param  next: 下一对节点下标，-1 结束
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_KV(int key, int value, int next);
/**
 * @brief  构造字典字面量节点
 * @param  kvlist: 键值对链表节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Dict(int kvlist);
/**
 * @brief  构造 nil 字面量节点
 * @param  无
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Nil(void);
/**
 * @brief  构造错误传播后缀 ? 节点
 * @param  operand: 操作数节点下标
 * @retval 节点下标；池溢出返回 -1
 */
int FLA_Try(int operand);

/**
 * @brief  按下标读取节点
 * @param  index: 节点下标
 * @retval 节点指针；下标非法返回 NULL
 */
const ShAstNode_T *FLA_Get(int index);

#ifdef __cplusplus
}
#endif

#endif /* __SH_AST_H */
