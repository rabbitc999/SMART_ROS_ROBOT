/**
 * @file felis_engine.h
 * @brief Felis 语言命令引擎对外接口�?
 *
 * 语法权威来源：doc/06 �?10 节。表达式�?HareParse 生成�?LR 解析�?
 * （felis_expr.gram）解析；语句、控制流、重定向、管道、定时任务与
 * 懒块收集�?felis_engine.c 中的迭代式执行器处理（无 C 调用栈递归）�?
 *
 * 输出经由 cmd_io 下发，stdout/stderr 保持分离。只写变�?$stdio �?
 * $stderr 将展开后的文本发送到对应流�?
 */
#ifndef __SH_ENGINE_H
#define __SH_ENGINE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ShVal FLVal_T;

/* C 函数表类型（felis_expr.h 中亦有声明），供应用注册
 * {"car.forward", Car_Forward} 形式的表项�?*/
#ifndef FL_CFUNC_T_DEFINED
#define FL_CFUNC_T_DEFINED
typedef int (*ShCFunc_T)(FLVal_T *args, int argc, FLVal_T *out);
#endif
#ifndef FL_CFUNC_ENTRY_DEFINED
#define FL_CFUNC_ENTRY_DEFINED
typedef struct { const char *name; ShCFunc_T func; } ShCFuncEntry_T;
#endif

/* 引擎静态资源容量（多通道并行�?*/
#define FL_VAR_COUNT        16U
#define FL_BLOCK_BUF_SIZE   512U
#define FL_BLOCK_MAX_LINES  32U
#define FL_TIMER_COUNT      8U
#define FL_TIMER_SRC_SIZE   256U
#define FL_NEST_MAX         4U
#define FL_LOOP_ITER_MAX    1000U
#define FL_COM_COUNT        4U

/** 命令处理函数：成功返�?0，失败返回负数�?*/
typedef int (*ShCommandFunc_T)(uint16_t comX, int argc, char **argv);

/**
 * @brief  初始化引擎并注册内置 echo/timer 命令
 * @param  �?
 * @retval �?
 * @note   全局只需调用一次；内存分配器须在此之前配置完成�?
 */
void FL_Init(void);

/**
 * @brief  注册（或替换）一条命�?
 * @param  name: 命令�?
 * @param  func: 处理函数
 * @retval 0 成功；命令表已满返回 -1
 * @note   匹配忽略大小写；同名重复注册时覆盖旧处理函数�?
 */
int FL_RegisterCommand(const char *name, ShCommandFunc_T func);

/**
 * @brief  注册可从脚本调用的点分名 C 函数（如 car.forward�?
 * @param  table: {"名称", 函数} 表数�?
 * @param  count: 表项个数
 * @retval 0 成功；表满返�?-1
 */
int FL_RegisterCFuncs(const ShCFuncEntry_T *table, int count);

/**
 * @brief  送入一行输�?
 * @param  comX: 串口�?
 * @param  line: 命令行文�?
 * @retval 0 成功；负数表示错�?
 * @note   支持懒块收集：块未结束前不执行任何内容，收到收尾大括号时
 *         整块一次性执行�?
 */
int FL_Input(uint16_t comX, const char *line);

/**
 * @brief  立即执行一段完整程序（定时任务与测试使用）
 * @param  comX: 串口�?
 * @param  program: 完整程序文本
 * @retval 0 成功；负数表示错�?
 */
int FL_Execute(uint16_t comX, const char *program);

/**
 * @brief  向所有通道播撒系统变量值（�?$BAT�?
 * @param  name: 变量名（可含或不含前缀 $�?
 * @param  value: 任意 FLVal_T 值（可为集合类型�?
 * @retval �?
 */
void FL_SetSystemValue(const char *name, const FLVal_T *value);

/**
 * @brief  向所有通道播撒整数型系统变量�?
 * @param  name: 变量名（可含或不含前缀 $�?
 * @param  value: 整数�?
 * @retval �?
 */
void FL_SetSystemInt(const char *name, int32_t value);

/**
 * @brief  推进全部定时任务一�?10ms 节拍
 * @param  �?
 * @retval �?
 * @note   须由外部�?10ms 周期驱动（如调度器节拍钩子）�?
 */
void FL_TimerTick(void);

/**
 * @brief  清除全部定时任务
 * @param  �?
 * @retval �?
 */
void FL_TimerClear(void);

/**
 * @brief  获取指定通道上一条命令的状态（$?�?
 * @param  comX: 串口�?
 * @retval 状态�?
 */
int32_t FL_GetStatus(uint16_t comX);

/* ---- 静态检�?---- */

/**
 * @brief  声明外部提供的（系统）变量及其类型，供静态检查器放行引用
 * @param  name: 变量名（可含或不含前缀 $�?
 * @param  type: 类型码：'i' 整数�?f' 浮点�?s' 字符串�?a' 数组�?
 *         'd' 字典�?e' 集合�?t' 元组�?n' nil
 * @retval 0 成功；声明表已满返回 -1
 */
int FL_DeclareVar(const char *name, char type);

/**
 * @brief  对程序做静态分析而不执行
 * @param  program: 程序文本
 * @retval 发现的问题数�? 表示无问题）
 * @note   诊断信息输出�?stderr�?
 */
int FL_Check(const char *program);

/**
 * @brief  开关执行期静态检�?
 * @param  on: �?0 开启（默认开启）
 * @retval �?
 * @note   开启时 FL_Execute/FL_Input 先运�?FL_Check，检查不通过则拒绝执行�?
 */
void FL_SetCheckEnabled(int on);

/**
  * @brief  ???????????
  * @param  cb: ??,? gc reset ????????;? NULL ??
  * @retval ?
  * @note   ????????????,?????????????
  *         ?????????(script_bind ? $sensor/$chassis/$status)
  *         ??????????,?????????????
  */
void FL_SetResetCallback(void (*cb)(void));

/**
 * @brief  ���õ��νű�ִ�е�ָ��������
 * @param  limit ���ޣ�0 = �����ƣ�Ĭ�ϣ���ɰ汾��Ϊһ�£�
 * @note   ����Ƕ��֡������һ��Ԥ�㣬���꼴��ֹ�����ű���
 *         ������ס while ��ѭ���������ű�����"�ܲ���"�������
 *         �� Cmd_Task / Felis_Task ���ᱻһ����������ռס��
 * @note   ���� Lua debug.sethook �� count ���ӵ������棺���������ص���
 *         ֻ����ѭ������һ�εݼ�+�жϣ��������Ժ��ԡ�
 */
void FL_SetExecLimit(uint32_t limit);

/**
 * @brief  ��ȡ��ǰָ��������
 * @retval ����ֵ��0 ��ʾ������
 */
uint32_t FL_GetExecLimit(void);

#ifdef __cplusplus
}
#endif

#endif /* __SH_ENGINE_H */
