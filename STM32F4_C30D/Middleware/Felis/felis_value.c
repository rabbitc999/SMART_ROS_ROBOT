/**
 * @file felis_value.c
 * @brief Felis 分配器、引用计数字符串、值类型与集合方法的实现。
 *
 * 全部动态内存经 FELIS_MALLOC/FELIS_FREE 宏分配；默认走 C 库堆，
 * 经 FL_MemUsePool() 注册 TLSF 池后走池。堆上类型均为引用计数，
 * dict/set 采用开放寻址哈希表（墓碑删除，容量恒为 2 的幂）。
 */
#include "felis_value.h"
#include "../Allocator/pool.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

static ShAllocFn s_Alloc = NULL;
static ShFreeFn  s_Free = NULL;
static MemoryPool *s_Pool = NULL;

/**
 * @brief  默认分配函数：转发 C 库 malloc
 * @param  n: 请求字节数
 * @retval 内存指针；失败返回 NULL
 */
static void *DefaultAlloc(size_t n) { return malloc(n); }
/**
 * @brief  默认释放函数：转发 C 库 free
 * @param  p: 待释放指针
 * @retval 无
 */
static void DefaultFree(void *p) { free(p); }
/**
 * @brief  TLSF 池分配函数
 * @param  n: 请求字节数
 * @retval 内存指针（8 字节对齐）；失败返回 NULL
 */
static void *PoolAlloc(size_t n) { return memoryPoolAllocate(s_Pool, n, 8); }
/**
 * @brief  TLSF 池释放函数
 * @param  p: 待释放指针
 * @retval 无
 * @note   非本池指针会被 memoryPoolRelease 拒绝。
 */
static void PoolFree(void *p) { (void)memoryPoolRelease(s_Pool, p); }

/**
 * @brief  注册自定义分配/释放函数
 * @param  alloc: 分配函数
 * @param  freeFn: 释放函数
 * @retval 无
 * @note   两参数须成对提供；任一为 NULL 时回退 C 库堆并清空已注册的池。
 */
void FL_MemSet(ShAllocFn alloc, ShFreeFn freeFn)
{
    s_Pool = NULL;
    s_Alloc = (alloc && freeFn) ? alloc : DefaultAlloc;
    s_Free = (alloc && freeFn) ? freeFn : DefaultFree;
}
/**
 * @brief  将引擎堆切换到指定 TLSF 内存池
 * @param  pool: MemoryPool 指针；传 NULL 回退 C 库堆
 * @retval 无
 */
void FL_MemUsePool(void *pool)
{
    if (!pool) { FL_MemSet(NULL, NULL); return; }
    s_Pool = (MemoryPool *)pool;
    s_Alloc = PoolAlloc; s_Free = PoolFree;
}
/**
 * @brief  申请引擎内存（漏斗函数）
 * @param  bytes: 请求字节数，0 视为 1
 * @retval 内存指针；失败返回 NULL
 */
void *FL_MemAlloc(size_t bytes)
{
    ShAllocFn a = s_Alloc ? s_Alloc : DefaultAlloc;
    return a(bytes ? bytes : 1);
}
/**
 * @brief  释放引擎内存（漏斗函数）
 * @param  ptr: 待释放指针；NULL 直接忽略
 * @retval 无
 */
void FL_MemFree(void *ptr)
{
    ShFreeFn f = s_Free ? s_Free : DefaultFree;
    if (ptr) f(ptr);
}

/* ---------------- strings ---------------- */
/**
 * @brief  新建字符串对象
 * @param  s: 内容指针（可为 NULL）
 * @param  len: 长度；传 (size_t)-1 时按 strlen(s) 计算
 * @retval 引用计数为 1 的字符串对象；内存不足返回 NULL
 * @note   data 按实际长度尾随分配并保证 '\0' 结尾。
 */
FLStr_T *FLStr_New(const char *s, size_t len)
{
    FLStr_T *str;
    if (len == (size_t)-1) len = s ? strlen(s) : 0;
    str = (FLStr_T *)FELIS_MALLOC(sizeof(FLStr_T) + len);
    if (!str) return NULL;
    str->ref = 1; str->len = (uint32_t)len;
    if (len && s) memcpy(str->data, s, len);
    str->data[len] = '\0';
    return str;
}
/**
 * @brief  新建空字符串对象
 * @param  无
 * @retval 引用计数为 1 的空串对象
 */
FLStr_T *FLStr_Empty(void) { return FLStr_New("", 0); }
/**
 * @brief  字符串引用计数加一
 * @param  s: 字符串对象；NULL 安全
 * @retval 原指针（便于链式书写）
 */
FLStr_T *FLStr_Retain(FLStr_T *s) { if (s) s->ref++; return s; }
/**
 * @brief  字符串引用计数减一，归零即释放
 * @param  s: 字符串对象；NULL 安全
 * @retval 无
 */
void FLStr_Release(FLStr_T *s)
{
    if (!s) return;
    if (s->ref > 1) { s->ref--; return; }
    FELIS_FREE(s);
}

/* ---------------- 字符串哈希（FNV-1a） ---------------- */
/**
 * @brief  FNV-1a 字符串哈希
 * @param  s: 内容指针（NULL 返回 0）
 * @param  len: 长度
 * @retval 哈希值
 * @note   dict/set 槽与 C 函数表共用，保证同一名称定位一致。
 */
uint32_t FLStr_Hash(const char *s, size_t len)
{
    uint32_t h = 2166136261u;
    size_t i;
    if (s == NULL) return 0u;
    for (i = 0; i < len; i++)
    {
        h ^= (unsigned char)s[i];
        h *= 16777619u;
    }
    return h;
}

/* ---------------- 值生命周期 ---------------- */
/**
 * @brief  释放值的堆上引用（内部函数）
 * @param  v: 目标值
 * @retval 无
 * @note   容器引用计数归零时递归清空全部元素后释放存储。
 */
static void FLVal_ReleaseContainer(FLVal_T *v)
{
    uint32_t i;
    switch (v->kind)
    {
    case FELISV_STR:    FLStr_Release(v->str); break;
    case FELISV_ARRAY:
        if (v->arr && --v->arr->ref == 0)
        {
            for (i = 0; i < v->arr->count; i++) FLVal_Clear(&v->arr->items[i]);
            FELIS_FREE(v->arr->items); FELIS_FREE(v->arr);
        }
        break;
    case FELISV_DICT:
        if (v->dict && --v->dict->ref == 0)
        {
            for (i = 0; i < v->dict->cap; i++)
            {
                ShKV_T *kv = &v->dict->items[i];
                if (kv->state == FL_SLOT_USED)
                {
                    FLStr_Release(kv->key);
/**
                     * @brief  清空值：释放堆引用后置为 nil
                     * @param  v: 目标值
                     * @retval 无
                     */
                    FLVal_Clear(&kv->val);
                }
            }
            FELIS_FREE(v->dict->items); FELIS_FREE(v->dict);
        }
        break;
    case FELISV_SET:
        if (v->set && --v->set->ref == 0)
        {
            for (i = 0; i < v->set->cap; i++)
            {
                if (v->set->items[i].state == FL_SLOT_USED)
                    FLStr_Release(v->set->items[i].item);
            }
            FELIS_FREE(v->set->items); FELIS_FREE(v->set);
        }
        break;
    case FELISV_TUPLE:
        if (v->tuple && --v->tuple->ref == 0)
        {
            for (i = 0; i < v->tuple->count; i++) FLVal_Clear(&v->tuple->items[i]);
            FELIS_FREE(v->tuple->items); FELIS_FREE(v->tuple);
        }
        break;
    default: break;
    }
}

/**
 * @brief  重置值：清零后置为整数 0
 * @param  v: 目标值
 * @retval 无
 * @note   不释放原有堆引用，仅用于未持有引用的值。
 */
void FLVal_Reset(FLVal_T *v)
{
    memset(v, 0, sizeof(*v));
    v->kind = FELISV_INT;
}
/**
 * @brief  释放值持有的容器引用并重置为默认整数值
 * @note   与 FLVal_Reset 不同，会先释放堆容器引用。
 * @param  v 目标值
 * @retval 无
 */
void FLVal_Clear(FLVal_T *v)
{
    FLVal_ReleaseContainer(v);
    FLVal_Reset(v);
}
/**
 * @brief  拷贝值：标量深拷贝，堆类型引用计数加一
 * @param  dst: 目标值（原有引用先释放）
 * @param  src: 源值
 * @retval 无
 */
void FLVal_Copy(FLVal_T *dst, const FLVal_T *src)
{
    if (dst == src) return;
    FLVal_Clear(dst);
    *dst = *src;
    switch (src->kind)
    {
    case FELISV_STR:    if (dst->str) dst->str->ref++; break;
    case FELISV_ARRAY:  if (dst->arr) dst->arr->ref++; break;
    case FELISV_DICT:   if (dst->dict) dst->dict->ref++; break;
    case FELISV_SET:    if (dst->set) dst->set->ref++; break;
    case FELISV_TUPLE:  if (dst->tuple) dst->tuple->ref++; break;
    default: break;
    }
}
/**
 * @brief  将值设为字符串
 * @param  v: 目标值
 * @param  s: 字符串对象；NULL 时取共享空串
 * @retval 无
 * @note   内部持有引用，调用方不必额外 Retain。
 */
void FLVal_SetStr(FLVal_T *v, FLStr_T *s)
{
    FLVal_Clear(v);
    v->kind = FELISV_STR;
    v->str = s ? FLStr_Retain(s) : FLStr_Empty();
}

/**
 * @brief  取值的字符串表示
 * @param  v: 源值
 * @retval 新建的字符串对象（引用计数 1）；失败返回 NULL
 * @note   集合类型显示为摘要文本，标量按显示格式转换。
 */
FLStr_T *FLVal_ToStr(FLVal_T *v)
{
    char buf[128];
    switch (v->kind)
    {
    case FELISV_INT:   snprintf(buf, sizeof(buf), "%d", FELIS_INT_TO_I32(v->i)); return FLStr_New(buf, (size_t)-1);
    case FELISV_FLOAT: snprintf(buf, sizeof(buf), "%g", v->f); return FLStr_New(buf, (size_t)-1);
    case FELISV_STR:   return FLStr_Retain(v->str);
    case FELISV_ARRAY: return FLStr_New("[array]", (size_t)-1);
    case FELISV_DICT:  return FLStr_New("{dict}", (size_t)-1);
    case FELISV_SET:   return FLStr_New("{set}", (size_t)-1);
    case FELISV_TUPLE: return FLStr_New("(tuple)", (size_t)-1);
    case FELISV_NIL:   return FLStr_New("nil", (size_t)-1);
    default: return FLStr_Empty();
    }
}

/**
 * @brief  值的真值判断
 * @param  v: 目标值
 * @retval 真/假；nil、数值 0、空串、空集合为假
 */
int FLVal_Truthy(const FLVal_T *v)
{
    switch (v->kind)
    {
    case FELISV_INT: return !FELIS_INT_ISZERO(v->i);
    case FELISV_FLOAT: return v->f != 0.0f;
    case FELISV_STR: return v->str && v->str->len > 0;
    case FELISV_ARRAY: return v->arr && v->arr->count > 0;
    case FELISV_DICT: return v->dict && v->dict->count > 0;
    case FELISV_SET: return v->set && v->set->count > 0;
    case FELISV_TUPLE: return v->tuple && v->tuple->count > 0;
    case FELISV_NIL: return 0;
    default: return 0;
    }
}

/**
 * @brief  值相等比较
 * @param  a: 比较值之一
 * @param  b: 比较值之一
 * @retval 相等返回非 0；类型不同时按数值提升比较，
 *         容器类型按引用同一性比较
 */
int FLVal_Equal(const FLVal_T *a, const FLVal_T *b)
{
    if (a->kind != b->kind)
    {
        /* 数值跨类型比较 */
        if ((a->kind == FELISV_INT || a->kind == FELISV_FLOAT) &&
            (b->kind == FELISV_INT || b->kind == FELISV_FLOAT))
        {
            float x = (a->kind == FELISV_INT) ? (float)FELIS_INT_TO_I32(a->i) : a->f;
            float y = (b->kind == FELISV_INT) ? (float)FELIS_INT_TO_I32(b->i) : b->f;
            return x == y;
        }
        return 0;
    }
    switch (a->kind)
    {
    case FELISV_INT: return FELIS_INT_ISZERO(FELIS_INT_SUB(a->i, b->i));
    case FELISV_FLOAT: return a->f == b->f;
    case FELISV_STR:
        return a->str && b->str && a->str->len == b->str->len &&
               memcmp(a->str->data, b->str->data, a->str->len) == 0;
    case FELISV_ARRAY: return a->arr == b->arr;
    case FELISV_DICT: return a->dict == b->dict;
    case FELISV_SET: return a->set == b->set;
    case FELISV_TUPLE: return a->tuple == b->tuple;
    case FELISV_NIL: return 1; /* nil 与 nil 恒相等 */
    default: return 0;
    }
}

/* ---------------- 容器构造 ---------------- */
/**
 * @brief  新建空数组
 * @param  无
 * @retval 数组值；内存不足时 kind 回退为整数
 */
FLVal_T FLVal_MakeArray(void)
{
    FLVal_T v; FLVal_Reset(&v);
    v.kind = FELISV_ARRAY;
    v.arr = (FLArray_T *)FELIS_MALLOC(sizeof(FLArray_T));
    if (v.arr) { v.arr->ref=1; v.arr->count=0; v.arr->cap=0; v.arr->items=NULL; }
    else v.kind = FELISV_INT;
    return v;
}
/**
 * @brief  新建空字典
 * @param  无
 * @retval 字典值；内存不足时 kind 回退为整数
 */
FLVal_T FLVal_MakeDict(void)
{
    FLVal_T v; FLVal_Reset(&v);
    v.kind = FELISV_DICT;
    v.dict = (FLDict_T *)FELIS_MALLOC(sizeof(FLDict_T));
    if (v.dict) { v.dict->ref=1; v.dict->count=0; v.dict->cap=0; v.dict->items=NULL; }
    else v.kind = FELISV_INT;
    return v;
}
/**
 * @brief  新建空集合
 * @param  无
 * @retval 集合值；内存不足时 kind 回退为整数
 */
FLVal_T FLVal_MakeSet(void)
{
    FLVal_T v; FLVal_Reset(&v);
    v.kind = FELISV_SET;
    v.set = (FLSet_T *)FELIS_MALLOC(sizeof(FLSet_T));
    if (v.set) { v.set->ref=1; v.set->count=0; v.set->cap=0; v.set->items=NULL; }
    else v.kind = FELISV_INT;
    return v;
}
/**
 * @brief  新建定长元组
 * @param  count: 元素个数
 * @retval 元组值（元素初始化为整数 0）；内存不足时 kind 回退为整数
 */
FLVal_T FLVal_MakeTuple(uint32_t count)
{
    FLVal_T v; FLVal_Reset(&v);
    v.kind = FELISV_TUPLE;
    v.tuple = (FLTuple_T *)FELIS_MALLOC(sizeof(FLTuple_T));
    if (!v.tuple) { v.kind = FELISV_INT; return v; }
    v.tuple->ref = 1; v.tuple->count = count;
    v.tuple->items = (FLVal_T *)FELIS_MALLOC(sizeof(FLVal_T) * (count ? count : 1));
    if (!v.tuple->items) { FELIS_FREE(v.tuple); v.kind=FELISV_INT; return v; }
    { uint32_t i; for (i=0;i<count;i++) FLVal_Reset(&v.tuple->items[i]); }
    return v;
}

/**
 * @brief  构造 nil 值
 * @param  无
 * @retval nil 值
 */
FLVal_T FLVal_MakeNil(void)
{
    FLVal_T v;
    FLVal_Reset(&v);
    v.kind = FELISV_NIL;
    return v;
}

/* ---------------- 数组修改（连续存储块） ---------------- */
/**
 * @brief  数组容量倍增（内部函数）
 * @param  a: 数组对象
 * @retval 0 成功；内存不足返回 -1
 * @note   初始容量 4，每次翻倍；元素引用随内存整体迁移。
 */
static int growArr(FLArray_T *a)
{
    uint32_t nc = a->cap ? a->cap * 2 : 4;
    FLVal_T *p = (FLVal_T *)FELIS_MALLOC(sizeof(FLVal_T) * nc);
    if (!p) return -1;
    if (a->count) memcpy(p, a->items, sizeof(FLVal_T) * a->count);
    FELIS_FREE(a->items);
    a->items = p; a->cap = nc;
    return 0;
}
/**
 * @brief  数组尾部追加元素
 * @param  a: 数组值
 * @param  item: 元素（引用所有权移入数组）
 * @retval 0 成功；类型不符或扩容失败返回 -1
 */
int FLVal_ArrayPush(FLVal_T *a, const FLVal_T *item)
{
    if (a->kind != FELISV_ARRAY || !a->arr) return -1;
    if (a->arr->count >= a->arr->cap && growArr(a->arr) != 0) return -1;
    FLVal_Reset(&a->arr->items[a->arr->count]);
    FLVal_Copy(&a->arr->items[a->arr->count], item);
    a->arr->count++;
    return 0;
}
/**
 * @brief  数组按下标替换元素
 * @param  a: 数组对象
 * @param  idx: 下标（越界时忽略）
 * @param  val: 新值（引用所有权移入数组）
 * @retval 无
 */
void FLVal_ArraySetAt(FLArray_T *a, uint32_t idx, const FLVal_T *val)
{
    if (a && idx < a->count) FLVal_Copy(&a->items[idx], val);
}
/**
 * @brief  元组按下标替换元素（仅构造阶段使用）
 * @param  t: 元组对象
 * @param  idx: 下标（越界时忽略）
 * @param  val: 新值（引用所有权移入元组）
 * @retval 无
 */
void FLVal_TupleSetAt(FLTuple_T *t, uint32_t idx, const FLVal_T *val)
{
    if (t && idx < t->count) FLVal_Copy(&t->items[idx], val);
}

/* ---------------- hash table helpers ---------------- */
/* dict 与 set 均采用开放寻址加墓碑删除。槽为连续块，容量恒为 2 的幂，
 * 探测下标 = hash & (cap-1)。占用数与墓碑数之和超过容量 70% 时触发扩容。 */
#define FL_HASH_MIN_CAP 8U

/**
 * @brief  字典槽块惰性分配（内部函数）
 * @param  d: 字典对象
 * @retval 0 成功；内存不足返回 -1
 * @note   首次写入时分配 FL_HASH_MIN_CAP 个槽。
 */
static int dictEnsure(FLDict_T *d)
{
    uint32_t nc, i;
    ShKV_T *p;
    if (d->cap != 0U) return 0;
    nc = FL_HASH_MIN_CAP;
    p = (ShKV_T *)FELIS_MALLOC(sizeof(ShKV_T) * nc);
    if (!p) return -1;
    for (i = 0; i < nc; i++) { p[i].state = FL_SLOT_EMPTY; p[i].key = NULL; FLVal_Reset(&p[i].val); }
    d->items = p; d->cap = nc; d->count = 0;
    return 0;
}

/**
 * @brief  字典扩容重哈希（内部函数）
 * @param  d: 字典对象
 * @retval 0 成功；内存不足返回 -1
 * @note   容量翻倍，占用槽按预存哈希整体迁移；墓碑不迁移。
 */
static int dictRehash(FLDict_T *d)
{
    uint32_t nc = d->cap ? d->cap * 2U : FL_HASH_MIN_CAP;
    ShKV_T *p = (ShKV_T *)FELIS_MALLOC(sizeof(ShKV_T) * nc);
    uint32_t i, j;
    if (!p) return -1;
    for (j = 0; j < nc; j++) { p[j].state = FL_SLOT_EMPTY; p[j].key = NULL; FLVal_Reset(&p[j].val); }
    for (i = 0; i < d->cap; i++)
    {
        ShKV_T *src = &d->items[i];
        if (src->state != FL_SLOT_USED) continue;
        j = src->hash & (nc - 1U);
        while (p[j].state == FL_SLOT_USED) j = (j + 1U) & (nc - 1U);
        p[j] = *src; /* 键与值的所有权随槽整体迁移 */
    }
    FELIS_FREE(d->items);
    d->items = p; d->cap = nc;
    return 0;
}

/**
 * @brief  字典键探测（内部函数）
 * @param  d: 字典对象
 * @param  hash: 预存键哈希
 * @param  key: 键文本
 * @param  pSlot: 输出首个可复用槽下标（可为 NULL）
 * @retval 命中槽下标；未命中返回 -1
 * @note   线性探测越过墓碑时记录首个可复用槽，供插入使用。
 */
static int dictFind(const FLDict_T *d, uint32_t hash, const char *key, uint32_t *pSlot)
{
    uint32_t mask, idx, firstDel = (uint32_t)-1, probe = 0;
    if (!d || d->cap == 0U) { if (pSlot) *pSlot = (uint32_t)-1; return -1; }
    mask = d->cap - 1U;
    idx = hash & mask;
    while (probe++ < d->cap)
    {
        ShKV_T *kv = &d->items[idx];
        if (kv->state == FL_SLOT_EMPTY)
        {
            if (pSlot) *pSlot = (firstDel != (uint32_t)-1) ? firstDel : idx;
            return -1;
        }
        if (kv->state == FL_SLOT_DEL)
        {
            if (firstDel == (uint32_t)-1) firstDel = idx;
        }
        else if (kv->hash == hash && kv->key && strcmp(kv->key->data, key) == 0)
        {
            if (pSlot) *pSlot = idx;
            return (int)idx;
        }
        idx = (idx + 1U) & mask;
    }
    if (pSlot) *pSlot = (firstDel != (uint32_t)-1) ? firstDel : (hash & mask);
    return -1;
}

/**
 * @brief  字典写入键值对（存在则覆盖）
 * @param  d: 字典值
 * @param  key: 键文本
 * @param  val: 值（引用所有权移入字典）
 * @retval 0 成功；类型不符、扩容或内存失败返回 -1
 */
int FLVal_DictSet(FLVal_T *d, const char *key, const FLVal_T *val)
{
    uint32_t hash, slot;
    ShKV_T *kv;
    if (d->kind != FELISV_DICT || !d->dict || !key) return -1;
    if (dictEnsure(d->dict) != 0) return -1;
    hash = FLStr_Hash(key, strlen(key));
    if (dictFind(d->dict, hash, key, &slot) >= 0)
    {
        FLVal_Copy(&d->dict->items[slot].val, val);
        return 0;
    }
    /* 占用数与墓碑数之和超过容量 70% 时扩容 */
    if ((d->dict->count + 1U) * 10U > d->dict->cap * 7U)
    {
        if (dictRehash(d->dict) != 0) return -1;
        hash = FLStr_Hash(key, strlen(key));
        dictFind(d->dict, hash, key, &slot);
    }
    kv = &d->dict->items[slot];
    if (kv->state != FL_SLOT_USED) d->dict->count++;
    if (kv->state == FL_SLOT_EMPTY || kv->state == FL_SLOT_DEL)
    {
        if (kv->key) FLStr_Release(kv->key);
        kv->key = FLStr_New(key, (size_t)-1);
    }
    kv->hash = hash;
    kv->state = FL_SLOT_USED;
    FLVal_Copy(&kv->val, val);
    return 0;
}

/**
 * @brief  字典按键取值
 * @param  d: 字典值
 * @param  key: 键文本
 * @param  out: 输出值（引用计数加一，调用方负责释放）
 * @retval 0 命中；未命中或类型不符返回 -1
 */
int FLVal_DictGet(const FLVal_T *d, const char *key, FLVal_T *out)
{
    int slot;
    FLVal_Reset(out);
    if (!d || d->kind != FELISV_DICT || !d->dict || !key) return -1;
    slot = dictFind(d->dict, FLStr_Hash(key, strlen(key)), key, NULL);
    if (slot < 0) return -1;
    FLVal_Copy(out, &d->dict->items[slot].val);
    return 0;
}
/**
 * @brief  字典按键判断存在性
 * @param  d: 字典值
 * @param  key: 键文本
 * @retval 存在返回非 0
 */
int FLVal_DictHas(const FLVal_T *d, const char *key)
{
    if (!d || d->kind != FELISV_DICT || !d->dict || !key) return 0;
    return dictFind(d->dict, FLStr_Hash(key, strlen(key)), key, NULL) >= 0;
}
/**
 * @brief  字典按键删除
 * @param  d: 字典值
 * @param  key: 键文本
 * @retval 0 成功；未命中返回 -1
 * @note   槽记为墓碑，不收缩容量。
 */
int FLVal_DictDel(FLVal_T *d, const char *key)
{
    int slot;
    if (!d || d->kind != FELISV_DICT || !d->dict || !key) return -1;
    slot = dictFind(d->dict, FLStr_Hash(key, strlen(key)), key, NULL);
    if (slot < 0) return -1;
    d->dict->items[slot].state = FL_SLOT_DEL;
    FLStr_Release(d->dict->items[slot].key);
    d->dict->items[slot].key = NULL;
    FLVal_Clear(&d->dict->items[slot].val);
    d->dict->count--;
    return 0;
}

/* ---- 集合哈希表 ---- */
/**
 * @brief  集合槽块惰性分配（内部函数）
 * @param  s: 集合对象
 * @retval 0 成功；内存不足返回 -1
 */
static int setEnsure(FLSet_T *s)
{
    uint32_t nc, i;
    ShSetSlot_T *p;
    if (s->cap != 0U) return 0;
    nc = FL_HASH_MIN_CAP;
    p = (ShSetSlot_T *)FELIS_MALLOC(sizeof(ShSetSlot_T) * nc);
    if (!p) return -1;
    for (i = 0; i < nc; i++) { p[i].state = FL_SLOT_EMPTY; p[i].item = NULL; p[i].hash = 0; }
    s->items = p; s->cap = nc; s->count = 0;
    return 0;
}
/**
 * @brief  集合扩容重哈希（内部函数）
 * @param  s: 集合对象
 * @retval 0 成功；内存不足返回 -1
 */
static int setRehash(FLSet_T *s)
{
    uint32_t nc = s->cap ? s->cap * 2U : FL_HASH_MIN_CAP;
    ShSetSlot_T *p = (ShSetSlot_T *)FELIS_MALLOC(sizeof(ShSetSlot_T) * nc);
    uint32_t i, j;
    if (!p) return -1;
    for (j = 0; j < nc; j++) { p[j].state = FL_SLOT_EMPTY; p[j].item = NULL; p[j].hash = 0; }
    for (i = 0; i < s->cap; i++)
    {
        ShSetSlot_T *src = &s->items[i];
        if (src->state != FL_SLOT_USED) continue;
        j = src->hash & (nc - 1U);
        while (p[j].state == FL_SLOT_USED) j = (j + 1U) & (nc - 1U);
        p[j] = *src;
    }
    FELIS_FREE(s->items);
    s->items = p; s->cap = nc;
    return 0;
}
/**
 * @brief  集合元素探测（内部函数）
 * @param  s: 集合对象
 * @param  hash: 预存元素哈希
 * @param  item: 元素文本
 * @param  pSlot: 输出首个可复用槽下标（可为 NULL）
 * @retval 命中槽下标；未命中返回 -1
 */
static int setFind(const FLSet_T *s, uint32_t hash, const char *item, uint32_t *pSlot)
{
    uint32_t mask, idx, firstDel = (uint32_t)-1, probe = 0;
    if (!s || s->cap == 0U) { if (pSlot) *pSlot = (uint32_t)-1; return -1; }
    mask = s->cap - 1U;
    idx = hash & mask;
    while (probe++ < s->cap)
    {
        ShSetSlot_T *sl = &s->items[idx];
        if (sl->state == FL_SLOT_EMPTY)
        {
            if (pSlot) *pSlot = (firstDel != (uint32_t)-1) ? firstDel : idx;
            return -1;
        }
        if (sl->state == FL_SLOT_DEL)
        {
            if (firstDel == (uint32_t)-1) firstDel = idx;
        }
        else if (sl->hash == hash && sl->item && strcmp(sl->item->data, item) == 0)
        {
            if (pSlot) *pSlot = idx;
            return (int)idx;
        }
        idx = (idx + 1U) & mask;
    }
    if (pSlot) *pSlot = (firstDel != (uint32_t)-1) ? firstDel : (hash & mask);
    return -1;
}
/**
 * @brief  集合加入元素（已存在则忽略）
 * @param  s: 集合值
 * @param  item: 元素文本
 * @retval 0 成功；类型不符、扩容或内存失败返回 -1
 */
int FLVal_SetAdd(FLVal_T *s, const char *item)
{
    uint32_t hash, slot;
    ShSetSlot_T *sl;
    if (s->kind != FELISV_SET || !s->set || !item) return -1;
    if (setEnsure(s->set) != 0) return -1;
    hash = FLStr_Hash(item, strlen(item));
    if (setFind(s->set, hash, item, &slot) >= 0) return 0;
    if ((s->set->count + 1U) * 10U > s->set->cap * 7U)
    {
        if (setRehash(s->set) != 0) return -1;
        hash = FLStr_Hash(item, strlen(item));
        setFind(s->set, hash, item, &slot);
    }
    sl = &s->set->items[slot];
    if (sl->state != FL_SLOT_USED) s->set->count++;
    if (sl->state == FL_SLOT_EMPTY || sl->state == FL_SLOT_DEL)
    {
        if (sl->item) FLStr_Release(sl->item);
        sl->item = FLStr_New(item, (size_t)-1);
    }
    sl->hash = hash;
    sl->state = FL_SLOT_USED;
    return 0;
}
/**
 * @brief  集合判断元素存在性
 * @param  s: 集合值
 * @param  item: 元素文本
 * @retval 存在返回非 0
 */
int FLVal_SetHas(const FLVal_T *s, const char *item)
{
    if (!s || s->kind != FELISV_SET || !s->set || !item) return 0;
    return setFind(s->set, FLStr_Hash(item, strlen(item)), item, NULL) >= 0;
}
/**
 * @brief  集合删除元素
 * @param  s: 集合值
 * @param  item: 元素文本
 * @retval 0 成功；未命中返回 -1
 */
int FLVal_SetDel(FLVal_T *s, const char *item)
{
    int slot;
    if (!s || s->kind != FELISV_SET || !s->set || !item) return -1;
    slot = setFind(s->set, FLStr_Hash(item, strlen(item)), item, NULL);
    if (slot < 0) return -1;
    s->set->items[slot].state = FL_SLOT_DEL;
    FLStr_Release(s->set->items[slot].item);
    s->set->items[slot].item = NULL;
    s->set->count--;
    return 0;
}

/* ---------------- 索引访问 ---------------- */
/**
 * @brief  通用索引读取 obj[key]
 * @param  obj: 目标值（字符串/数组/元组/字典）
 * @param  key: 索引（数值下标或字符串键）
 * @param  out: 输出值（引用计数加一）
 * @retval 0 成功；类型不支持或越界返回 -1
 * @note   字符串索引返回单字符子串；字典键经文本化后查询。
 */
int FLVal_Index(const FLVal_T *obj, const FLVal_T *key, FLVal_T *out)
{
    FLVal_Reset(out);
    if (obj->kind == FELISV_STR)
    {
        int idx = (key->kind == FELISV_INT) ? (int)key->i : -1;
        if (idx < 0 || (uint32_t)idx >= (obj->str ? obj->str->len : 0)) return -1;
        {
            char ch[2]; ch[0] = obj->str->data[idx]; ch[1] = '\0';
            out->str = FLStr_New(ch, 1); out->kind = FELISV_STR;
        }
        return 0;
    }
    if (obj->kind == FELISV_ARRAY || obj->kind == FELISV_TUPLE)
    {
        int idx = (key->kind == FELISV_INT) ? (int)key->i : -1;
        uint32_t n = (obj->kind == FELISV_ARRAY) ? (obj->arr?obj->arr->count:0)
                                              : (obj->tuple?obj->tuple->count:0);
        const FLVal_T *src = NULL;
        if (idx < 0 || (uint32_t)idx >= n) return -1;
        src = (obj->kind == FELISV_ARRAY) ? &obj->arr->items[idx] : &obj->tuple->items[idx];
        FLVal_Copy(out, src);
        return 0;
    }
    if (obj->kind == FELISV_DICT)
    {
        FLStr_T *k = FLVal_ToStr((FLVal_T *)key);
        int r;
        if (!k) return -1;
        r = FLVal_DictGet(obj, k->data, out);
        FLStr_Release(k);
        return r;
    }
    return -1;
}

/**
 * @brief  通用索引写入 obj[key] = val
 * @param  obj: 目标值（仅数组/元组/字典可写）
 * @param  key: 索引（数值下标或字符串键）
 * @param  val: 新值（引用所有权移入目标）
 * @retval 0 成功；类型不支持或越界返回 -1
 * @note   字符串与集合不可写；字典键不存在时插入。
 */
int FLVal_IndexSet(FLVal_T *obj, const FLVal_T *key, const FLVal_T *val)
{
    if (!obj) return -1;
    if (obj->kind == FELISV_ARRAY || obj->kind == FELISV_TUPLE)
    {
        int idx = (key->kind == FELISV_INT) ? FELIS_INT_TO_I32(key->i) : -1;
        if (idx < 0) return -1;
        if (obj->kind == FELISV_ARRAY)
        {
            FLArray_T *a = obj->arr;
            if (!a || (uint32_t)idx >= a->count) return -1;
            FLVal_Copy(&a->items[idx], val);
            return 0;
        }
        else
        {
            FLTuple_T *t = obj->tuple;
            if (!t || (uint32_t)idx >= t->count) return -1;
            FLVal_Copy(&t->items[idx], val);
            return 0;
        }
    }
    if (obj->kind == FELISV_DICT)
    {
        FLStr_T *k = FLVal_ToStr((FLVal_T *)key);
        int r;
        if (!k) return -1;
        r = FLVal_DictSet(obj, k->data, val);
        FLStr_Release(k);
        return r;
    }
    return -1;
}

/* ---------------- 方法派发 ---------------- */
/**
 * @brief  值转整数（内部函数）
 * @param  v: 源值
 * @retval 整数值；非数值类型返回 0
 */
static int toInt(const FLVal_T *v) { return (v->kind==FELISV_INT)?(int)v->i:(v->kind==FELISV_FLOAT)?(int)v->f:0; }

/**
 * @brief  通用方法派发 obj.name(args)
 * @param  obj: 接收者值
 * @param  name: 方法名
 * @param  args: 参数数组
 * @param  argc: 参数个数
 * @param  out: 输出返回值
 * @retval 0 成功；接收者类型或方法名不支持返回 -1
 * @note   字符串支持 len/upper/lower/substr/find/contains/trim/split/tostr；
 *         数组支持 len/push/pop/get/contains/clear/join；字典支持
 *         len/set/get/has/del/keys/values；集合支持 len/add/has/remove；
 *         元组支持 len/get。
 */
int FLVal_Method(FLVal_T *obj, const char *name,
                 const FLVal_T *args, int argc, FLVal_T *out)
{
    FLVal_Reset(out);
    if (!obj || !name) return -1;

    /* ---- string methods ---- */
    if (obj->kind == FELISV_STR)
    {
        const char *s = obj->str ? obj->str->data : "";
        size_t n = obj->str ? obj->str->len : 0;
        if (strcmp(name,"len")==0) { out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32((int32_t)n); return 0; }
        if (strcmp(name,"upper")==0 || strcmp(name,"lower")==0)
        {
            size_t i; char *b = (char *)FELIS_MALLOC(n+1);
            if (!b) return -1;
            for (i=0;i<n;i++) b[i] = (strcmp(name,"upper")==0)?toupper((unsigned char)s[i]):tolower((unsigned char)s[i]);
            b[n]='\0'; out->str=FLStr_New(b,n); out->kind=FELISV_STR; FELIS_FREE(b); return 0;
        }
        if (strcmp(name,"substr")==0 && argc>=1)
        {
            int st=toInt(&args[0]); int ln=(argc>=2)?toInt(&args[1]):(int)n-st;
            if (st<0) st=0; if ((size_t)st>n) st=(int)n;
            if (ln<0) ln=0; if ((size_t)(st+ln)>n) ln=(int)n-st;
            out->str=FLStr_New(s+st,(size_t)ln); out->kind=FELISV_STR; return 0;
        }
        if ((strcmp(name,"find")==0 || strcmp(name,"contains")==0) && argc>=1)
        {
            FLStr_T *q=FLVal_ToStr((FLVal_T*)&args[0]); const char *p;
            if (!q) return -1;
            p = strstr(s,q->data);
            out->kind=FELISV_INT; out->i = FELIS_INT_FROM_I32(p ? (int32_t)(p-s) : (strcmp(name,"contains")==0?0:-1));
            FLStr_Release(q); return 0;
        }
        if (strcmp(name,"trim")==0)
        {
            size_t a=0,b=n;
            while (a<b && isspace((unsigned char)s[a])) a++;
            while (b>a && isspace((unsigned char)s[b-1])) b--;
            out->str=FLStr_New(s+a,b-a); out->kind=FELISV_STR; return 0;
        }
        if (strcmp(name,"split")==0)
        {
            const char *sep = (argc>=1 && args[0].kind==FELISV_STR && args[0].str)?args[0].str->data:" ";
            FLVal_T arr = FLVal_MakeArray(); FLVal_T piece; FLVal_Reset(&piece);
            size_t sl=strlen(sep); const char *p=s,*q;
            if (sl==0) { FLVal_Clear(&arr); return -1; }
            while ((q=strstr(p,sep))!=NULL)
            {
                FLVal_Clear(&piece);
                piece.str=FLStr_New(p,(size_t)(q-p)); piece.kind=FELISV_STR;
                FLVal_ArrayPush(&arr,&piece); p=q+sl;
            }
            FLVal_Reset(&piece); piece.str=FLStr_New(p,(size_t)-1); piece.kind=FELISV_STR;
            FLVal_ArrayPush(&arr,&piece); FLStr_Release(piece.str);
            *out=arr; return 0;
        }
        if (strcmp(name,"tostr")==0) { out->str=FLStr_Retain(obj->str); out->kind=FELISV_STR; return 0; }
        return -1;
    }

    /* ---- array methods ---- */
    if (obj->kind == FELISV_ARRAY)
    {
        FLArray_T *a=obj->arr;
        if (strcmp(name,"len")==0) { out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32((int32_t)(a?a->count:0)); return 0; }
        if (strcmp(name,"push")==0 && argc>=1) { int r=FLVal_ArrayPush(obj,&args[0]); out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32((r==0)?(int32_t)a->count:-1); return r; }
        if (strcmp(name,"pop")==0)
        {
            if (!a || a->count==0) return -1;
            FLVal_Copy(out,&a->items[a->count-1]);
            FLVal_Clear(&a->items[--a->count]);
            return 0;
        }
        if (strcmp(name,"get")==0 && argc>=1) return FLVal_Index(obj,&args[0],out);
        if (strcmp(name,"contains")==0 && argc>=1)
        {
            uint32_t i; for (i=0;i<a->count;i++) if (FLVal_Equal(&a->items[i],&args[0])) { out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32(1); return 0; }
            out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32(0); return 0;
        }
        if (strcmp(name,"clear")==0)
        {
            uint32_t i; if (a) for (i=0;i<a->count;i++) FLVal_Clear(&a->items[i]);
            if (a) a->count=0; out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32(0); return 0;
        }
        if (strcmp(name,"join")==0)
        {
            FLStr_T *sep=(argc>=1&&args[0].kind==FELISV_STR&&args[0].str)?args[0].str:FLStr_Empty();
            size_t total=0,i; char *b;
            for (i=0;i<a->count;i++){ FLStr_T *x=FLVal_ToStr(&a->items[i]); total+=x?x->len:0; FLStr_Release(x); }
            total += sep->len * (a->count? a->count-1:0);
            b=(char*)FELIS_MALLOC(total+1); if(!b) return -1;
            { size_t o=0; for(i=0;i<a->count;i++){ FLStr_T*x=FLVal_ToStr(&a->items[i]); if(x){memcpy(b+o,x->data,x->len);o+=x->len;FLStr_Release(x);} if(i+1<a->count&&sep->len){memcpy(b+o,sep->data,sep->len);o+=sep->len;} } b[o]='\0'; out->str=FLStr_New(b,o); out->kind=FELISV_STR; FELIS_FREE(b); }
            if (sep!=args[0].str) FLStr_Release(sep);
            return 0;
        }
        return -1;
    }

    /* ---- dict methods ---- */
    if (obj->kind == FELISV_DICT)
    {
        FLDict_T *d=obj->dict;
        if (strcmp(name,"len")==0) { out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32((int32_t)(d?d->count:0)); return 0; }
        if (strcmp(name,"set")==0 && argc>=2)
        {
            FLStr_T *k=FLVal_ToStr((FLVal_T*)&args[0]); int r;
            if(!k) return -1; r=FLVal_DictSet(obj,k->data,&args[1]); FLStr_Release(k);
            out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32((r==0)?(int32_t)d->count:-1); return r;
        }
        if (strcmp(name,"get")==0 && argc>=1) return FLVal_Index(obj,&args[0],out);
        if (strcmp(name,"has")==0 && argc>=1)
        {
            FLStr_T *k=FLVal_ToStr((FLVal_T*)&args[0]); int found;
            if(!k) return -1;
            found=FLVal_DictHas(obj,k->data);
            FLStr_Release(k); out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32(found); return 0;
        }
        if (strcmp(name,"del")==0 && argc>=1)
        {
            FLStr_T *k=FLVal_ToStr((FLVal_T*)&args[0]); int r;
            if(!k) return -1;
            r=FLVal_DictDel(obj,k->data);
            FLStr_Release(k); out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32(r==0?1:0); return r;
        }
        if (strcmp(name,"keys")==0 || strcmp(name,"values")==0)
        {
            FLVal_T arr=FLVal_MakeArray(); uint32_t i; FLVal_T item;
            for(i=0;i<(d?d->cap:0);i++)
            {
                ShKV_T *kv=&d->items[i];
                if(kv->state!=FL_SLOT_USED) continue;
                FLVal_Reset(&item);
                if(strcmp(name,"keys")==0){item.kind=FELISV_STR;item.str=FLStr_Retain(kv->key);}
                else FLVal_Copy(&item,&kv->val);
                FLVal_ArrayPush(&arr,&item); FLVal_Clear(&item);
            }
            *out=arr; return 0;
        }
        return -1;
    }

    /* ---- set methods ---- */
    if (obj->kind == FELISV_SET)
    {
        FLSet_T *s=obj->set;
        if (strcmp(name,"len")==0) { out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32((int32_t)(s?s->count:0)); return 0; }
        if (strcmp(name,"add")==0 && argc>=1)
        {
            FLStr_T *k=FLVal_ToStr((FLVal_T*)&args[0]); int r;
            if(!k) return -1; r=FLVal_SetAdd(obj,k->data); FLStr_Release(k);
            out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32((r==0)?(int32_t)s->count:-1); return r;
        }
        if (strcmp(name,"has")==0 && argc>=1)
        {
            FLStr_T *k=FLVal_ToStr((FLVal_T*)&args[0]); int found;
            if(!k) return -1;
            found=FLVal_SetHas(obj,k->data);
            FLStr_Release(k); out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32(found); return 0;
        }
        if (strcmp(name,"remove")==0 && argc>=1)
        {
            FLStr_T *k=FLVal_ToStr((FLVal_T*)&args[0]); int r;
            if(!k) return -1;
            r=FLVal_SetDel(obj,k->data);
            FLStr_Release(k); out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32(r==0?1:0); return r;
        }
        return -1;
    }

    /* ---- tuple methods ---- */
    if (obj->kind == FELISV_TUPLE)
    {
        if (strcmp(name,"len")==0) { out->kind=FELISV_INT; out->i=FELIS_INT_FROM_I32((int32_t)(obj->tuple?obj->tuple->count:0)); return 0; }
        if (strcmp(name,"get")==0 && argc>=1) return FLVal_Index(obj,&args[0],out);
        return -1;
    }
    return -1;
}
