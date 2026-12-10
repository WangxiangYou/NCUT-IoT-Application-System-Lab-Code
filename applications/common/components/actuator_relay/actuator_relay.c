/*****************************************************************************
 *  actuator_relay —— 继电器设备组件
 *
 *  取值域只接受 0 与 1。不接受"任意非零即吸合"：那会让误传 2、-1、255
 *  这类值悄悄动作，而调用方以为参数被校验过。
 *
 *  触发电平极性（RELAY_ACTIVE_LEVEL）留在 drv_relay.c 内部处理，
 *  本层只表达逻辑意义上的"吸合/断开"。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_actuator.h"
#include "drv_relay.h"

static rt_err_t relay_op_init(dev_handle_t *d)
{
    (void)d;
    return relay_init();
}

static rt_err_t relay_op_set(dev_handle_t *d, rt_int32_t value)
{
    (void)d;

    if ((value != 0) && (value != 1))
    {
        return -RT_EINVAL;
    }
    return relay_set((value != 0) ? RT_TRUE : RT_FALSE);
}

static rt_err_t relay_op_get(dev_handle_t *d, rt_int32_t *value)
{
    (void)d;
    *value = (relay_get() == RT_TRUE) ? 1 : 0;
    return RT_EOK;
}

static const actuator_ops_t s_relay_ops =
{
    relay_op_init,
    relay_op_set,
    relay_op_get,
    RT_NULL,
};

const dev_handle_t dev_relay = { "relay", &s_relay_ops, RT_NULL };
