#include "bsp_fifo.h"

/**
  * @brief  初始化FIFO
  * @param  fifo FIFO结构体指针
  * @param  buffer 数据缓冲区指针
  * @param  elementSize 每个元素的大小（字节）
  * @param  elementCount 元素数量
  */
void FIFO_Init(FIFO_T *fifo, uint8_t *buffer, uint32_t elementSize, uint32_t elementCount)
{
    fifo->buffer = buffer;
    atomic_store(&fifo->start, 0);
    atomic_store(&fifo->end, 0);
    fifo->size = elementCount * elementSize + 1; /* 多分配一个位置以区分空和满 */
    fifo->esize = elementSize;
    fifo->count = elementCount;
}

/**
  * @brief  获取FIFO总大小
  * @param  fifo FIFO结构体指针
  * @retval FIFO总大小(元素个数)
  */
uint32_t FIFO_GetCapacity(FIFO_T *fifo)
{
    return fifo->count;
}

/**
  * @brief  获取FIFO中元素数量
  * @param  fifo FIFO结构体指针
  * @retval 当前元素数量
  */
uint32_t FIFO_GetLength(FIFO_T *fifo)
{
    uint32_t start = atomic_load(&fifo->start);
    uint32_t end = atomic_load(&fifo->end);
    return (end - start + fifo->size) % fifo->size / fifo->esize;
}

/**
  * @brief  检查FIFO是否为空
  * @param  fifo FIFO结构体指针
  * @retval 1-空，0-非空
  */
uint32_t FIFO_IsEmpty(FIFO_T *fifo)
{
    uint32_t start = atomic_load(&fifo->start);
    uint32_t end = atomic_load(&fifo->end);
    return end == start;
}

/**
  * @brief  获取FIFO剩余空间
  * @param  fifo FIFO结构体指针
  * @retval 剩余可存储元素数量
  */
uint32_t FIFO_GetRemain(FIFO_T *fifo)
{
    uint32_t start = atomic_load(&fifo->start);
    uint32_t end = atomic_load(&fifo->end);
    uint32_t usedBytes = (end - start + fifo->size) % fifo->size;
    uint32_t freeBytes = (fifo->size - usedBytes - 1);
    return freeBytes / fifo->esize;
}

/**
  * @brief  检查FIFO是否已满
  * @param  fifo FIFO结构体指针
  * @retval 1-满，0-未满
  */
uint32_t FIFO_IsFull(FIFO_T *fifo)
{
    return FIFO_GetRemain(fifo) == 0;
}

/**
  * @brief  向FIFO批量写入多个元素
  * @param  fifo FIFO结构体指针
  * @param  element 要添加的元素数组指针
  * @param  count 要添加的元素数量
  * @retval 操作状态码
  */
uint8_t FIFO_WriteBuffer(FIFO_T *fifo, void *element, uint32_t count)
{
    if (count == 0) { return FIFO_OK; }

    uint32_t currentEnd, currentStart, requiredEnd;

    do
    {
        currentEnd = atomic_load(&fifo->end);
        currentStart = atomic_load(&fifo->start);
        requiredEnd = (currentEnd + count * fifo->esize) % fifo->size;

        uint32_t available = (currentStart - currentEnd - 1 + fifo->size) % fifo->size;
        if (available < count * fifo->esize)
        {
            return FIFO_ERROR_SIZE;
        }
    } while (!atomic_compare_exchange_weak(&fifo->end, &currentEnd, requiredEnd));

    atomic_thread_fence(memory_order_release);
    for (uint32_t i = 0; i < fifo->esize * count; i++)
    {
        fifo->buffer[(currentEnd + i) % fifo->size] = *((uint8_t *)element + i);
    }

    return FIFO_OK;
}

/**
  * @brief  从FIFO批量读取多个元素
  * @param  fifo FIFO结构体指针
  * @param  element 存储获取元素的数组指针(传入NULL只移除不拷贝)
  * @param  count 要获取的元素数量
  * @retval 实际读取的元素数量
  */
uint32_t FIFO_ReadBuffer(FIFO_T *fifo, void *element, uint32_t count)
{
    if (count == 0) { return 0; }

    uint32_t currentStart, currentEnd, requiredStart, actualCount;

    do
    {
        currentStart = atomic_load(&fifo->start);
        currentEnd = atomic_load(&fifo->end);

        uint32_t available = (currentEnd - currentStart + fifo->size) % fifo->size / fifo->esize;
        if (available == 0)
        {
            return 0;
        }

        actualCount = (available < count) ? available : count;

        if (element != NULL)
        {
            for (uint32_t i = 0; i < fifo->esize * actualCount; i++)
            {
                *((uint8_t *)element + i) = fifo->buffer[(currentStart + i) % fifo->size];
            }
        }

        requiredStart = (currentStart + actualCount * fifo->esize) % fifo->size;
    } while (!atomic_compare_exchange_weak(&fifo->start, &currentStart, requiredStart));

    return actualCount;
}

/**
  * @brief  查看FIFO中的多个元素（不移除）
  * @param  fifo FIFO结构体指针
  * @param  element 存储查看元素的数组指针
  * @param  index 起始索引
  * @param  count 要查看的元素数量
  * @retval 实际查看的元素数量
  */
uint32_t FIFO_GetBuffer(FIFO_T *fifo, void *element, uint32_t index, uint32_t count)
{
    if (count == 0) { return 0; }

    uint32_t start = atomic_load(&fifo->start);
    uint32_t end = atomic_load(&fifo->end);
    uint32_t available = (end - start + fifo->size) % fifo->size / fifo->esize;

    if (index >= available) { return 0; }

    uint32_t actualCount = (available - index < count) ? (available - index) : count;
    uint32_t ptr = start + index;

    for (uint32_t i = 0; i < actualCount * fifo->esize; i++)
    {
        *((uint8_t *)element + i) = fifo->buffer[ptr];
        ptr = (ptr + 1) % fifo->size;
    }

    return actualCount;
}

/**
  * @brief  移动FIFO中的多个元素（删除count个元素后再添加count个元素）
  * @param  fifo FIFO结构体指针
  * @param  element 存储移动的数组指针
  * @param  count 要移动的元素数量
  * @retval 实际移动的元素数量
  */
uint32_t FIFO_MoveBuffer(FIFO_T *fifo, void *element, uint32_t count)
{
    if (count == 0) { return 0; }

    uint32_t currentStart, currentEnd, requiredStart, requiredEnd, available;

    do
    {
        currentStart = atomic_load(&fifo->start);
        currentEnd = atomic_load(&fifo->end);
        available = (currentEnd - currentStart + fifo->size) % fifo->size / fifo->esize;
        if (available < count)
        {
            return 0;
        }

        requiredEnd = (currentEnd + count * fifo->esize) % fifo->size;
        requiredStart = (currentStart + count * fifo->esize) % fifo->size;

        if (!atomic_compare_exchange_weak(&fifo->end, &currentEnd, requiredEnd))
        {
            continue;
        }

        atomic_thread_fence(memory_order_release);
        if (element != NULL)
        {
            for (uint32_t i = 0; i < fifo->esize * count; i++)
            {
                fifo->buffer[(currentEnd + i) % fifo->size] = *((uint8_t *)element + i);
            }
        }

        if (atomic_compare_exchange_weak(&fifo->start, &currentStart, requiredStart))
        {
            return count;
        }
        else
        {
            atomic_store(&fifo->end, currentEnd);
            return 0;
        }
    } while (true);
}

/**
  * @brief  写入数据或移动元素（队列满时覆盖最旧数据）
  * @param  fifo FIFO结构体指针
  * @param  element 要写入的元素数组指针
  * @param  count 要写入的元素数量
  * @retval 实际写入的元素数量
  */
uint32_t FIFO_WriteOrMove(FIFO_T *fifo, void *element, uint32_t count)
{
    if (count == 0) { return 0; }

    uint32_t currentEnd, currentStart, requiredEnd, availableSpace, actualCount = count;

    do
    {
        currentEnd = atomic_load(&fifo->end);
        currentStart = atomic_load(&fifo->start);

        availableSpace = (currentStart - currentEnd - 1 + fifo->size) % fifo->size;
        uint32_t requiredBytes = count * fifo->esize;

        if (availableSpace >= requiredBytes)
        {
            requiredEnd = (currentEnd + requiredBytes) % fifo->size;
            if (atomic_compare_exchange_weak(&fifo->end, &currentEnd, requiredEnd))
            {
                atomic_thread_fence(memory_order_release);
                for (uint32_t i = 0; i < requiredBytes; i++)
                {
                    fifo->buffer[(currentEnd + i) % fifo->size] = *((uint8_t *)element + i);
                }
                return count;
            }
            continue;
        }
        else
        {
            uint32_t currentLength = (currentEnd - currentStart + fifo->size) % fifo->size / fifo->esize;
            if (currentLength < count)
            {
                actualCount = currentLength;
            }

            uint32_t requiredStart = (currentStart + actualCount * fifo->esize) % fifo->size;
            requiredEnd = (currentEnd + actualCount * fifo->esize) % fifo->size;

            if (atomic_compare_exchange_weak(&fifo->end, &currentEnd, requiredEnd))
            {
                atomic_thread_fence(memory_order_release);
                for (uint32_t i = 0; i < actualCount * fifo->esize; i++)
                {
                    fifo->buffer[(currentEnd + i) % fifo->size] = *((uint8_t *)element + i);
                }

                if (atomic_compare_exchange_weak(&fifo->start, &currentStart, requiredStart))
                {
                    return actualCount;
                }
                else
                {
                    atomic_store(&fifo->end, currentEnd);
                    return 0;
                }
            }
        }
    } while (true);
}

/**
  * @brief  KMP算法前缀函数(Partial Match Table)
  * @param  pattern 模式串
  * @param  patternSize 模式串长度
  * @param  lps 输出的前缀表数组
  */
static void FIFO_KmpComputeLps(const uint8_t *pattern, uint32_t patternSize, uint32_t *lps)
{
    if (pattern == NULL || lps == NULL || patternSize == 0)
    {
        return;
    }

    uint32_t len = 0;
    lps[0] = 0;

    uint32_t i = 1;
    while (i < patternSize)
    {
        if (pattern[i] == pattern[len])
        {
            len++;
            lps[i] = len;
            i++;
        }
        else
        {
            if (len != 0)
            {
                len = lps[len - 1];
            }
            else
            {
                lps[i] = 0;
                i++;
            }
        }
    }
}

/**
  * @brief  查找FIFO中是否包含指定的字节序列
  * @param  fifo FIFO结构体指针
  * @param  pattern 要查找的字节序列
  * @param  patternSize 字节序列长度
  * @retval FIFO_FIND / FIFO_NOT_FIND
  * @note   基于 FIFO 状态快照进行搜索，保证并发安全；前缀表使用栈上缓冲区，避免动态内存
  */
uint32_t FIFO_IsContains(FIFO_T *fifo, const void *pattern, uint32_t patternSize)
{
    static uint32_t s_LpsBuffer[FIFO_CONTAINS_MAX_PATTERN];

    if (fifo == NULL || pattern == NULL || patternSize == 0 || patternSize > FIFO_CONTAINS_MAX_PATTERN)
    {
        return FIFO_NOT_FIND;
    }

    uint32_t startSnap = atomic_load(&fifo->start);
    uint32_t endSnap = atomic_load(&fifo->end);
    uint32_t sizeSnap = fifo->size;
    uint32_t esizeSnap = fifo->esize;
    uint32_t lengthBytes = (endSnap - startSnap + sizeSnap) % sizeSnap;

    if (lengthBytes < patternSize)
    {
        return FIFO_NOT_FIND;
    }

    const uint8_t *patternBytes = (const uint8_t *)pattern;

    /* 单字节模式：朴素搜索 */
    if (patternSize == 1)
    {
        for (uint32_t i = 0; i < lengthBytes; i++)
        {
            if (fifo->buffer[(startSnap + i) % sizeSnap] == patternBytes[0])
            {
                return FIFO_FIND;
            }
        }
        return FIFO_NOT_FIND;
    }

    FIFO_KmpComputeLps(patternBytes, patternSize, s_LpsBuffer);

    uint32_t i = 0; /* 缓冲区中的当前位置 */
    uint32_t j = 0; /* 模式串中的当前位置 */

    while (i < lengthBytes)
    {
        if (fifo->buffer[(startSnap + i) % sizeSnap] == patternBytes[j])
        {
            i++;
            j++;
        }

        if (j == patternSize)
        {
            return FIFO_FIND;
        }
        else if (i < lengthBytes && fifo->buffer[(startSnap + i) % sizeSnap] != patternBytes[j])
        {
            if (j != 0)
            {
                j = s_LpsBuffer[j - 1];
            }
            else
            {
                i++;
            }
        }
    }

    (void)esizeSnap;
    return FIFO_NOT_FIND;
}

/**
  * @brief  清空FIFO
  * @param  fifo FIFO结构体指针
  */
void FIFO_Clear(FIFO_T *fifo)
{
    atomic_exchange(&fifo->end, 0);
    atomic_store(&fifo->start, 0);
}
