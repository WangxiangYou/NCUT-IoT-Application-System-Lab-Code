/*****************************************************************************
 *  sensor_pir —— 人体红外设备组件
 *
 *  PIR 与光敏/温湿度的本质差别：它不是"采一次得到连续量"，而是
 *  "当前电平 + 边沿事件"。统一接口只能表达前者，所以这里规定：
 *    value = 当前电平（1=有人，0=无人），unit = BOOL
 *    raw   = 累计边沿数（诊断用，能看出传感器是否在抖）
 *
 *  需要"等一次事件"的场景（而不是轮询电平），本组件不提供——
 *  那是阻塞语义，属于运行接口的事，硬塞进 read() 会让统一接口变异步。
 *  需要时由业务线程调 hcsr501_wait_event()，但那一步应当在组件内部
 *  被包装成 run_* 的一环，不是现在这一层的职责。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_sensor.h"
#include "drv_hcsr501.h"

static rt_err_t pir_op_init(dev_handle_t *d)
{
    (void)d;
    return hcsr501_init();
}

static rt_err_t pir_op_read(dev_handle_t *d, sensor_sample_t *out)
{
    int level;

    (void)d;

    rt_memset(out, 0, sizeof(*out));

    level = hcsr501_get_level();

    out->value     = (level != 0) ? 1.0f : 0.0f;
    out->raw       = hcsr501_edge_count();
    out->unit      = (rt_uint8_t)SENSOR_UNIT_BOOL;
    out->aux_valid = 0u;
    /* 电平读取不涉及校验，能读出来就是有效的。 */
    out->valid     = 1u;

    return RT_EOK;
}

static const sensor_ops_t s_pir_ops =
{
    pir_op_init,
    pir_op_read,
    RT_NULL,
};

const dev_handle_t dev_pir = { "pir", &s_pir_ops, RT_NULL };
