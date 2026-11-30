/**
 * @file felis_value.h
 * @brief Felis 共享的内存分配器、值类型与集合方法。
 *
 * 动态内存统一经由本文件注册的分配器：宿主环境默认 malloc/free，
 * 固件环境经 FL_MemUsePool() 接入 TLSF 内存池；引擎代码一律通过
 * felis_config.h 中的 FELIS_MALLOC/FELIS_FREE 宏使用。共有七种值类型：
 * int、float、str、array、dict、set、tuple。堆上类型均为引用计数；
 * str/tuple 不可变，array/dict/set 可变且按引用共享。
 */
#ifndef __SH_VALUE_H
#define __SH_VALUE_H

#include <stdint.h>
#include <stddef.h>
#include "felis_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- 分配器 ---------------- */

/** 自定义分配函数：按字节数申请内存，失败返回 NULL */
typedef void *(*ShAllocFn)(size_t bytes);
/** 自定义释放函数：释放分配函数返回的指针 */
typedef void (*ShFreeFn)(void *ptr);

/**
 * @brief  注册自定义分配/释放函数
 * @param  alloc: 分配函数
 * @param  freeFn: 释放函数
 * @retval 无
 * @note   两参数须成对提供；任一为 NULL 时回退到 C 库 malloc/free，
 *         并清空已注册的 TLSF 池。
 */
void FL_MemSet(ShAllocFn alloc, ShFreeFn freeFn);

/**
 * @brief  将引擎堆切换到指定 TLSF 内存池
 * @param  pool: MemoryPool 指针（Middleware/Allocator/pool.h）；
 *         传 NULL 等效于 FL_MemSet(NULL, NULL)，回退 C 库堆
 * @retval 无
 * @note   固件构建在初始化阶段调用；此后引擎全部内存经 FELIS_MALLOC/
 *         FELIS_FREE 从该池按需动态分配。
 */
void FL_MemUsePool(void *pool);

/**
 * @brief  申请引擎内存（漏斗函数）
 * @param  bytes: 请求字节数，0 视为 1
 * @retval 内存指针；分配失败返回 NULL
 * @note   分配失败不终止程序，由调用方决定回退路径。
 */
void *FL_MemAlloc(size_t bytes);

/**
 * @brief  释放引擎内存（漏斗函数）
 * @param  ptr: 待释放指针；NULL 直接忽略
 * @retval 无
 * @note   指针必须来自当前分配器（跨池释放会被 TLSF 拒绝并计数）。
 */
void FL_MemFree(void *ptr);

/* ---------------- 前向声明 ---------------- */
typedef struct ShVal FLVal_T;
typedef struct ShStr FLStr_T;
typedef struct ShArray FLArray_T;
typedef struct ShDict FLDict_T;
typedef struct ShSet FLSet_T;
typedef struct ShTuple FLTuple_T;

/* ---------------- 值类型 ---------------- */

/* 值类别；与结构体 ShVal 的成员一一对应 */
typedef enum
{
    FELISV_INT = 0, FELISV_FLOAT = 1, FELISV_STR = 2, FELISV_ARRAY = 3,
    FELISV_DICT = 4, FELISV_SET = 5, FELISV_TUPLE = 6, FELISV_NIL = 7
} ShValKind_T;

/* 通用值；标量与堆上类型共用同一联合布局，kind 决定有效成员 */
struct ShVal
{
    int          kind;
    FELIS_INT_T  i;
    FELIS_FLOAT_T f;
    FLStr_T   *str;
    FLArray_T *arr;
    FLDict_T  *dict;
    FLSet_T   *set;
    FLTuple_T *tuple;
};
typedef FLVal_T FelisValueData_T;

/* ---------------- 变长字符串 ---------------- */

/* 引用计数变长字符串；data 按实际长度尾随分配，保证 '\0' 结尾 */
struct ShStr
{
    uint32_t ref;
    uint32_t len;
    char     data[1];
};

/**
 * @brief  新建字符串对象
 * @param  s: 内容指针（可为 NULL）
 * @param  len: 长度；传 (size_t)-1 时按 strlen(s) 计算
 * @retval 引用计数为 1 的字符串对象；内存不足返回 NULL
 */
FLStr_T *FLStr_New(const char *s, size_t len);

/**
 * @brief  取共享空串对象
 * @param  无
 * @retval 引用计数大于 1 的空串对象（单例，勿手动释放）
 */
FLStr_T *FLStr_Empty(void);

/**
 * @brief  字符串引用计数加一
 * @param  s: 字符串对象；NULL 安全
 * @retval 原指针（便于链式书写）
 */
FLStr_T *FLStr_Retain(FLStr_T *s);

/**
 * @brief  字符串引用计数减一，归零即释放
 * @param  s: 字符串对象；NULL 安全
 * @retval 无
 */
void FLStr_Release(FLStr_T *s);

/* ---------------- 集合 ---------------- */
/* Array / tuple 为连续 FLVal_T 块。
 * Dict / set 为连续槽块之上的开放寻址哈希表。
 * 槽状态：0 空闲、1 占用、2 墓碑（已删除）。 */
#define FL_SLOT_EMPTY 0U
#define FL_SLOT_USED  1U
#define FL_SLOT_DEL   2U

/* 可变数组；count/cap 为元素个数与容量 */
struct ShArray { uint32_t ref, count, cap; FLVal_T *items; };

/* 字典键值对槽；hash 预存 FNV-1a 值避免重哈希 */
typedef struct
{
    uint32_t hash;
    uint8_t  state;
    FLStr_T *key;
    FLVal_T  val;
} ShKV_T;
/* 可变字典；items 为连续槽块 */
struct ShDict { uint32_t ref, count, cap; ShKV_T *items; };

/* 集合槽；仅存键 */
typedef struct
{
    uint32_t hash;
    uint8_t  state;
    FLStr_T *item;
} ShSetSlot_T;
/* 可变集合；items 为连续槽块 */
struct ShSet { uint32_t ref, count, cap; ShSetSlot_T *items; };

/* 不可变元组；构造后只读共享 */
struct ShTuple { uint32_t ref, count; FLVal_T *items; };

/* ---------------- 值生命周期 ---------------- */

/**
 * @brief  重置值：释放堆引用后置为整数 0
 * @param  v: 目标值
 * @retval 无
 */
void FLVal_Reset(FLVal_T *v);

/**
 * @brief  清空值：释放堆引用后置为 nil
 * @param  v: 目标值
 * @retval 无
 */
void FLVal_Clear(FLVal_T *v);

/**
 * @brief  拷贝值：深拷贝标量，堆类型引用计数加一
 * @param  dst: 目标值（原有引用先释放）
 * @param  src: 源值
 * @retval 无
 */
void FLVal_Copy(FLVal_T *dst, const FLVal_T *src);

/**
 * @brief  将值设为字符串并接管其引用
 * @param  v: 目标值
 * @param  s: 字符串对象（引用所有权移入值）
 * @retval 无
 */
void FLVal_SetStr(FLVal_T *v, FLStr_T *s);

/**
 * @brief  取值的字符串表示
 * @param  v: 源值
 * @retval 新建的字符串对象（引用计数 1）；失败返回 NULL
 * @note   数组/字典/集合按 Felis 显示语法展开，元素递归转换。
 */
FLStr_T *FLVal_ToStr(FLVal_T *v);

/**
 * @brief  值的真值判断
 * @param  v: 目标值
 * @retval 真/假；nil、数值 0、空串、空集合为假，其余为真
 */
int FLVal_Truthy(const FLVal_T *v);

/**
 * @brief  值相等比较
 * @param  a: 比较值之一
 * @param  b: 比较值之一
 * @retval 相等返回非 0；类型不同按数值提升比较，集合类型递归比较
 */
int FLVal_Equal(const FLVal_T *a, const FLVal_T *b);

/* ---------------- 构造函数（返回引用计数为 1 的容器） ---------------- */

/**
 * @brief  新建空数组
 * @param  无
 * @retval 数组值；内存不足时 kind 为 NIL
 */
FLVal_T FLVal_MakeArray(void);

/**
 * @brief  新建空字典
 * @param  无
 * @retval 字典值；内存不足时 kind 为 NIL
 */
FLVal_T FLVal_MakeDict(void);

/**
 * @brief  新建空集合
 * @param  无
 * @retval 集合值；内存不足时 kind 为 NIL
 */
FLVal_T FLVal_MakeSet(void);

/**
 * @brief  新建定长元组
 * @param  count: 元素个数
 * @retval 元组值（元素未初始化，须随后逐一赋值）；内存不足时 kind 为 NIL
 */
FLVal_T FLVal_MakeTuple(uint32_t count);

/**
 * @brief  构造 nil 值
 * @param  无
 * @retval nil 值
 */
FLVal_T FLVal_MakeNil(void);

/**
 * @brief  FNV-1a 字符串哈希
 * @param  s: 内容指针
 * @param  len: 长度
 * @retval 哈希值
 * @note   dict/set 槽与 C 函数表共用，保证同一名称定位一致。
 */
uint32_t FLStr_Hash(const char *s, size_t len);

/* ---------------- 修改辅助函数 ---------------- */

/**
 * @brief  数组尾部追加元素
 * @param  a: 数组值
 * @param  item: 元素（引用所有权移入数组）
 * @retval 0 成功；扩容失败返回 -1
 */
int FLVal_ArrayPush(FLVal_T *a, const FLVal_T *item);

/**
 * @brief  字典写入键值对（存在则覆盖）
 * @param  d: 字典值
 * @param  key: 键文本
 * @param  val: 值（引用所有权移入字典）
 * @retval 0 成功；扩容或内存失败返回 -1
 */
int FLVal_DictSet(FLVal_T *d, const char *key, const FLVal_T *val);

/**
 * @brief  集合加入元素（已存在则忽略）
 * @param  s: 集合值
 * @param  item: 元素文本
 * @retval 0 成功；扩容或内存失败返回 -1
 */
int FLVal_SetAdd(FLVal_T *s, const char *item);

/**
 * @brief  数组按下标替换元素
 * @param  a: 数组对象
 * @param  idx: 下标（越界为未定义行为，调用方保证）
 * @param  val: 新值（引用所有权移入数组）
 * @retval 无
 */
void FLVal_ArraySetAt(FLArray_T *a, uint32_t idx, const FLVal_T *val);

/**
 * @brief  元组按下标替换元素（仅构造阶段使用）
 * @param  t: 元组对象
 * @param  idx: 下标
 * @param  val: 新值（引用所有权移入元组）
 * @retval 无
 */
void FLVal_TupleSetAt(FLTuple_T *t, uint32_t idx, const FLVal_T *val);

/* ---------------- 哈希查询辅助函数 ---------------- */

/**
 * @brief  字典按键取值
 * @param  d: 字典值
 * @param  key: 键文本
 * @param  out: 输出值（引用计数加一，调用方负责释放）
 * @retval 0 命中；未命中返回 -1
 */
int FLVal_DictGet(const FLVal_T *d, const char *key, FLVal_T *out);

/**
 * @brief  字典按键判断存在性
 * @param  d: 字典值
 * @param  key: 键文本
 * @retval 存在返回非 0
 */
int FLVal_DictHas(const FLVal_T *d, const char *key);

/**
 * @brief  字典按键删除
 * @param  d: 字典值
 * @param  key: 键文本
 * @retval 0 成功；未命中返回 -1
 * @note   删除槽记为墓碑，不收缩容量。
 */
int FLVal_DictDel(FLVal_T *d, const char *key);

/**
 * @brief  集合判断元素存在性
 * @param  s: 集合值
 * @param  item: 元素文本
 * @retval 存在返回非 0
 */
int FLVal_SetHas(const FLVal_T *s, const char *item);

/**
 * @brief  集合删除元素
 * @param  s: 集合值
 * @param  item: 元素文本
 * @retval 0 成功；未命中返回 -1
 */
int FLVal_SetDel(FLVal_T *s, const char *item);

/* ---------------- 通用索引读写与方法派发 ---------------- */

/**
 * @brief  通用索引读取 obj[key]
 * @param  obj: 目标值（数组/字典/集合/元组/字符串）
 * @param  key: 索引（数值或字符串）
 * @param  out: 输出值（引用计数加一）
 * @retval 0 成功；类型不支持或越界返回 -1
 */
int FLVal_Index(const FLVal_T *obj, const FLVal_T *key, FLVal_T *out);

/**
 * @brief  通用索引写入 obj[key] = val
 * @param  obj: 目标值（仅可变类型支持）
 * @param  key: 索引
 * @param  val: 新值（引用所有权移入目标）
 * @retval 0 成功；类型不支持或越界返回 -1
 */
int FLVal_IndexSet(FLVal_T *obj, const FLVal_T *key, const FLVal_T *val);

/**
 * @brief  通用方法派发 obj.name(args)
 * @param  obj: 接收者值
 * @param  name: 方法名（点分名优先路由到同名 C 函数）
 * @param  args: 参数数组
 * @param  argc: 参数个数
 * @param  out: 输出返回值
 * @retval 0 成功；方法不存在返回 -1
 */
int FLVal_Method(FLVal_T *obj, const char *name,
                 const FLVal_T *args, int argc, FLVal_T *out);

#ifdef __cplusplus
}
#endif
#endif /* __SH_VALUE_H */
