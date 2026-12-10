/*****************************************************************************
 *  运行接口 —— IPC 实现（run_ipc 组件）
 *
 *  本组件只做三件事：参数校验、毫秒转 tick、把返回值语义归一。
 *  之所以要归一返回值，是因为内核的 recv 类接口返回 rt_ssize_t（字节数），
 *  而调用方习惯按 rt_err_t 判断。历史上把 rt_mq_recv() 写成
 *  "while (rt_mq_recv(...) == RT_EOK)" 导致消息取出即被丢弃、读数永远为 0，
 *  编译零警告。在这一层统一成 rt_err_t 之后，那种写法不可能再出现。
 *
 *  毫秒转 tick 直接用 rt_tick_from_millisecond()：它对负数返回
 *  RT_WAITING_FOREVER（src/clock.c:218），所以 IPC_WAIT_FOREVER(-1)
 *  可以原样传入，不需要特判。
 *****************************************************************************/
#include <rtthread.h>

#include "run_ipc.h"

/* ============================ 事件集 ============================ */

rt_err_t ipc_event_init(ipc_event_t *e, const char *name)
{
    if (e == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_event_init(e, name, RT_IPC_FLAG_PRIO);
}

rt_err_t ipc_event_detach(ipc_event_t *e)
{
    if (e == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_event_detach(e);
}

rt_err_t ipc_event_post(ipc_event_t *e, rt_uint32_t bits)
{
    if (e == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_event_send(e, bits);
}

rt_err_t ipc_event_wait(ipc_event_t *e, rt_uint32_t set, rt_uint8_t opt,
                        rt_int32_t timeout_ms, rt_uint32_t *recv)
{
    if (e == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_event_recv(e, set, opt,
                         rt_tick_from_millisecond(timeout_ms), recv);
}

/* ============================ 消息队列 ============================ */

rt_err_t ipc_queue_init(ipc_queue_t *q, const char *name,
                        void *buf, rt_size_t bufsz, rt_size_t msg_size)
{
    if ((q == RT_NULL) || (buf == RT_NULL) || (msg_size == 0u))
    {
        return -RT_EINVAL;
    }
    /* 内核参数顺序是 (msg_size, pool_size)，与直觉相反，这里显式对位。 */
    return rt_mq_init(q, name, buf, msg_size, bufsz, RT_IPC_FLAG_PRIO);
}

rt_err_t ipc_queue_detach(ipc_queue_t *q)
{
    if (q == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_mq_detach(q);
}

rt_err_t ipc_queue_send(ipc_queue_t *q, const void *msg, rt_int32_t timeout_ms)
{
    if ((q == RT_NULL) || (msg == RT_NULL))
    {
        return -RT_EINVAL;
    }
    return rt_mq_send_wait(q, msg, q->msg_size,
                           rt_tick_from_millisecond(timeout_ms));
}

rt_err_t ipc_queue_recv(ipc_queue_t *q, void *msg, rt_int32_t timeout_ms,
                        rt_ssize_t *bytes)
{
    rt_ssize_t n;

    if ((q == RT_NULL) || (msg == RT_NULL))
    {
        return -RT_EINVAL;
    }

    n = rt_mq_recv(q, msg, q->msg_size, rt_tick_from_millisecond(timeout_ms));
    if (bytes != RT_NULL)
    {
        *bytes = n;
    }

    /* 内核对超时返回 -RT_ETIMEOUT，成功返回字节数（>0）。这里归一成错误码。 */
    return (n > 0) ? RT_EOK : (rt_err_t)n;
}

/* ============================ 邮箱 ============================ */

rt_err_t ipc_mailbox_init(ipc_mailbox_t *mb, const char *name,
                          rt_ubase_t *pool, rt_size_t depth)
{
    if ((mb == RT_NULL) || (pool == RT_NULL) || (depth == 0u))
    {
        return -RT_EINVAL;
    }
    return rt_mb_init(mb, name, pool, depth, RT_IPC_FLAG_PRIO);
}

rt_err_t ipc_mailbox_detach(ipc_mailbox_t *mb)
{
    if (mb == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_mb_detach(mb);
}

rt_err_t ipc_mailbox_send(ipc_mailbox_t *mb, rt_ubase_t value, rt_int32_t timeout_ms)
{
    if (mb == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_mb_send_wait(mb, value, rt_tick_from_millisecond(timeout_ms));
}

rt_err_t ipc_mailbox_recv(ipc_mailbox_t *mb, rt_ubase_t *value, rt_int32_t timeout_ms)
{
    if ((mb == RT_NULL) || (value == RT_NULL))
    {
        return -RT_EINVAL;
    }
    return rt_mb_recv(mb, value, rt_tick_from_millisecond(timeout_ms));
}

/* ============================ 互斥量 ============================ */

rt_err_t ipc_mutex_init(ipc_mutex_t *m, const char *name)
{
    if (m == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_mutex_init(m, name, RT_IPC_FLAG_PRIO);
}

rt_err_t ipc_mutex_detach(ipc_mutex_t *m)
{
    if (m == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_mutex_detach(m);
}

rt_err_t ipc_mutex_take(ipc_mutex_t *m, rt_int32_t timeout_ms)
{
    if (m == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_mutex_take(m, rt_tick_from_millisecond(timeout_ms));
}

rt_err_t ipc_mutex_release(ipc_mutex_t *m)
{
    if (m == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_mutex_release(m);
}

/* ============================ 信号量 ============================ */

rt_err_t ipc_sem_init(ipc_sem_t *s, const char *name, rt_uint32_t initial)
{
    if (s == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_sem_init(s, name, initial, RT_IPC_FLAG_PRIO);
}

rt_err_t ipc_sem_detach(ipc_sem_t *s)
{
    if (s == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_sem_detach(s);
}

rt_err_t ipc_sem_take(ipc_sem_t *s, rt_int32_t timeout_ms)
{
    if (s == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_sem_take(s, rt_tick_from_millisecond(timeout_ms));
}

rt_err_t ipc_sem_release(ipc_sem_t *s)
{
    if (s == RT_NULL)
    {
        return -RT_EINVAL;
    }
    return rt_sem_release(s);
}
