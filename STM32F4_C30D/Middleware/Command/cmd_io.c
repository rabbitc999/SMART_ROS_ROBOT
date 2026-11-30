/**
 * @file cmd_io.c
 * @brief stdout / stderr 双缓冲实现，不依赖任何板级头文件
 *
 * 每个串口通道各有一组固定缓冲：stdout 512 字节、stderr 256 字节。
 * 单次 printf 先格式化到 256 字节的暂存行，再追加到对应缓冲区；
 * 缓冲区满时静默截断，保留零结尾。
 */
#include "cmd_io.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define CMD_IO_LINE_SIZE 256U
#define CMD_IO_CAPTURE_SIZE 256U

typedef struct __CmdIOChannel_T
{
    char     stdoutBuf[CMD_IO_STDOUT_SIZE];
    uint32_t stdoutLen;
    char     stderrBuf[CMD_IO_STDERR_SIZE];
    uint32_t stderrLen;
    char     line[CMD_IO_LINE_SIZE];
    char     captureBuf[CMD_IO_CAPTURE_SIZE];
    uint32_t captureLen;
    uint8_t  capturing;
} CmdIOChannel_T;

static CmdIOChannel_T s_IOChannels[CMD_IO_COM_COUNT];
static CmdIOSink_T    s_IOSink = NULL;

/** @brief 取通道控制块，越界串口号直接返回 NULL。 */
static CmdIOChannel_T *CMD_IO_Channel(uint16_t comX)
{
    if (comX >= (uint16_t)CMD_IO_COM_COUNT)
    {
        return NULL;
    }
    return &s_IOChannels[comX];
}

/** @brief 追加字节到定长缓冲，满则截断并保留结尾零。 */
static void CMD_IO_Append(char *pBuffer, uint32_t capacity, uint32_t *pLength,
                          const char *pData, uint32_t length)
{
    uint32_t room;

    if ((pBuffer == NULL) || (pLength == NULL) || (pData == NULL))
    {
        return;
    }
    if (*pLength >= capacity)
    {
        return;
    }
    room = capacity - *pLength - 1U;
    if (room > length)
    {
        room = length;
    }
    memcpy(pBuffer + *pLength, pData, room);
    *pLength += room;
    pBuffer[*pLength] = '\0';
}

void CMD_IO_Init(CmdIOSink_T sink)
{
    uint32_t index;

    s_IOSink = sink;
    for (index = 0U; index < (uint32_t)CMD_IO_COM_COUNT; index++)
    {
        s_IOChannels[index].stdoutLen = 0U;
        s_IOChannels[index].stderrLen = 0U;
        s_IOChannels[index].stdoutBuf[0] = '\0';
        s_IOChannels[index].stderrBuf[0] = '\0';
        s_IOChannels[index].captureBuf[0] = '\0';
        s_IOChannels[index].captureLen = 0U;
        s_IOChannels[index].capturing = 0U;
    }
}

void CMD_IO_Begin(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);

    if (pChannel == NULL)
    {
        return;
    }
    pChannel->stdoutLen = 0U;
    pChannel->stderrLen = 0U;
    pChannel->stdoutBuf[0] = '\0';
    pChannel->stderrBuf[0] = '\0';
    pChannel->captureBuf[0] = '\0';
    pChannel->captureLen = 0U;
    pChannel->capturing = 0U;
}

void CMD_Printf(uint16_t comX, char *pFormat, ...)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    va_list arg;
    int written;
    uint32_t length;

    if ((pChannel == NULL) || (pFormat == NULL))
    {
        return;
    }
    va_start(arg, pFormat);
    written = vsnprintf(pChannel->line, CMD_IO_LINE_SIZE, pFormat, arg);
    va_end(arg);
    if (written <= 0)
    {
        return;
    }
    length = (uint32_t)written;
    if (length >= CMD_IO_LINE_SIZE)
    {
        length = CMD_IO_LINE_SIZE - 1U;
    }
    if (pChannel->capturing != 0U)
    {
        CMD_IO_Append(pChannel->captureBuf, CMD_IO_CAPTURE_SIZE,
                      &pChannel->captureLen, pChannel->line, length);
    }
    else
    {
        CMD_IO_Append(pChannel->stdoutBuf, CMD_IO_STDOUT_SIZE,
                      &pChannel->stdoutLen, pChannel->line, length);
    }
}

void CMD_PrintErr(uint16_t comX, char *pFormat, ...)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    va_list arg;
    int written;
    uint32_t length;

    if ((pChannel == NULL) || (pFormat == NULL))
    {
        return;
    }
    va_start(arg, pFormat);
    written = vsnprintf(pChannel->line, CMD_IO_LINE_SIZE, pFormat, arg);
    va_end(arg);
    if (written <= 0)
    {
        return;
    }
    length = (uint32_t)written;
    if (length >= CMD_IO_LINE_SIZE)
    {
        length = CMD_IO_LINE_SIZE - 1U;
    }
    CMD_IO_Append(pChannel->stderrBuf, CMD_IO_STDERR_SIZE,
                  &pChannel->stderrLen, pChannel->line, length);
}

void CMD_IO_Flush(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);

    if (pChannel == NULL)
    {
        return;
    }
    if (s_IOSink != NULL)
    {
        if (pChannel->stdoutLen > 0U)
        {
            s_IOSink(comX, pChannel->stdoutBuf, pChannel->stdoutLen, 0U);
        }
        if (pChannel->stderrLen > 0U)
        {
            s_IOSink(comX, pChannel->stderrBuf, pChannel->stderrLen, 1U);
        }
    }
    pChannel->stdoutLen = 0U;
    pChannel->stderrLen = 0U;
    pChannel->stdoutBuf[0] = '\0';
    pChannel->stderrBuf[0] = '\0';
    pChannel->captureBuf[0] = '\0';
    pChannel->captureLen = 0U;
    pChannel->capturing = 0U;
}

uint32_t CMD_IO_StdoutLength(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    return (pChannel == NULL) ? 0U : pChannel->stdoutLen;
}

uint32_t CMD_IO_StderrLength(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    return (pChannel == NULL) ? 0U : pChannel->stderrLen;
}

const char *CMD_IO_StdoutData(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    return (pChannel == NULL) ? "" : pChannel->stdoutBuf;
}

const char *CMD_IO_StderrData(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    return (pChannel == NULL) ? "" : pChannel->stderrBuf;
}

/* ---- capture API implementation ---- */
void CMD_IO_CaptureBegin(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    if (pChannel == NULL) { return; }
    pChannel->captureBuf[0] = '\0';
    pChannel->captureLen = 0U;
    pChannel->capturing = 1U;
}

const char *CMD_IO_CaptureData(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    return (pChannel == NULL) ? "" : pChannel->captureBuf;
}

uint32_t CMD_IO_CaptureLength(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    return (pChannel == NULL) ? 0U : pChannel->captureLen;
}

void CMD_IO_CaptureEnd(uint16_t comX)
{
    CmdIOChannel_T *pChannel = CMD_IO_Channel(comX);
    if (pChannel == NULL) { return; }
    pChannel->captureBuf[0] = '\0';
    pChannel->captureLen = 0U;
    pChannel->capturing = 0U;
}
