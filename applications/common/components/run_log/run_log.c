/*****************************************************************************
 *  运行接口 —— 日志实现（run_log 组件）
 *
 *  设计取舍：
 *  1. 互斥量用懒初始化 + static 守卫，而不是 INIT_*_EXPORT。
 *     原因：INIT_*_EXPORT 会让这个组件在本固件未装配时也被链接进来；
 *     而重复 rt_mutex_init 同一个静态对象会触发 rt_object_init 断言
 *     （DECISIONS.md D-013 记过同类事故）。懒初始化 + 守卫两件事一起解决。
 *  2. 行缓冲放栈上。DRAM 只剩 5 KB 级（kb/facts/memory-map.md），
 *     不能为日志再占 128 B 静态区。
 *  3. 中断上下文降级为无锁直出。rt_mutex_take 在中断里会断言，
 *     而日志失败不该让系统停摆；宁可偶发交错。
 *****************************************************************************/
#include <rtthread.h>
#include <stdarg.h>

#include "run_log.h"

static struct rt_mutex s_log_mtx;
static rt_bool_t        s_log_ready = RT_FALSE;

static void log_lock_ensure(void)
{
    if (s_log_ready == RT_FALSE)
    {
        if (rt_mutex_init(&s_log_mtx, "log", RT_IPC_FLAG_PRIO) == RT_EOK)
        {
            s_log_ready = RT_TRUE;
        }
    }
}

/* 单行输出的唯一出口。已经格式化好的字符串进来，这里只管串行化。 */
static void log_emit(const char *line)
{
    if (rt_interrupt_get_nest() != 0)
    {
        rt_kprintf("%s", line);
        return;
    }

    log_lock_ensure();
    if (s_log_ready == RT_FALSE)
    {
        /* 互斥量初始化失败（内存不足）时退化为无锁，保证日志不丢。 */
        rt_kprintf("%s", line);
        return;
    }

    rt_mutex_take(&s_log_mtx, RT_WAITING_FOREVER);
    rt_kprintf("%s", line);
    rt_mutex_release(&s_log_mtx);
}

void log_printf(const char *fmt, ...)
{
    char    line[LOG_LINE_MAX];
    va_list ap;

    if (fmt == RT_NULL)
    {
        return;
    }

    va_start(ap, fmt);
    /* 预留 2 字节给行尾：格式化结果一旦写满缓冲并丢掉 \r\n，
     * 下一行就会接在同一行上（串口表现为“乱码”）。这里强制补行尾。 */
    rt_vsnprintf(line, sizeof(line) - 2u, fmt, ap);
    va_end(ap);

    {
        rt_size_t n = rt_strlen(line);

        if ((n == 0u) || (line[n - 1u] != '\n'))
        {
            line[n++] = '\r';
            line[n++] = '\n';
            line[n]   = '\0';
        }
    }

    log_emit(line);
}

void log_hex(const char *tag, const void *buf, rt_size_t len)
{
    const rt_uint8_t *p = (const rt_uint8_t *)buf;
    char      line[LOG_LINE_MAX];
    rt_size_t off;
    rt_size_t k;
    int       pos;

    if ((buf == RT_NULL) || (len == 0u))
    {
        return;
    }

    if (tag != RT_NULL)
    {
        log_printf("%s: %u bytes\r\n", tag, (unsigned)len);
    }

    for (off = 0u; off < len; off += 16u)
    {
        rt_size_t n = ((len - off) > 16u) ? 16u : (len - off);

        pos = rt_snprintf(line, sizeof(line), "%04x: ", (unsigned)off);
        if ((pos < 0) || (pos >= (int)sizeof(line)))
        {
            break;
        }

        for (k = 0u; k < n; k++)
        {
            int used = rt_snprintf(line + pos, sizeof(line) - (rt_size_t)pos,
                                  "%02x ", (unsigned)p[off + k]);
            if (used < 0)
            {
                break;
            }
            pos += used;
            if (pos >= (int)sizeof(line))
            {
                break;
            }
        }

        if (pos >= (int)sizeof(line))
        {
            pos = (int)sizeof(line) - 1;
            line[pos] = '\0';
        }
        else
        {
            (void)rt_snprintf(line + pos, sizeof(line) - (rt_size_t)pos, "\r\n");
        }

        log_emit(line);
    }
}
