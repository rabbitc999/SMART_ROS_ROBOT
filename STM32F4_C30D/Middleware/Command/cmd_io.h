/**
 * @file cmd_io.h
 * @brief 命令输出抽象：stdout / stderr 双缓冲与可替换 sink
 *
 * 命令执行期间所有输出先写进本模块的固定缓冲区，执行结束后由 CMD_IO_Flush()
 * 一次性交给 sink。默认 sink 回显到串口；PC 模拟换成 fwrite 即可复用同一份
 * 命令层代码。正确输出走 stdout，错误与拒绝提示走 stderr，两者互不混流。
 *
 * 缓冲区满时按字节截断，不会覆盖已写入内容，也不会动态分配。
 */
#ifndef __CMD_IO_H
#define __CMD_IO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CMD_IO_STDOUT_SIZE 512U
#define CMD_IO_STDERR_SIZE 256U
#define CMD_IO_COM_COUNT   4U

/** @brief 输出下沉函数。isErr 为 0 表示 stdout，非 0 表示 stderr。 */
typedef void (*CmdIOSink_T)(uint16_t comX, const char *pData,
                            uint32_t length, uint8_t isErr);

/** @brief 注册 sink 并清空全部通道。传 NULL 则 Flush 时丢弃输出。 */
void CMD_IO_Init(CmdIOSink_T sink);

/** @brief 一次命令开始前清空两个缓冲区。 */
void CMD_IO_Begin(uint16_t comX);

/** @brief 把两个缓冲区按 stdout 先、stderr 后的顺序交给 sink，然后清空。 */
void CMD_IO_Flush(uint16_t comX);

/** @brief 写 stdout 缓冲区。签名保持旧 CMD_Printf 不变，调用点无需修改。 */
void CMD_Printf(uint16_t comX, char *pFormat, ...);

/** @brief 写 stderr 缓冲区。错误码回显、拒绝与失败提示走这里。 */
void CMD_PrintErr(uint16_t comX, char *pFormat, ...);

/** @brief 本次命令 stdout 已写入字节数（PC 模拟与回归用）。 */
uint32_t CMD_IO_StdoutLength(uint16_t comX);

/** @brief 本次命令 stderr 已写入字节数（PC 模拟与回归用）。 */
uint32_t CMD_IO_StderrLength(uint16_t comX);

/** @brief stdout 缓冲区只读指针，末尾保证有零。 */
const char *CMD_IO_StdoutData(uint16_t comX);

/** @brief stderr 缓冲区只读指针，末尾保证有零。 */
const char *CMD_IO_StderrData(uint16_t comX);

/* Capture API: isolate command-substitution stdout from the real UART. */
void CMD_IO_CaptureBegin(uint16_t comX);
const char *CMD_IO_CaptureData(uint16_t comX);
uint32_t CMD_IO_CaptureLength(uint16_t comX);
void CMD_IO_CaptureEnd(uint16_t comX);

#ifdef __cplusplus
}
#endif

#endif
