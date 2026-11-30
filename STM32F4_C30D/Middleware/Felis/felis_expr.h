/**
 * @file felis_expr.h
 * @brief 基于生成解析器 AST 的 Felis 表达式求值接口。
 *        求值器为迭代式（显式栈），不使用 C 递归。
 */
#ifndef __SH_EXPR_H
#define __SH_EXPR_H

#include <stdint.h>
#include "felis_value.h"

#ifdef __cplusplus
extern "C" {
#endif

/** 变量读取回调：pName 含前缀（$）。成功返回 0，并把 int/float/str
 *  （经 FLVal_T 引用计数）写入 pOut。 */
typedef int (*FelisVarRead_T)(const char *pName, FelisValueData_T *pOut);

/**
 * @brief  注册变量读取回调
 * @param  cb: 回调函数，初始化阶段调用一次
 * @retval 无
 */
void Felis_SetVarReader(FelisVarRead_T cb);

/** 函数调用回调：name 为普通标识符（用户函数或内置函数）。
 *  args 指向 argc 个实参值，结果写入 out；成功返回 0。 */
typedef int (*FelisCallFn)(const char *name, FLVal_T *args, int argc, FLVal_T *out);

/**
 * @brief  注册函数调用回调
 * @param  cb: 回调函数
 * @retval 无
 * @note   表达式中的函数调用与命令调用最终都路由到该回调。
 */
void Felis_SetCallHandler(FelisCallFn cb);

/** 可选谓词：同名用户函数存在时返回非 0。
 *  用于把 obj.method(...) 路由到名为 "obj.method" 的用户函数。 */
typedef int (*FelisFuncExistsFn)(const char *name);

/**
 * @brief  注册用户函数存在性谓词
 * @param  cb: 回调函数
 * @retval 无
 */
void Felis_SetFuncExists(FelisFuncExistsFn cb);

/** 错误传播接收器：`?` 后缀的操作数产生 err 非 nil 的 (值, err) 对时
 *  被调用。引擎记录错误并置传播标志，中止当前字节码帧。 */
typedef void (*FelisErrorSinkFn)(const FLVal_T *err);

/**
 * @brief  注册错误传播接收器
 * @param  cb: 回调函数
 * @retval 无
 */
void Felis_SetErrorSink(FelisErrorSinkFn cb);

/** 导出给脚本的 C 函数：成功返回 0 并把结果写入 out；
 *  args[0..argc-1] 为已求值的实参。 */
#ifndef FL_CFUNC_T_DEFINED
#define FL_CFUNC_T_DEFINED
typedef int (*ShCFunc_T)(FLVal_T *args, int argc, FLVal_T *out);
#endif

/** C 函数表项：{ "car.forward", Car_Forward }。 */
#ifndef FL_CFUNC_ENTRY_DEFINED
#define FL_CFUNC_ENTRY_DEFINED
typedef struct { const char *name; ShCFunc_T func; } ShCFuncEntry_T;
#endif

/**
 * @brief  清空全部已注册的 C 函数
 * @param  无
 * @retval 无
 */
void Felis_ClearCFuncs(void);

/**
 * @brief  按点分名注册单个 C 函数（如 "car.forward"）
 * @param  name: 点分函数名
 * @param  func: 函数实现
 * @retval 0 成功；函数表已满返回 -1
 */
int Felis_RegisterCFunc(const char *name, ShCFunc_T func);

/**
 * @brief  注册 C 函数表
 * @param  table: 函数表数组
 * @param  count: 表项个数
 * @retval 0 成功；表满返回 -1
 */
int Felis_RegisterCFuncTable(const ShCFuncEntry_T *table, int count);

/**
 * @brief  对两个值直接应用二元运算符（无需解析文本）
 * @param  op: ShOpCode_T 运算符编码（见 felis_ast.h）
 * @param  a: 左操作数
 * @param  b: 右操作数
 * @param  out: 输出结果
 * @retval 0 成功；类型不支持或除零返回 -1
 */
int Felis_ApplyBinary(int op, const FLVal_T *a, const FLVal_T *b, FLVal_T *out);

/**
 * @brief  解析并求值单个表达式字符串
 * @param  text: 表达式文本
 * @param  pOut: 输出结果（调用方用完须 FLVal_Clear）
 * @param  pErrCode: 输出错误码（0 成功，负数表示失败）
 * @retval 0 成功；解析或求值失败返回 -1
 */
int Felis_Eval(const char *text, FelisValueData_T *pOut, int *pErrCode);

/* 静态检查回调：onVar 逐个接收 $变量名；onCall 逐个接收函数名与参数
 * 个数。回调返回非 0 即中止并给出诊断（检查结果为 -1）。 */
typedef int (*FelisCheckVarFn)(const char *name, void *ud);
typedef int (*FelisCheckCallFn)(const char *name, int argc, void *ud);

/**
 * @brief  解析文本为 AST 并做静态检查，不求值
 * @param  text: 表达式文本
 * @param  onVar: 变量回调（可为 NULL）
 * @param  onCall: 调用回调（可为 NULL）
 * @param  ud: 透传给回调的用户数据
 * @retval 0 无问题；-1 表示语法错误、字面量除零、回调拒绝或深度超限
 * @note   不触碰任何运行期值，仅遍历 AST。
 */
int Felis_CheckExpr(const char *text, FelisCheckVarFn onVar,
                  FelisCheckCallFn onCall, void *ud);

/**
 * @brief  判断某（可为点分）名称的 C 函数是否已注册
 * @param  name: 函数名
 * @retval 已注册返回非 0
 */
int Felis_HasCFunc(const char *name);

/* ---- 表达式预编译字节码（可选，见 FL_USE_EXPR_BC） ---- */
/* 表达式文本在编译期解析一次，压平为栈式字节码并缓存在所属指令上；
 * 运行期直接执行字节码，避免重复 IELR 解析与 AST 遍历。AST 池仅在
 * 编译期间需要；字节码自行持有字符串常量引用。下列类型始终定义，
 * 以保证引擎签名稳定；实现仅在 FL_USE_EXPR_BC 非 0 时编译。 */

#ifndef FL_USE_EXPR_BC
#define FL_USE_EXPR_BC 1
#endif

#define FL_EXPR_CODE_MAX   24    /* 每个表达式的最大字节码槽位 */
#define FL_EXPR_NAME       24

/* 字节码指令类别 */
typedef enum
{
    EB_INT = 0, EB_FLOAT, EB_STR, EB_NIL, EB_VAR,
    EB_BIN, EB_UNARY, EB_INDEX, EB_TRY,
    EB_ARRAY, EB_TUPLE, EB_DICT, EB_ARG,
    EB_CALL, EB_METHOD
} ExprBcOp_T;

/* 单条栈式指令；str 为引用计数持有的常量或名称 */
typedef struct
{
    uint8_t  op;                 /* ExprBcOp_T */
    int8_t   sub;                /* BIN/UNARY 的 FELISOP_* 编码 */
    int16_t  a;                  /* 子节点 / 个数 / 链接 */
    int32_t  i;                  /* 整数字面量 */
    float    f;                  /* 浮点字面量 */
    FLStr_T *str;                /* 字符串常量 / 名称 */
} ExprBcInst_T;

/* 一个表达式的完整字节码；count 为有效指令数，-1 表示未编译 */
typedef struct
{
    ExprBcInst_T inst[FL_EXPR_CODE_MAX];
    int          count;
} ExprCode_T;

#if FL_USE_EXPR_BC

/**
 * @brief  把一个表达式文本编译为字节码
 * @param  text: 表达式文本
 * @param  code: 输出缓冲区（调用方传入零初始化的 ExprCode_T）
 * @retval 0 成功；文本不是纯表达式（如含插值/命令替换）或超出容量返回 -1
 */
int Felis_CompileExprCode(const char *text, ExprCode_T *code);

/**
 * @brief  执行预编译字节码
 * @param  code: 已编译的字节码
 * @param  out: 输出结果（调用方负责释放）
 * @retval 0 成功；运行期错误返回 -1
 */
int Felis_RunExprCode(const ExprCode_T *code, FLVal_T *out);

/**
 * @brief  释放字节码持有的字符串常量引用
 * @param  code: 已编译的字节码
 * @retval 无
 */
void Felis_FreeExprCode(ExprCode_T *code);

#endif /* FL_USE_EXPR_BC */

#ifdef __cplusplus
}
#endif

#endif /* __SH_EXPR_H */
