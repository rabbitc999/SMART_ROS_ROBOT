/*  固定缓冲区上的内存池分配器（TLSF）。
 *
 *  TLSF：两级隔离适配（Two-Level Segregated Fit）
 *
 *  按 TLSF 论文（Masmano/Ripoll/Crespo/Real, ECRTS 2004）与 TLSF 2.0 的块头压缩
 *  思路实现。选它是因为约束正好对得上：固定缓冲区、分配释放都要 O(1)、
 *  每块只留一个小块头、不能把大块切碎导致后续大请求拿不到连续空间。
 *
 *    - 每个块只有 8 字节块头（32 位目标）：物理前邻指针 + 大小，大小低 2 位放标志；
 *    - 空闲块的两个链指针存在它自己的载荷里，使用中的块完全不占这部分；
 *    - 一级 12 档 × 二级 32 格，两级位图定位，32 个二级细分把内部碎片压到约 3%。
 *
 *  池内布局（capacity 是 16 向下取整后的大小）：
 *
 *      storage                                                  storage+capacity
 *        |                                                              |
 *        v                                                              v
 *        +------------------+------------------+ ... +------------+---------+
 *        | 块头 | 载荷       | 块头 | 载荷       |     | 块头 | 载荷 | 哨兵块头 |
 *        +------------------+------------------+ ... +------------+---------+
 *        ^                                      ^                  ^
 *        首块（整池空闲时是一整块）              某个空闲块          大小 0、使用中
 *
 *  尾部哨兵块头的作用：让 PoolBlockNext() 永远有落点，代码里不必到处判越界。
 */

#include "pool.h"
#include <string.h>

/* 空链 / 无效偏移的哨兵。TLSF 分支的链表用真实指针，不用这个值；
 * 线性分支的 freeHead 初始化为它，表示「还没开始切块」。 */
#define POOL_NONE ((size_t)-1)

/**
 * @brief 校验对齐量是否是 2 的幂。
 * @param alignment 待检查的对齐量，0 视为非法。
 * @return 合法返回非零，非法返回 0。
 */
static int PoolValidAlignment(size_t alignment)
{
    return alignment && !(alignment & (alignment - 1));
}

/**
 * @brief 判断地址是否落在池的存储范围内。
 *
 * 只做区间判定，不保证该地址是某次分配的起点，也不解引用它。
 * 释放与重分配前先用它做第一道闸门，避免拿外部地址去反算块头。
 *
 * @param pool 池句柄。
 * @param pointer 待检查地址。
 * @return 在 [storage, storage + capacity) 之内返回非零。
 */
int memoryPoolOwns(const MemoryPool *pool, const void *pointer)
{
    uintptr_t address, start;

    if (!pool || !pool->storage || !pointer) return 0;
    address = (uintptr_t)pointer;
    start = (uintptr_t)pool->storage;
    return address >= start && (address - start) < pool->capacity;
}

/* 块头。低 2 位标志寄生在 size 里，于是 32 位目标上整块头只有 8 字节。 */
typedef struct PoolBlock
{
    struct PoolBlock *prevPhys;  /* 物理相邻的前一块；仅 PREV_FREE 置位时可信 */
    size_t size;                 /* 块大小（含本块头），低 2 位是标志 */
} PoolBlock;

#define POOL_BLOCK_FREE      ((size_t)1) /* 本块空闲 */
#define POOL_BLOCK_PREV_FREE ((size_t)2) /* 物理前邻空闲 */
#define POOL_BLOCK_FLAGS     ((size_t)3)
#define POOL_BLOCK_OVERHEAD  ((size_t)sizeof(PoolBlock))
/* 空闲块要在自己的载荷里放下两个链指针，所以最小块比块头大。 */
#define POOL_BLOCK_MIN       ((size_t)(sizeof(PoolBlock) + 2u * sizeof(void *)))

/* 分配粒度：32 位目标取 8 字节（保证 double / uint64_t 对齐），64 位宿主取 16 字节。 */
#if UINTPTR_MAX > 0xFFFFFFFFUL
#define POOL_ALIGN_LOG2 4u
#else
#define POOL_ALIGN_LOG2 3u
#endif
#define POOL_ALIGNMENT ((size_t)1 << POOL_ALIGN_LOG2)
/* 块头必须正好等于分配粒度，否则「块首对齐」推不出「载荷对齐」。 */
typedef char PoolBlockSizeCheck[(sizeof(PoolBlock) == POOL_ALIGNMENT) ? 1 : -1];

/* 二级细分位宽与一级起点：小于 POOL_SMALL_BLOCK 的算小块，按粒度逐档落格。 */
#define POOL_SL_LOG2    5u
#define POOL_FL_SHIFT   (POOL_SL_LOG2 + POOL_ALIGN_LOG2)
#define POOL_SMALL_BLOCK ((size_t)1 << POOL_FL_SHIFT)
/* 池容量的可表示上限：再大就会把 fl 索引顶出一级表。init 用它做入口检查。 */
#define POOL_MAX_CAPACITY ((size_t)1 << (MEMORY_POOL_FL_COUNT + POOL_FL_SHIFT - 1))

/* --- 块头访问器：读写都走这几个，flag 与 size 的位运算只出现在这里 --- */

/** @brief 取块大小（屏蔽掉低 2 位标志）。 @param block 块头。 @return 整块字节数。 */
static size_t PoolBlockSize(const PoolBlock *block) { return block->size & ~POOL_BLOCK_FLAGS; }

/**
 * @brief 改块大小，保留原有标志位。
 * @param block 块头。
 * @param size 新大小（必须已是粒度的整数倍，且不含标志）。
 */
static void PoolBlockSetSize(PoolBlock *block, size_t size)
{
    block->size = size | (block->size & POOL_BLOCK_FLAGS);
}

/** @brief 本块是否空闲。 @param block 块头。 @return 空闲返回非零。 */
static int PoolBlockIsFree(const PoolBlock *block) { return (block->size & POOL_BLOCK_FREE) != 0; }

/**
 * @brief 设置 / 清除「本块空闲」标志。
 * @param block 块头。
 * @param on 非零表示置位。
 */
static void PoolBlockSetFree(PoolBlock *block, int on)
{
    block->size = on ? (block->size | POOL_BLOCK_FREE) : (block->size & ~POOL_BLOCK_FREE);
}

/** @brief 物理前邻是否空闲。 @param block 块头。 @return 前邻空闲返回非零。 */
static int PoolBlockPrevIsFree(const PoolBlock *block) { return (block->size & POOL_BLOCK_PREV_FREE) != 0; }

/**
 * @brief 设置 / 清除「物理前邻空闲」标志。
 * @param block 块头。
 * @param on 非零表示置位。
 */
static void PoolBlockSetPrevFree(PoolBlock *block, int on)
{
    block->size = on ? (block->size | POOL_BLOCK_PREV_FREE) : (block->size & ~POOL_BLOCK_PREV_FREE);
}

/**
 * @brief 块头之后就是载荷，返回载荷首址。
 * @param block 块头。
 * @return 载荷指针。
 */
static unsigned char *PoolBlockData(PoolBlock *block) { return (unsigned char *)block + sizeof(PoolBlock); }

/**
 * @brief 由载荷首址反推块头。
 * @param pointer 分配时返回给调用方的地址。
 * @return 块头指针（调用前必须已确认它是合法的分配起点）。
 */
static PoolBlock *PoolBlockFromData(void *pointer)
{
    return (PoolBlock *)((unsigned char *)pointer - sizeof(PoolBlock));
}

/**
 * @brief 物理相邻的下一块。
 * @param block 块头。
 * @return 下一块块头；本块是最后一块时指向尾部哨兵。
 */
static PoolBlock *PoolBlockNext(const PoolBlock *block)
{
    return (PoolBlock *)((unsigned char *)block + PoolBlockSize(block));
}

/**
 * @brief 空闲块载荷的首字，存「下一个空闲块」指针。
 * @param block 必须处于空闲状态，否则这两个字属于调用方数据。
 * @return 链指针的地址。
 */
static PoolBlock **PoolLinkNext(PoolBlock *block) { return (PoolBlock **)PoolBlockData(block); }

/**
 * @brief 空闲块载荷的第二个字，存「上一个空闲块」指针。
 * @param block 必须处于空闲状态。
 * @return 链指针的地址。
 */
static PoolBlock **PoolLinkPrev(PoolBlock *block)
{
    return (PoolBlock **)(PoolBlockData(block) + sizeof(void *));
}

/* --- 位运算：两级索引的定位与扫描都靠这两个 --- */

/** @brief 最高置位下标（0 基），参数必须非 0。 */
static int PoolBitHigh(size_t value)
{
#if defined(__GNUC__) || defined(__clang__)
#if UINTPTR_MAX > 0xFFFFFFFFUL
    return 63 - (int)__builtin_clzll((unsigned long long)value);
#else
    /* Cortex-M4 上 __builtin_clz 直接出 CLZ 指令，别用 clzll 引 64 位序列。 */
    return 31 - (int)__builtin_clz((unsigned int)value);
#endif
#else
    int index = -1;
    while (value) { value >>= 1; ++index; }
    return index;
#endif
}

/** @brief 最低置位下标，参数必须非 0。 */
static int PoolBitLow(size_t value)
{
#if defined(__GNUC__) || defined(__clang__)
#if UINTPTR_MAX > 0xFFFFFFFFUL
    return (int)__builtin_ctzll((unsigned long long)value);
#else
    return (int)__builtin_ctz((unsigned int)value);
#endif
#else
    int index = 0;
    while (!(value & 1u)) { value >>= 1; ++index; }
    return index;
#endif
}

/**
 * @brief 把块大小映射到（一级, 二级）槽位。
 *
 * 小块（< POOL_SMALL_BLOCK）全部落在 fl = 0，按粒度逐档细分；
 * 大块先取最高位定 fl，再用最高位之后的 5 位定 sl。
 *
 * @param size 块大小，非 0。
 * @param fl 输出：一级下标。
 * @param sl 输出：二级下标。
 */
static void PoolMappingInsert(size_t size, int *fl, int *sl)
{
    if (size < POOL_SMALL_BLOCK)
    {
        *fl = 0;
        *sl = (int)(size >> POOL_ALIGN_LOG2);
    }
    else
    {
        const int high = PoolBitHigh(size);
        *sl = (int)((size >> (high - (int)POOL_SL_LOG2)) ^ MEMORY_POOL_SL_COUNT);
        *fl = high - (int)(POOL_FL_SHIFT - 1u);
    }
}

/**
 * @brief 找「够用」的槽位：先按请求大小向上取整到本档，避免落到刚好不够的格子。
 *
 * 取整幅度不足一格，因此只会把请求抬到同级或高一格；抬到高一格时本档最后一格会被
 * 整体跳过，那种情况由 PoolFindExactInClass() 兜底。
 *
 * @param size 请求大小。
 * @param fl 输出：一级下标。
 * @param sl 输出：二级下标。
 */
static void PoolMappingSearch(size_t size, int *fl, int *sl)
{
    if (size >= POOL_SMALL_BLOCK)
    {
        const size_t round = ((size_t)1 << (PoolBitHigh(size) - POOL_SL_LOG2)) - 1u;
        size += round;
    }
    PoolMappingInsert(size, fl, sl);
}

/**
 * @brief 把空闲块挂进对应槽位（头插），并置位两级位图。
 * @param pool 池句柄。
 * @param block 待挂入的空闲块。
 */
static void PoolInsertBlock(MemoryPool *pool, PoolBlock *block)
{
    int fl = 0, sl = 0;
    PoolBlock *head;

    PoolMappingInsert(PoolBlockSize(block), &fl, &sl);
    head = (PoolBlock *)pool->freeLists[fl][sl];
    *PoolLinkNext(block) = head;
    *PoolLinkPrev(block) = NULL;
    if (head) *PoolLinkPrev(head) = block;
    pool->freeLists[fl][sl] = block;
    pool->flBitmap |= (uint32_t)1 << fl;
    pool->slBitmap[fl] |= (uint32_t)1 << sl;
    PoolBlockSetFree(block, 1);
}

/**
 * @brief 把空闲块从槽位上摘下来，一并清掉空掉的位图位。
 * @param pool 池句柄。
 * @param block 已在某个槽位里的空闲块。
 */
static void PoolRemoveBlock(MemoryPool *pool, PoolBlock *block)
{
    int fl = 0, sl = 0;
    PoolBlock *next, *prev;

    PoolMappingInsert(PoolBlockSize(block), &fl, &sl);
    next = *PoolLinkNext(block);
    prev = *PoolLinkPrev(block);
    if (!prev)
        pool->freeLists[fl][sl] = next;
    else
        *PoolLinkNext(prev) = next;
    if (next) *PoolLinkPrev(next) = prev;
    if (!pool->freeLists[fl][sl])
    {
        pool->slBitmap[fl] &= ~((uint32_t)1 << sl);
        if (!pool->slBitmap[fl]) pool->flBitmap &= ~((uint32_t)1 << fl);
    }
    PoolBlockSetFree(block, 0);
}

/**
 * @brief 两级位图定位一个够大的空闲块（不摘链）。
 *
 * 先在本档内找 sl 及其以上的非空格；本档没有就跳到更高档的最低非空位图。
 * 返回的块一定不小于 size（取整搜索保证档位下界 ≥ size）。
 *
 * @param pool 池句柄。
 * @param size 需要的块大小（含块头）。
 * @return 空闲块指针；找不到返回 NULL。
 */
static PoolBlock *PoolFindBlock(MemoryPool *pool, size_t size)
{
    int fl = 0, sl = 0;
    uint32_t slMap, flMap;

    PoolMappingSearch(size, &fl, &sl);
    if (fl >= (int)MEMORY_POOL_FL_COUNT) return NULL;
    slMap = pool->slBitmap[fl] & (~(uint32_t)0 << sl);
    if (!slMap)
    {
        if (fl + 1 >= (int)MEMORY_POOL_FL_COUNT)
            flMap = 0;
        else
            flMap = pool->flBitmap & (~(uint32_t)0 << (fl + 1));
        if (!flMap) return NULL;
        fl = PoolBitLow(flMap);
        slMap = pool->slBitmap[fl];
        if (!slMap) return NULL;
    }
    sl = PoolBitLow(slMap);
    return (PoolBlock *)pool->freeLists[fl][sl];
}

/**
 * @brief 记一笔活动占用（口径：含块头与内部碎片）。
 * @param pool 池句柄。
 * @param size 本次分配的整块大小。
 */
static void PoolAccountAlloc(MemoryPool *pool, size_t size)
{
    pool->stats.liveBytes += size;
    ++pool->stats.liveBlocks;
    ++pool->stats.totalBlocks;
    if (pool->stats.liveBytes > pool->stats.peakBytes) pool->stats.peakBytes = pool->stats.liveBytes;
}

/**
 * @brief 把一块切成「正好 size 用 + 余下空闲」，余量不够一块就整块给出。
 *
 * 调用前 block 必须已从空闲表摘下。余量不足 POOL_BLOCK_MIN 时整块交出，
 * 此时要把它后面那块的 PREV_FREE 清掉（因为后邻的物理前邻现在是「使用中」）。
 *
 * @param pool 池句柄。
 * @param block 待切的块。
 * @param size 切出去的整块大小，必须 ≤ 当前块大小。
 */
static void PoolSplitBlock(MemoryPool *pool, PoolBlock *block, size_t size)
{
    const size_t total = PoolBlockSize(block);
    PoolBlock *next = PoolBlockNext(block); /* 改 size 之前算好 */

    if (total - size >= POOL_BLOCK_MIN)
    {
        PoolBlock *rest = (PoolBlock *)((unsigned char *)block + size);
        rest->prevPhys = block;
        rest->size = total - size;
        /* 余下那块的物理前邻是刚切出去、正在用的那块，所以 PREV_FREE 必须是 0。 */
        PoolBlockSetPrevFree(rest, 0);
        PoolBlockSetSize(block, size);
        PoolBlockSetFree(block, 0);
        next->prevPhys = rest;
        PoolBlockSetPrevFree(next, 1);
        PoolInsertBlock(pool, rest);
        return;
    }
    PoolBlockSetPrevFree(next, 0);
}

/**
 * @brief 兜底：在本格子里逐块找第一个够大的。
 *
 * 取整搜索会把「请求大小所在一档的上半段」整个跳过去（为了避免给出不够大的块），
 * 而该格子里可能正好有够大的块——池整体空闲时就是这种情况：一整块 65520 字节的
 * 空闲块落在最高档最后一个格子，任何接近满容量的请求取整后都会跳到上一档，
 * 于是明明放得下却返回 NULL。正常路径不会走到这里，只有取整搜索落空时才扫一遍，
 * 因此常见分配仍是 O(1)。
 */
static PoolBlock *PoolFindExactInClass(MemoryPool *pool, size_t size)
{
    int fl = 0, sl = 0;
    PoolBlock *block;

    PoolMappingInsert(size, &fl, &sl);
    if (fl >= (int)MEMORY_POOL_FL_COUNT) return NULL;
    if ((pool->slBitmap[fl] & ((uint32_t)1 << sl)) == 0) return NULL;
    for (block = (PoolBlock *)pool->freeLists[fl][sl]; block; block = *PoolLinkNext(block))
        if (PoolBlockSize(block) >= size) return block;
    return NULL;
}

/**
 * @brief 摘下一个够大的空闲块。
 *
 * 先走正常的取整搜索；落空时再扫一遍请求大小自己所在的那一格。
 *
 * @param pool 池句柄。
 * @param size 需要的块大小（含块头）。
 * @return 已摘链的空闲块；空间不足返回 NULL。
 */
static PoolBlock *PoolTakeBlock(MemoryPool *pool, size_t size)
{
    PoolBlock *block = PoolFindBlock(pool, size);

    if (!block) block = PoolFindExactInClass(pool, size);
    if (!block) return NULL;
    PoolRemoveBlock(pool, block);
    return block;
}

/**
 * @brief 校验 pointer 确实是池内某一块的载荷起点。
 *
 * 三道校验：对齐与范围、块大小是否落在块记录的合法区间、物理前邻是否真的
 * 「跨一步」踩到本块。最后一条是替代「每块存回指」的关键——内部指针、已合并的
 * 旧指针、以及别人家的地址都会在这里对不上。
 *
 * @param pool 池句柄。
 * @param pointer 待校验地址。
 * @param sizeOut 可选输出：整块大小（含块头）。
 * @return 合法返回块指针，非法返回 NULL。
 */
static PoolBlock *PoolLookupBlock(const MemoryPool *pool, void *pointer, size_t *sizeOut)
{
    size_t offset, size;
    PoolBlock *block, *prev;

    if (!memoryPoolOwns(pool, pointer)) return NULL;
    offset = (size_t)((unsigned char *)pointer - pool->storage);
    if (offset < POOL_BLOCK_OVERHEAD || (offset % POOL_ALIGNMENT)) return NULL; /* 内部指针 */
    block = PoolBlockFromData(pointer);
    size = PoolBlockSize(block);
    if (size < POOL_BLOCK_MIN || (size % POOL_ALIGNMENT) || offset + size > pool->capacity) return NULL;
    /* 块头的物理前邻必须真的「跨一步」踩到本块：内部指针或已合并的旧指针
     * 在这里就对不上，不用为每块多存一个回指。首块的 offset 正好等于块头大小。 */
    if (offset != POOL_BLOCK_OVERHEAD)
    {
        prev = block->prevPhys;
        if (!prev || (unsigned char *)prev < pool->storage || PoolBlockNext(prev) != block) return NULL;
    }
    if (sizeOut) *sizeOut = size;
    return block;
}

/**
 * @brief 在调用方缓冲区上初始化池。
 *
 * 缓冲区首址会先按分配粒度向上对齐，容量相应向下取整；随后把整块可用空间
 * 当成一个空闲块挂进两级表，并在末尾写一个「大小 0、使用中」的哨兵块头。
 * 反复对同一句柄调用是安全的（会先清零句柄），但会把原有分配全部丢弃。
 *
 * @param pool 池句柄。
 * @param storage 缓冲区首址，不能为空。
 * @param capacity 字节数。
 * @return 容量足够且落在两级表覆盖范围内返回非零。
 */
int memoryPoolInit(MemoryPool *pool, void *storage, size_t capacity)
{
    uintptr_t start, aligned;
    size_t skipped, rawCapacity = capacity;
    PoolBlock *first, *last;

    if (!pool) return 0;
    memset(pool, 0, sizeof(*pool));
    pool->freeHead = POOL_NONE;
    if (!storage) return 0;
    start = (uintptr_t)storage;
    if (start > UINTPTR_MAX - (POOL_ALIGNMENT - 1)) return 0;
    aligned = (start + (POOL_ALIGNMENT - 1)) & ~(uintptr_t)(POOL_ALIGNMENT - 1);
    skipped = (size_t)(aligned - start);
    if (capacity < skipped) return 0;
    capacity = (capacity - skipped) & ~(POOL_ALIGNMENT - 1);
    /* 至少要放得下一块空闲块，外加尾部哨兵块头。 */
    if (capacity < POOL_BLOCK_MIN + POOL_BLOCK_OVERHEAD) return 0;
    /* 超出两级表的覆盖范围就拒绝，否则插入空闲块时会越界写 slBitmap。 */
    if (capacity >= POOL_MAX_CAPACITY) return 0;

    pool->storage = (unsigned char *)aligned;
    pool->capacity = capacity;
    pool->rawStorage = storage;
    pool->rawCapacity = rawCapacity;

    first = (PoolBlock *)pool->storage;
    first->prevPhys = NULL;
    first->size = capacity - POOL_BLOCK_OVERHEAD;
    PoolBlockSetFree(first, 1);
    PoolBlockSetPrevFree(first, 0);
    /* 尾部哨兵：大小 0、使用中，于是「算下一块」永远有落点，不用到处判越界。 */
    last = PoolBlockNext(first);
    last->prevPhys = first;
    last->size = POOL_BLOCK_PREV_FREE;
    PoolInsertBlock(pool, first);
    return 1;
}

/**
 * @brief 从池里分配一块内存。
 *
 * 块头随块一起给出，返回的是块头之后、已经 8 字节对齐的载荷地址。
 * 分配只保证 POOL_ALIGNMENT 对齐；alignment 超过它直接拒绝，不做特例。
 *
 * @param pool 池句柄。
 * @param bytes 请求字节数，0 按 1 处理。
 * @param alignment 二的幂次对齐量，不得超过 POOL_ALIGNMENT。
 * @return 载荷地址；空间不足或参数非法返回 NULL。
 */
void *memoryPoolAllocate(MemoryPool *pool, size_t bytes, size_t alignment)
{
    size_t want;
    PoolBlock *block;

    if (!pool || !pool->storage || !PoolValidAlignment(alignment)) return NULL;
    if (!bytes) bytes = 1;
    if (bytes > pool->capacity) return NULL;
    /* 池只保证 POOL_ALIGNMENT 字节对齐：块头正好一个粒度，载荷紧跟在块头后面。
     * 更宽的对齐这一层不做，由调用方自己缓冲。 */
    if (alignment > POOL_ALIGNMENT) return NULL;

    want = (bytes + POOL_BLOCK_OVERHEAD + POOL_ALIGNMENT - 1) & ~(POOL_ALIGNMENT - 1);
    if (want < POOL_BLOCK_MIN) want = POOL_BLOCK_MIN;
    block = PoolTakeBlock(pool, want);
    if (!block) return NULL;
    /* 兜底：取到的块必须真的够大。分档算术若出错，宁可分配失败也不能把一个不够大的
     * 块切出去 —— 那会在 PoolSplitBlock 里让 total - size 下溢，直接把相邻块头写坏。 */
    if (PoolBlockSize(block) < want)
    {
        PoolInsertBlock(pool, block);
        return NULL;
    }
    PoolSplitBlock(pool, block, want);
    PoolAccountAlloc(pool, PoolBlockSize(block));
    return PoolBlockData(block);
}

/**
 * @brief 归还一块内存，并与相邻空闲块合并。
 *
 * 先校验它是合法分配起点且没有重复释放，再依次尝试与后邻、前邻合并，
 * 最后把合并结果挂回两级表。因为合并就发生在释放的这一刻，池不会积累
 * 「两个相邻空闲块各挂一边」的碎片。
 *
 * @param pool 池句柄。
 * @param pointer 分配时返回的地址。
 * @return 是有效分配起点且释放成功返回非零；重复释放、内部指针、外部地址返回 0。
 */
int memoryPoolRelease(MemoryPool *pool, void *pointer)
{
    PoolBlock *block, *next;
    size_t size;

    if (!pool || !pool->storage || !pointer) return 0;
    block = PoolLookupBlock(pool, pointer, &size);
    if (!block) return 0;
    if (PoolBlockIsFree(block)) return 0; /* 重复释放 */
    pool->stats.liveBytes -= size;
    --pool->stats.liveBlocks;

    next = PoolBlockNext(block);
    if (PoolBlockIsFree(next))
    {
        PoolRemoveBlock(pool, next);
        PoolBlockSetSize(block, size + PoolBlockSize(next));
    }
    if (PoolBlockPrevIsFree(block))
    {
        PoolBlock *prev = block->prevPhys;
        if (prev && (unsigned char *)prev >= pool->storage)
        {
            PoolRemoveBlock(pool, prev);
            PoolBlockSetSize(prev, PoolBlockSize(prev) + PoolBlockSize(block));
            block = prev;
        }
    }
    next = PoolBlockNext(block);
    next->prevPhys = block;
    PoolBlockSetPrevFree(next, 1);
    PoolInsertBlock(pool, block);
    return 1;
}

/**
 * @brief 取一块已分配内存的可写容量（载荷大小）。
 * @param pool 池句柄。
 * @param pointer 分配时返回的地址。
 * @return 载荷字节数；pointer 不是有效分配起点、或指向空闲块时返回 0。
 */
static size_t PoolPayloadSize(const MemoryPool *pool, void *pointer)
{
    PoolBlock *block;
    size_t size;

    block = PoolLookupBlock(pool, pointer, &size);
    if (!block || PoolBlockIsFree(block)) return 0;
    return size - POOL_BLOCK_OVERHEAD;
}

/**
 * @brief 调整一块内存的大小。
 *
 * 两种实现都按「新分配 + 拷贝 + 释放旧块」来做（池内没有就地伸缩的路径）。
 * 失败时旧块原样保留，调用方的数据不会丢；字节数为 0 等价于释放并返回 NULL。
 *
 * @param pool 池句柄。
 * @param pointer 旧地址；为 NULL 时等价于直接分配。
 * @param bytes 新字节数。
 * @param alignment 新块对齐量。
 * @return 新地址；失败返回 NULL（旧块仍有效）。
 */
void *memoryPoolReallocate(MemoryPool *pool, void *pointer, size_t bytes, size_t alignment)
{
    size_t available, copy;
    void *result;

    if (!pool || !pointer) return memoryPoolAllocate(pool, bytes, alignment);
    if (!bytes)
    {
        memoryPoolRelease(pool, pointer);
        return NULL;
    }
    available = PoolPayloadSize(pool, pointer);
    if (!available) return NULL; /* 不是分配起点 */
    result = memoryPoolAllocate(pool, bytes, alignment);
    if (!result) return NULL; /* 旧块原样保留 */
    copy = (available < bytes) ? available : bytes;
    memcpy(result, pointer, copy);
    memoryPoolRelease(pool, pointer);
    return result;
}

/**
 * @brief 收池：保存统计，把整块输入缓冲区清零，句柄复位。
 *
 * 只在没有活动分配时才执行，否则返回 0 且不改动任何状态——这条前置检查是
 * 「会话复用」的前提：计数器与缓冲区必须同时归零，否则下一轮拿到脏数据。
 * 清零走 volatile 指针，避免被优化掉。
 *
 * @param pool 池句柄。
 * @param stats 可选输出：收池前的统计。
 * @return 成功返回非零；还有活动块返回 0。
 */
int memoryPoolFinish(MemoryPool *pool, MemoryPoolStats *stats)
{
    size_t i;
    volatile unsigned char *buffer;

    if (!pool || !pool->storage || pool->stats.liveBlocks) return 0;
    if (stats) *stats = pool->stats;
    buffer = (volatile unsigned char *)pool->rawStorage;
    for (i = 0; i < pool->rawCapacity; ++i) buffer[i] = 0;
    memset(pool, 0, sizeof(*pool));
    pool->freeHead = POOL_NONE;
    return 1;
}
