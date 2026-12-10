/*****************************************************************************
 *  运行接口 —— IPC（事件 / 队列 / 邮箱 / 互斥 / 信号量）
 *
 *  一、为什么对象由调用方持有，而不是全局
 *  改造前 exp3_cfg.h 把 s_evt / s_mq / s_mb / s_state_mtx / s_ir_mtx /
 *  s_print_mtx 全部 extern 出来，任何模块 include 一下就能拿到。后果是：
 *  任何一个实验只要碰一个 IPC，就必须把整套骨架拉进固件；而"谁在用这个对象"
 *  在代码里查不出来——它没有主人。
 *  现在对象是调用方的成员变量，谁声明谁负责，生命周期一目了然。
 *
 *  二、为什么类型是 typedef 而不是不透明句柄
 *  不透明句柄需要"创建时分配 + 用指针访问"，在本工程会多一次堆分配和一次
 *  指针解引用，而 DRAM 只剩 5 KB 级（见 kb/facts/memory-map.md）。
 *  typedef 成内核结构体的别名，既不增加 RAM，也让类型名与内核解耦：
 *  将来换实现只需改本文件的 typedef 与实现，调用方一行不动。
 *
 *  三、为什么超时统一用毫秒
 *  RT-Thread 原生用 tick，调用方每次都要 rt_tick_from_millisecond()，
 *  且不同 tick 频率下同一数值含义不同。本接口层统一毫秒，实现内部转换：
 *  接口语义不随内核配置变化。
 *
 *  四、最重要的语义约束（来自历史事故）
 *  rt_mq_recv() 返回的是**收到的字节数**（rt_ssize_t），不是 rt_err_t。
 *  历史上写成 "== RT_EOK" 导致消息被取出后即丢弃，读数永远为 0。
 *  因此本层把所有 recv 的返回值语义统一为 rt_err_t：成功 RT_EOK，
 *  超时 -RT_ETIMEOUT，其余按内核错误码返回；字节数通过出参给出。
 *****************************************************************************/
#ifndef __RUN_IPC_H__
#define __RUN_IPC_H__

#include <rtthread.h>

/* 类型别名：与内核类型一一对应，不额外占 RAM。 */
typedef struct rt_event        ipc_event_t;
typedef struct rt_messagequeue ipc_queue_t;
typedef struct rt_mailbox      ipc_mailbox_t;
typedef struct rt_mutex        ipc_mutex_t;
typedef struct rt_semaphore    ipc_sem_t;

/* 等待策略，替代裸的 RT_IPC_FLAG_* 与 RT_WAITING_* 混用。 */
#define IPC_WAIT_FOREVER    (-1)
#define IPC_NO_WAIT         (0)

/* ---------------- 事件集 ---------------- */
rt_err_t ipc_event_init(ipc_event_t *e, const char *name);
rt_err_t ipc_event_detach(ipc_event_t *e);

/* 置位并唤醒等待者。ISR 可用。 */
rt_err_t ipc_event_post(ipc_event_t *e, rt_uint32_t bits);

/* 等待事件。
 * set  = 关心哪些位
 * opt  = RT_EVENT_FLAG_AND / RT_EVENT_FLAG_OR，以及可选的 RT_EVENT_FLAG_CLEAR
 * timeout_ms = IPC_WAIT_FOREVER / IPC_NO_WAIT / 毫秒数
 * recv = 出参，返回满足的位（可为 RT_NULL） */
rt_err_t ipc_event_wait(ipc_event_t *e, rt_uint32_t set, rt_uint8_t opt,
                        rt_int32_t timeout_ms, rt_uint32_t *recv);

/* ---------------- 消息队列 ---------------- */
/* buf/bufsz 由调用方提供（静态数组），生命周期必须覆盖整个使用期。
 * msg_size 由调用方给出，不用 sizeof 猜测——结构体填充导致过尺寸是历史坑。
 * bufsz 必须是 msg_size 的整数倍，否则内核会静默少算一格。 */
rt_err_t ipc_queue_init(ipc_queue_t *q, const char *name,
                        void *buf, rt_size_t bufsz, rt_size_t msg_size);
rt_err_t ipc_queue_detach(ipc_queue_t *q);
rt_err_t ipc_queue_send(ipc_queue_t *q, const void *msg, rt_int32_t timeout_ms);
/* 返回值语义见文件头第四节：成功 RT_EOK，字节数走 bytes 出参（可为 RT_NULL）。 */
rt_err_t ipc_queue_recv(ipc_queue_t *q, void *msg, rt_int32_t timeout_ms,
                        rt_ssize_t *bytes);

/* ---------------- 邮箱 ---------------- */
/* depth 是"能装几条邮件"，不是字节数——内核的 rt_mb_init 用的是条数，
 * 这里特意改名以免和队列的 bufsz 混淆。pool 数组长度必须 >= depth。 */
rt_err_t ipc_mailbox_init(ipc_mailbox_t *mb, const char *name,
                          rt_ubase_t *pool, rt_size_t depth);
rt_err_t ipc_mailbox_detach(ipc_mailbox_t *mb);
rt_err_t ipc_mailbox_send(ipc_mailbox_t *mb, rt_ubase_t value, rt_int32_t timeout_ms);
rt_err_t ipc_mailbox_recv(ipc_mailbox_t *mb, rt_ubase_t *value, rt_int32_t timeout_ms);

/* ---------------- 互斥量 ---------------- */
/* 只允许线程上下文使用；在 ISR / IDF 回调里获取互斥量会触发断言。 */
rt_err_t ipc_mutex_init(ipc_mutex_t *m, const char *name);
rt_err_t ipc_mutex_detach(ipc_mutex_t *m);
rt_err_t ipc_mutex_take(ipc_mutex_t *m, rt_int32_t timeout_ms);
rt_err_t ipc_mutex_release(ipc_mutex_t *m);

/* ---------------- 信号量 ---------------- */
/* ISR 中只能使用 release，不能 take。 */
rt_err_t ipc_sem_init(ipc_sem_t *s, const char *name, rt_uint32_t initial);
rt_err_t ipc_sem_detach(ipc_sem_t *s);
rt_err_t ipc_sem_take(ipc_sem_t *s, rt_int32_t timeout_ms);
rt_err_t ipc_sem_release(ipc_sem_t *s);

#endif /* __RUN_IPC_H__ */
