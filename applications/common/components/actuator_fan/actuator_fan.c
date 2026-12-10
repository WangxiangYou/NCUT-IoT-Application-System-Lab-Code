/*****************************************************************************
 *  actuator_fan —— 风扇设备组件
 *
 *  取值域 0..100（占空比百分比）。
 *
 *  驱动内部有一条硬件特性（1..11 会自动抬到 12，因为停转后需 >10% 才能起转）。
 *  本组件**不替调用方做这个补偿**，也不在接口层伪装成"设 5 就转 5"：
 *  get 返回的是驱动实际生效的占空比，调用方想确认补偿是否发生，
 *  设完再 get 一次即可。把它藏起来等于制造第二个真相。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_actuator.h"
#include "drv_fan.h"

static rt_err_t fan_op_init(dev_handle_t *d)
{
    (void)d;
    return fan_init();
}

static rt_err_t fan_op_set(dev_handle_t *d, rt_int32_t value)
{
    (void)d;

    if ((value < 0) || (value > 100))
    {
        return -RT_EINVAL;
    }
    return fan_set_duty((rt_uint8_t)value);
}

static rt_err_t fan_op_get(dev_handle_t *d, rt_int32_t *value)
{
    (void)d;
    *value = (rt_int32_t)fan_get_duty();
    return RT_EOK;
}

static const actuator_ops_t s_fan_ops =
{
    fan_op_init,
    fan_op_set,
    fan_op_get,
    RT_NULL,
};

const dev_handle_t dev_fan = { "fan", &s_fan_ops, RT_NULL };
