/*****************************************************************************
 *  sensor_ldr —— 光敏电阻设备组件
 *
 *  本文件只做一件事：把 drv_ldr 的专用 API 翻译成统一的传感器接口。
 *  业务层从此不需要知道"光敏"、"ADC 通道"、"lux 换算"这些细节，
 *  只知道"这里有一个按 LUX 量纲读数的传感器"。
 *
 *  为什么保留 drv_ldr.c 不动：本阶段只新增一层，旧调用点（实验二/三/五）
 *  仍按老方式工作；等所有装配点切换完毕，旧驱动才会被收进组件内部。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_sensor.h"
#include "drv_ldr.h"

static rt_err_t ldr_op_init(dev_handle_t *d)
{
    (void)d;
    return ldr_init();
}

static rt_err_t ldr_op_read(dev_handle_t *d, sensor_sample_t *out)
{
    ldr_data_t src;
    rt_err_t   ret;

    (void)d;

    rt_memset(out, 0, sizeof(*out));
    ret = ldr_read(&src);
    if (ret != RT_EOK)
    {
        return ret;
    }

    out->value     = (float)src.lux;
    out->raw       = src.raw;
    out->unit      = (rt_uint8_t)SENSOR_UNIT_LUX;
    out->aux_valid = 0u;
    /* valid=FALSE 表示超出量程（极暗/极亮饱和），此时 raw 仍可信、lux 不可信。
     * 统一结构用 valid 表达同一语义，调用方据此决定是否采信 value。 */
    out->valid     = (src.valid == RT_TRUE) ? 1u : 0u;

    return RT_EOK;
}

static rt_err_t ldr_op_reconfig(dev_handle_t *d)
{
    (void)d;
    return ldr_reconfigure();
}

static const sensor_ops_t s_ldr_ops =
{
    ldr_op_init,
    ldr_op_read,
    ldr_op_reconfig,
};

const dev_handle_t dev_ldr = { "ldr", &s_ldr_ops, RT_NULL };
