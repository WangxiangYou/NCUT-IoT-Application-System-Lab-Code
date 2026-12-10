/*****************************************************************************
 *  运行接口 —— 线程
 *
 *  为什么要包一层：
 *  1. 线程参数（优先级/栈）散落在各 .c 里时，没有任何地方能看到全固件的线程
 *     分布，实测栈水位也只能逐个 list_thread 看。集中成 task_cfg_t 后，
 *     一份配置表就是全部线程；
 *  2. 栈大小必须按实测水位定（DECISIONS.md D-021），配置集中才便于核对；
 *  3. 把对 rt_thread_* 的依赖收在一处，将来换内核不必改业务代码。
 *
 *  不做的事：不实现信号/邮箱等 IPC（那是 run_ipc.h），不做协程，
 *  不做动态优先级调整——这些没有需求。
 *****************************************************************************/
#ifndef __RUN_TASK_H__
#define __RUN_TASK_H__

#include <rtthread.h>

typedef struct
{
    const char *name;           /* 线程名，也是 task_stop/task_dump 的键 */
    void      (*entry)(void *arg);
    void       *arg;
    rt_uint8_t  prio;
    rt_uint32_t stack;          /* 字节 */
    rt_uint32_t tick;           /* 时间片，0 使用系统默认 */
} task_cfg_t;

/* 创建并启动。同名线程已存在时返回 -RT_EBUSY，不重复创建
 * （静态对象重复初始化会触发 rt_object_init 断言，见 DECISIONS.md D-013）。 */
rt_err_t task_start(const task_cfg_t *cfg);

/* 停止并回收。不存在时返回 -RT_ENOSYS，便于调用方区分配置错误与状态错误。 */
rt_err_t task_stop(const char *name);

/* 把当前所有用户线程的 name/prio/栈用量写入 buf，返回写入长度。
 * 用于替代手工 list_thread，让诊断输出可以进日志。 */
rt_ssize_t task_dump(char *buf, rt_size_t len);

#endif /* __RUN_TASK_H__ */
