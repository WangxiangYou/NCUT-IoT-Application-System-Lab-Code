/*****************************************************************************
 *  运行接口 —— 线程实现（run_task 组件）
 *
 *  一、为什么需要自己维护一张表
 *  内核有 rt_thread_find()，但它只能按名字取句柄，拿不到"这个线程是我创建的吗"。
 *  task_stop() 和 task_dump() 需要知道"有哪些线程属于本固件的应用层"，
 *  而不是把所有内核线程（idle/timer/tshell）都算进来。所以本组件维护一张
 *  固定 8 项的槽表，只记录自己创建的线程。
 *
 *  二、表满时为什么直接删线程
 *  槽表满意味着配置写错（超过 TASK_MAX 条线程）。此时若把线程启动起来却
 *  不留记录，它就成了"无主线程"——task_stop 停不掉、task_dump 看不见，
 *  正是要消除的那类隐性状态。宁可启动失败并返回 -RT_EFULL，让人立刻发现。
 *
 *  三、栈使用量怎么算
 *  沿用内核 list_thread 的算法：栈向下增长，sp 与 stack_addr 的差值是剩余量。
 *  sp 可能落在栈外（线程刚创建未启动、或已退出被回收），必须做边界保护，
 *  否则会算出巨大的 used 值，看起来像"栈爆了"。
 *****************************************************************************/
#include <rtthread.h>

#include "run_task.h"

#ifndef TASK_MAX
#define TASK_MAX    8u
#endif

typedef struct
{
    char        name[RT_NAME_MAX];
    rt_thread_t tid;
} task_slot_t;

static task_slot_t s_slots[TASK_MAX];

static task_slot_t *task_find_slot(const char *name)
{
    rt_size_t i;

    if (name == RT_NULL)
    {
        return RT_NULL;
    }

    for (i = 0u; i < TASK_MAX; i++)
    {
        if (s_slots[i].tid == RT_NULL)
        {
            continue;
        }
        if (rt_strncmp(s_slots[i].name, name, RT_NAME_MAX) == 0)
        {
            return &s_slots[i];
        }
    }
    return RT_NULL;
}

rt_err_t task_start(const task_cfg_t *cfg)
{
    rt_thread_t  tid;
    rt_size_t    i;
    task_slot_t *slot = RT_NULL;

    if ((cfg == RT_NULL) || (cfg->name == RT_NULL) ||
        (cfg->entry == RT_NULL) || (cfg->stack == 0u))
    {
        return -RT_EINVAL;
    }

    /* 同名线程已存在时返回 -RT_EBUSY，不重复创建：
     * 静态对象重复初始化会触发 rt_object_init 断言（DECISIONS.md D-013）。 */
    if (task_find_slot(cfg->name) != RT_NULL)
    {
        return -RT_EBUSY;
    }

    for (i = 0u; i < TASK_MAX; i++)
    {
        if (s_slots[i].tid == RT_NULL)
        {
            slot = &s_slots[i];
            break;
        }
    }
    if (slot == RT_NULL)
    {
        return -RT_EFULL;
    }

    tid = rt_thread_create(cfg->name, cfg->entry, cfg->arg,
                           cfg->stack, cfg->prio, cfg->tick);
    if (tid == RT_NULL)
    {
        return -RT_ENOMEM;
    }

    rt_strncpy(slot->name, cfg->name, RT_NAME_MAX - 1);
    slot->name[RT_NAME_MAX - 1] = '\0';
    slot->tid = tid;

    if (rt_thread_startup(tid) != RT_EOK)
    {
        (void)rt_thread_delete(tid);
        slot->tid    = RT_NULL;
        slot->name[0] = '\0';
        return -RT_ERROR;
    }

    return RT_EOK;
}

rt_err_t task_stop(const char *name)
{
    task_slot_t *slot = task_find_slot(name);

    if (slot == RT_NULL)
    {
        return -RT_ENOSYS;
    }

    (void)rt_thread_delete(slot->tid);
    slot->tid     = RT_NULL;
    slot->name[0] = '\0';

    return RT_EOK;
}

/* 栈已用量。边界外一律按 0 / 满额处理，不返回会误导人的数字。 */
static rt_uint32_t task_stack_used(rt_thread_t t)
{
    rt_ubase_t base = (rt_ubase_t)t->stack_addr;
    rt_ubase_t top  = base + t->stack_size;
    rt_ubase_t sp   = (rt_ubase_t)t->sp;

    if (sp < base)
    {
        return 0u;
    }
    if (sp > top)
    {
        return t->stack_size;
    }
    return (rt_uint32_t)(t->stack_size - (rt_uint32_t)(sp - base));
}

rt_ssize_t task_dump(char *buf, rt_size_t len)
{
    rt_size_t used = 0u;
    rt_size_t i;
    int       n;

    if ((buf == RT_NULL) || (len == 0u))
    {
        return -RT_EINVAL;
    }

    n = rt_snprintf(buf, len, "name      prio  stack  used  %%\r\n");
    if (n < 0)
    {
        return -RT_ERROR;
    }
    used = (rt_size_t)n;
    if (used >= len)
    {
        return (rt_ssize_t)(len - 1u);
    }

    for (i = 0u; i < TASK_MAX; i++)
    {
        rt_uint32_t ustack;
        rt_uint32_t pct;

        if (s_slots[i].tid == RT_NULL)
        {
            continue;
        }

        ustack = task_stack_used(s_slots[i].tid);
        pct    = (s_slots[i].tid->stack_size != 0u)
               ? (ustack * 100u) / s_slots[i].tid->stack_size
               : 0u;

        /* 优先级在内核里的路径是 thread->sched_thread_ctx.sched_thread_priv。
         * RT-Thread 5.x 没有 thread->current_priority 这种扁平字段，
         * 这里读的是诊断用途的内部字段，不影响调度语义。 */
        n = rt_snprintf(buf + used, len - used, "%-9s %4u  %5u  %4u  %3u\r\n",
                        s_slots[i].name,
                        (unsigned)s_slots[i].tid->sched_thread_ctx.sched_thread_priv.current_priority,
                        (unsigned)s_slots[i].tid->stack_size,
                        (unsigned)ustack,
                        (unsigned)pct);
        if (n < 0)
        {
            break;
        }
        used += (rt_size_t)n;
        if (used >= len)
        {
            used = len - 1u;
            break;
        }
    }

    buf[used] = '\0';
    return (rt_ssize_t)used;
}
