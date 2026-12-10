/*****************************************************************************
 *  HC-SR501 人体红外感应(PIR)模块驱动 —— 实现文件
 *
 *  接线: VCC -> 3.3V, GND -> GND, OUT -> GPIO21(HCSR501_PIN)
 *  原理: 检测到人体移动时 OUT 输出高电平(约 3.3V, 可直接接 C6);
 *        本驱动用【双边沿中断】捕获"触发(上升沿)/恢复(下降沿)"时刻,
 *        中断回调里只记录时间戳并释放信号量(严格不在中断里打印/阻塞),
 *        事件的具体打印交由上层事件线程完成(实时性由中断保证,
 *        输出由线程完成 —— 中断与业务解耦)。
 *
 *  官方接口: rt_pin_mode / rt_pin_read / rt_pin_attach_irq /
 *            rt_pin_irq_enable / rt_sem_init / rt_sem_release / rt_sem_take
 *
 *  说明: 本工程 RT_TICK_PER_SECOND = 1000, 1 tick == 1ms,
 *        故直接用 rt_tick_get() 的时间戳即为毫秒。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include "drv_hcsr501.h"

/* ---------------- 模块内部状态(volatile: 中断与线程共享) ------------- */
static struct rt_semaphore s_event_sem;        /* 事件信号量: 中断 -> 事件线程 */
static volatile rt_bool_t  s_inited   = RT_FALSE;
static volatile rt_uint32_t s_rise_ms  = 0;    /* 最近上升沿时刻(ms) */
static volatile rt_uint32_t s_fall_ms  = 0;    /* 最近下降沿时刻(ms) */
static volatile rt_uint32_t s_edge_ms  = 0;    /* 最近任意边沿时刻(ms) */
static volatile rt_uint32_t s_edges    = 0;    /* 累计边沿计数 */
static volatile rt_uint32_t s_last_isr  = 0;    /* 上次进入中断时刻(去抖用) */

/*****************************************************************************
 * 中断服务回调(ISR 上下文)
 * 约定: 只做记录 + 释放信号量, 严禁 rt_kprintf / 阻塞 / 大计算
 *****************************************************************************/
static void hcsr501_isr(void *args)
{
    rt_uint32_t now;

    (void)args;                               /* drv_gpio 传入引脚号, 此处不用 */
    if (!s_inited)
    {
        return;
    }

    now = (rt_uint32_t)rt_tick_get();         /* 1 tick = 1ms */

    /* 去抖: 距上次中断不足去抖窗口的边沿直接丢弃(无符号减法可防回绕) */
    if ((now - s_last_isr) < HCSR501_DEBOUNCE_MS)
    {
        return;
    }

    /* 双边沿触发: 触发后读当前电平即可区分是"检测到人体"还是"恢复无人" */
    if (rt_pin_read(HCSR501_PIN) == PIN_HIGH)
    {
        s_rise_ms = now;                      /* 上升沿 = 人体触发 */
    }
    else
    {
        s_fall_ms = now;                      /* 下降沿 = 输出恢复(无人) */
    }
    s_edge_ms = now;
    s_edges++;
    s_last_isr = now;

    rt_sem_release(&s_event_sem);             /* 唤醒事件线程(ISR 安全操作) */
}

/*****************************************************************************
 * 初始化: 输入模式 + 双边沿外部中断
 * 注意: 必须先 rt_pin_mode 再 rt_pin_attach_irq
 *       (本 BSP 的 drv_gpio 中两者共享同一个 io_conf 配置结构,
 *        先设好输入模式再挂中断, 才能保证中断配置不破坏引脚方向)
 *****************************************************************************/
rt_err_t hcsr501_init(void)
{
    rt_err_t err;

    if (s_inited)
    {
        return RT_EOK;
    }

    rt_sem_init(&s_event_sem, "pir_sem", 0, RT_IPC_FLAG_FIFO);

    rt_pin_mode(HCSR501_PIN, PIN_MODE_INPUT);
    err = rt_pin_attach_irq(HCSR501_PIN, PIN_IRQ_MODE_RISING_FALLING,
                            hcsr501_isr, RT_NULL);
    if (err != RT_EOK)
    {
        return err;
    }

    err = rt_pin_irq_enable(HCSR501_PIN, PIN_IRQ_ENABLE);
    if (err != RT_EOK)
    {
        return err;
    }

    s_inited = RT_TRUE;
    return RT_EOK;
}

/* ---------------- 查询接口(线程上下文调用) ---------------- */
int hcsr501_get_level(void)
{
    return (int)rt_pin_read(HCSR501_PIN);
}

rt_uint32_t hcsr501_edge_count(void)   { return s_edges;     }
rt_uint32_t hcsr501_last_rise_ms(void) { return s_rise_ms;   }
rt_uint32_t hcsr501_last_fall_ms(void) { return s_fall_ms;   }
rt_uint32_t hcsr501_last_edge_ms(void) { return s_edge_ms;   }

/* 阻塞等待一次人体事件: ms<0(如 RT_WAITING_FOREVER)表示永久等待 */
rt_err_t hcsr501_wait_event(rt_int32_t ms)
{
    if (!s_inited)
    {
        return -RT_ERROR;
    }
    return rt_sem_take(&s_event_sem, rt_tick_from_millisecond(ms));//
}
