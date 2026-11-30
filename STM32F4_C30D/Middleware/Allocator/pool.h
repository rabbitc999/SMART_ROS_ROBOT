#ifndef MEMORY_POOL_H
#define MEMORY_POOL_H

#include <stddef.h>
#include <stdint.h>

/* 固定缓冲区上的内存池分配器：TLSF（两级隔离适配）。
 *
 * 移植自 Lepus 工程 source/allocator/lepus_pool.c / lepus_pool.h，接口名沿用本工程的
 * memoryPool* / MemoryPool，调用点（Middleware/Command 的运行时）不需要改动。
 *
 * 为什么用 TLSF 而不是「首次适配 + 空闲链表」：
 *   - 只在调用方给的固定缓冲区上工作，不向系统要内存，元数据不占用堆；
 *   - 分配与释放都是 O(1)（两级位图定位 + 定长双向链表），不随块数增长；
 *   - 每块只有一个块头，空闲链指针放在空闲块自己的载荷里，使用中的块不吃这部分；
 *   - 32 个二级细分把大块的内部碎片压到约 3%，不像首次适配那样把大块切碎。
 *   上一版（HareParse 的 pool.c 语义）每块要 48 字节块头外加 8 字节回指，
 *   在 64 KiB 这种小池子里，几十个小对象的管理开销就能吃掉可观比例。
 *
 * 与 Lepus 原版的差异：
 *   1. 去掉宿主堆接口 memoryHeapAllocate / memoryHeapRelease —— 本模块只做固定池，
 *      不在 MCU 上引入 malloc；
 *   2. 一级空闲表档数从 32 裁到 MEMORY_POOL_FL_COUNT（见下），句柄占用从约 4 KiB
 *      降到约 1.5 KiB。memoryPoolInit() 会拒绝超出覆盖范围的容量，不会越界写表；
 *   3. 原版注释里的「块头 16 字节 / 载荷 16 字节对齐」是按 64 位宿主写的。
 *      本工程是 32 位目标，块头 8 字节、分配粒度 8 字节，载荷对齐保证 8 字节，
 *      double / uint64_t 这类 8 字节对象对齐是满足的。更宽的对齐这一层不做，
 *      调用方传大于对齐量的 alignment 会直接被拒（返回 NULL）。
 *
 * 单线程：池本身不带锁。本工程所有分配都发生在主循环（前台）里，
 * 中断里没有任何调用点，因此不需要临界区。
 */

/* 底层实现选择：编译期决定，用 -DMEMORY_POOL_TYPE=... 覆盖，缺省 TLSF。
 *
 *   MEMORY_POOL_LINKED = 1（缺省）
 *       TLSF：块头 8 字节，两级位图 + 空闲双向链表定位，分配/释放 O(1)，
 *       释放时立即合并相邻空闲块。释放过的地址可以再分配出去。
 *   MEMORY_POOL_LINEAR = 2
 *       线性（bump）分配：只向后切块，释放只把块记成墓碑，地址到重置前不复用。
 *       适合「地址一旦给出就不再复用」的排查场景，代价是长循环占用只增不减。 */
#define MEMORY_POOL_LINKED 1
#define MEMORY_POOL_LINEAR 2
#ifndef MEMORY_POOL_TYPE
#define MEMORY_POOL_TYPE MEMORY_POOL_LINKED
#endif
#if (MEMORY_POOL_TYPE != MEMORY_POOL_LINKED) && (MEMORY_POOL_TYPE != MEMORY_POOL_LINEAR)
#error "MEMORY_POOL_TYPE 只能是 MEMORY_POOL_LINKED 或 MEMORY_POOL_LINEAR"
#endif

/* TLSF 的两级索引规模。一级 12 档 × 二级 32 格。
 * 32 位目标下覆盖到 512 KiB 的池（每档跨 2 倍，12 档 + 一级起点 7 位），
 * 64 位宿主上覆盖到 1 MiB。当前命令竞技场是 64 KiB，余量足够；
 * 真要开更大的池，把这里改大并同步 memoryPoolInit() 的范围检查即可。 */
#define MEMORY_POOL_FL_COUNT 12
#define MEMORY_POOL_SL_COUNT 32

/* 下面这一段必须用 extern "C"：本模块用 C 编译，而调用点 cmd_runtime.cpp 是 C++。
 * 少了这个包装，C++ 那边会按 C++ 规则修饰符号名（memoryPoolInit(MemoryPool*, void*, unsigned int)），
 * 链接时报 L6218E: Undefined symbol，看起来像"函数没实现"，其实名字对不上。 */
#ifdef __cplusplus
extern "C"
{
#endif

/** @brief 池统计；字节数含块头与块内碎片。 */
typedef struct MemoryPoolStats
{
    size_t liveBytes;   /* 活动块占用字节数（含块头与内部碎片） */
    size_t liveBlocks;  /* 活动块数 */
    size_t peakBytes;   /* liveBytes 的历史峰值 */
    size_t totalBlocks; /* 累计分配次数 */
} MemoryPoolStats;

/** @brief 调用方拥有存储的分配池句柄。 */
typedef struct MemoryPool
{
    void *rawStorage;        /* 调用方缓冲区的原始地址 */
    size_t rawCapacity;      /* 调用方声明的容量 */
    unsigned char *storage;  /* 对齐后的池起点 */
    size_t capacity;         /* 对齐后的池容量 */
    size_t freeHead;         /* 仅线性模式使用：bump 游标；TLSF 模式不使用 */
    MemoryPoolStats stats;   /* 统计 */
#if MEMORY_POOL_TYPE == MEMORY_POOL_LINKED
    /* TLSF 的两级空闲表与位图。放在句柄里，于是句柄可以随 arena 一起静态分配。 */
    void *freeLists[MEMORY_POOL_FL_COUNT][MEMORY_POOL_SL_COUNT];
    uint32_t flBitmap;                          /* 一级位图：哪些档有空格 */
    uint32_t slBitmap[MEMORY_POOL_FL_COUNT];    /* 二级位图：每档里哪些格子非空 */
#endif
} MemoryPool;

/** @brief 在调用方缓冲区上初始化池。
 * @param pool 池句柄。
 * @param storage 缓冲区首址，不能为空。
 * @param capacity 字节数；首址会先按池对齐量向上对齐，容量按对齐量向下取整。
 * @return 容量足够且范围可表示返回非零。 */
int memoryPoolInit(MemoryPool *pool, void *storage, size_t capacity);

/** @brief 分配一块内存。
 * @param pool 池句柄。
 * @param bytes 字节数，0 按 1 处理。
 * @param alignment 二的幂次对齐量，不得超过池的对齐量。
 * @return 池内地址；空间不足或参数非法返回 NULL。 */
void *memoryPoolAllocate(MemoryPool *pool, size_t bytes, size_t alignment);

/** @brief 归还池内的一块内存，TLSF 模式合并相邻空闲块。
 * @param pool 池句柄。
 * @param pointer 分配时返回的地址。
 * @return 是有效分配起点且未重复释放返回非零。 */
int memoryPoolRelease(MemoryPool *pool, void *pointer);

/** @brief 判断地址是否落在池的存储范围内（不保证是分配起点）。
 * @param pool 池句柄。
 * @param pointer 待检查地址。
 * @return 在范围内返回非零。 */
int memoryPoolOwns(const MemoryPool *pool, const void *pointer);

/** @brief 调整一块内存的大小；失败时旧块保持不变，字节数为 0 等价于释放。
 * @param pool 池句柄。
 * @param pointer 旧地址或 NULL（等价于直接分配）。
 * @param bytes 新字节数。
 * @param alignment 新块对齐量。
 * @return 新地址；失败返回 NULL（旧块仍有效）。 */
void *memoryPoolReallocate(MemoryPool *pool, void *pointer, size_t bytes, size_t alignment);

/** @brief 无活动分配时保存统计并把整块输入缓冲区清零。
 * @param pool 池句柄。
 * @param stats 统计输出，可为 NULL。
 * @return 还有活动块时返回 0，不做任何改动。 */
int memoryPoolFinish(MemoryPool *pool, MemoryPoolStats *stats);

#ifdef __cplusplus
}
#endif

#endif
