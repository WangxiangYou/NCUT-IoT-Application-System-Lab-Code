/*****************************************************************************
 *  actuator_servo —— SG90 舵机设备组件
 *
 *  取值域 0..180（度）。越界返回 -RT_EINVAL，不静默截断：
 *  截断会让调用方以为"设置成功了"，而实际角度与请求不符，
 *  这类静默失败在联调时极难定位。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_actuator.h"
#include "drv_servo.h"

static rt_err_t servo_op_init(dev_handle_t *d)
{
    (void)d;
    return servo_init();
}

static rt_err_t servo_op_set(dev_handle_t *d, rt_int32_t value)
{
    (void)d;

    if ((value < SERVO_ANGLE_MIN) || (value > SERVO_ANGLE_MAX))
    {
        return -RT_EINVAL;
    }
    return servo_set_angle((int)value);
}

static rt_err_t servo_op_get(dev_handle_t *d, rt_int32_t *value)
{
    (void)d;
    *value = (rt_int32_t)servo_get_angle();
    return RT_EOK;
}

static const actuator_ops_t s_servo_ops =
{
    servo_op_init,
    servo_op_set,
    servo_op_get,
    RT_NULL,        /* 舵机没有变长字节流输出 */
};

const dev_handle_t dev_servo = { "servo", &s_servo_ops, RT_NULL };
