/*****************************************************************************
 *  5V 继电器模块驱动 —— 实现文件
 *
 *  只调官方 rt_pin_*, 不碰 BSP 内部函数, 便于单独调试与替换。
 *  状态用模块内 static 保存, 上层只能通过 relay_get() 查询, 避免全局变量外泄。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include "drv_relay.h"

static rt_bool_t s_inited = RT_FALSE;
static rt_bool_t s_on     = RT_FALSE;

/* 逻辑状态 -> 物理电平: 吸合取 RELAY_ACTIVE_LEVEL, 断开取反相。
   写成条件表达式而不是 !RELAY_ACTIVE_LEVEL, 是为了在宏被外部改成非 0/1 值时仍然正确。 */
static void relay_apply(rt_bool_t on)
{
    rt_pin_write(RELAY_PIN, on ? RELAY_ACTIVE_LEVEL : (RELAY_ACTIVE_LEVEL ? 0 : 1));
    s_on = on;
}

rt_err_t relay_init(void)
{
    rt_pin_mode(RELAY_PIN, PIN_MODE_OUTPUT);

    /* 上电先断开: IO 在配置输出前的电平不确定, 主动写一次避免继电器误吸合。
       继电器常接市电/大功率负载, 误动作的代价远高于多写这一行。 */
    relay_apply(RT_FALSE);
    s_inited = RT_TRUE;
    return RT_EOK;
}

rt_err_t relay_set(rt_bool_t on)
{
    if (!s_inited)
    {
        return -RT_ERROR;
    }
    relay_apply(on);
    return RT_EOK;
}

rt_bool_t relay_get(void)
{
    return s_on;
}
