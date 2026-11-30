/**
 * @file felis_config.h
 * @brief Configurable numeric types and integer arithmetic for the Felis language.
 *
 * Integer and float storage types are abstracted so a target may switch to a
 * fixed-width big-integer representation without touching the evaluator.
 * Every integer operation goes through a FELIS_INT_* macro; redefine the ones
 * that need custom behaviour before including this header (or via compiler -D).
 *
 * No markdown emphasis is used in these comments.
 */
#ifndef __SH_CONFIG_H
#define __SH_CONFIG_H

#include <stdint.h>

/* ---- storage types ---- */
#ifndef FELIS_INT_T
#define FELIS_INT_T int32_t
#endif

#ifndef FELIS_FLOAT_T
#define FELIS_FLOAT_T float
#endif

/* ---- integer arithmetic ----
 * All operands are FELIS_INT_T. Defaults assume a native fixed-width integer.
 * For a big-integer type, redefine these to call the library implementation. */
#ifndef FELIS_INT_ADD
#define FELIS_INT_ADD(a, b) ((a) + (b))
#endif
#ifndef FELIS_INT_SUB
#define FELIS_INT_SUB(a, b) ((a) - (b))
#endif
#ifndef FELIS_INT_MUL
#define FELIS_INT_MUL(a, b) ((a) * (b))
#endif
#ifndef FELIS_INT_DIV
#define FELIS_INT_DIV(a, b) ((a) / (b))
#endif
#ifndef FELIS_INT_MOD
#define FELIS_INT_MOD(a, b) ((a) % (b))
#endif
#ifndef FELIS_INT_AND
#define FELIS_INT_AND(a, b) ((a) & (b))
#endif
#ifndef FELIS_INT_OR
#define FELIS_INT_OR(a, b) ((a) | (b))
#endif
#ifndef FELIS_INT_NOT
#define FELIS_INT_NOT(a) (~(a))
#endif
#ifndef FELIS_INT_NEG
#define FELIS_INT_NEG(a) (-(a))
#endif
#ifndef FELIS_INT_ISZERO
#define FELIS_INT_ISZERO(a) ((a) == 0)
#endif
#ifndef FELIS_INT_LT
#define FELIS_INT_LT(a, b) ((a) < (b))
#endif
#ifndef FELIS_INT_LE
#define FELIS_INT_LE(a, b) ((a) <= (b))
#endif
#ifndef FELIS_INT_GT
#define FELIS_INT_GT(a, b) ((a) > (b))
#endif
#ifndef FELIS_INT_GE
#define FELIS_INT_GE(a, b) ((a) >= (b))
#endif

/* conversions between the abstract integer and a native int32 */
#ifndef FELIS_INT_TO_I32
#define FELIS_INT_TO_I32(a) ((int32_t)(a))
#endif
#ifndef FELIS_INT_FROM_I32
#define FELIS_INT_FROM_I32(v) ((FELIS_INT_T)(v))
#endif

/* ---- feature switches ---- */

/* Expression bytecode: when 1, expressions in looping programs are parsed
 * once at compile time and flattened into a cached bytecode stream, which the
 * VM executes directly (much faster on loops). When 0 the bytecode compiler
 * and executor are compiled out entirely and every expression is re-parsed
 * at run time (pure interpretation, smaller ROM). Override via -D. */
#ifndef FL_USE_EXPR_BC
#define FL_USE_EXPR_BC 1

/* Whether scripts may define their own functions (`func name(args) { ... }`).
 *
 * Set to 0 to reject every `func` declaration at compile time with a clear
 * error. The function table (s_Funcs / FL_FUNC_MAX) and the compiler slots are
 * still allocated - this only closes the language feature, it does not reclaim
 * memory. Registered C functions (us(), motor(), ...) are unaffected: they are
 * code, not user definitions, and remain callable.
 *
 * Turn this off when the board must run only fixed, reviewed scripts and you
 * want `func` to fail loudly instead of silently consuming the function table. */
#ifndef FL_ALLOW_USER_FUNC
#define FL_ALLOW_USER_FUNC 1
#endif
#endif


/* ---- 动态内存分配 ----
 * 引擎代码一律通过 FELIS_MALLOC / FELIS_FREE 申请与释放内存，
 * 不直接调用 malloc/free。默认路由到 felis_value.h 中的
 * FL_MemAlloc / FL_MemFree 漏斗函数：未注册内存池时使用 C 库堆，
 * 经 FL_MemUsePool() 注册 TLSF 池后则使用该池（固件构建）。
 * 项目可覆写这两个宏以接入自定义后端。 */
#ifndef FELIS_MALLOC
#define FELIS_MALLOC(size) FL_MemAlloc(size)
#endif
#ifndef FELIS_FREE
#define FELIS_FREE(ptr) FL_MemFree(ptr)
#endif

#endif /* __SH_CONFIG_H */
