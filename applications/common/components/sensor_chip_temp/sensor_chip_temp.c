/*****************************************************************************
 *  sensor_chip_temp —— 芯片结温设备组件
 *
 *  这是唯一一个底层走芯片厂商私有 API 的传感器（RT-Thread 设备框架在本
 *  BSP 没有"片内温度传感器"这类设备）。私有 API 只出现在 drv_chip_temp.c
 *  内部，本组件与统一接口仍然只见 rt_err_t 与 float。
 *
 *  使用提醒（写报告时要用）：测的是**结温**，不是环境温度；
 *  芯片自身发热会让读数比环境偏高 2~5℃；精度约 ±1~3℃。
 *  只能看趋势，不能当温度计。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_sensor.h"
#include "drv_chip_temp.h"

static rt_err_t chip_temp_op_init(dev_handle_t *d)
{
    (void)d;
    return chip_temp_init();
}

static rt_err_t chip_temp_op_read(dev_handle_t *d, sensor_sample_t *out)
{
    float    celsius = 0.0f;
    rt_err_t ret;

    (void)d;

    rt_memset(out, 0, sizeof(*out));

    ret = chip_temp_read(&celsius);
    if (ret != RT_EOK)
    {
        return ret;
    }

    out->value     = celsius;
    out->unit      = (rt_uint8_t)SENSOR_UNIT_CELSIUS;
    out->aux_valid = 0u;
    out->valid     = 1u;

    return RT_EOK;
}

static const sensor_ops_t s_chip_temp_ops =
{
    chip_temp_op_init,
    chip_temp_op_read,
    RT_NULL,
};

const dev_handle_t dev_chip_temp = { "chip_temp", &s_chip_temp_ops, RT_NULL };
