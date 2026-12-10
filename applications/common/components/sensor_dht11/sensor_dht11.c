/*****************************************************************************
 *  sensor_dht11 —— 温湿度设备组件
 *
 *  这是第一个"一个器件两种量"的组件，也是统一采样结构 sensor_sample_t
 *  设计是否够用的第一块试金石：
 *    value     = 温度（主量，C）
 *    aux       = 湿度（伴生量，%RH）
 *    aux_valid = 1
 *    raw       = 40 bit 原始帧的前 4 字节，诊断用
 *
 *  注意 DHT11 单次读取最坏约 3 s（驱动内部重试 + 位宽等待），
 *  绝不能放在高优先级线程里调用。本组件不改变这一点，也不替调用方做线程决策。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_sensor.h"
#include "drv_dht11.h"

static rt_err_t dht11_op_init(dev_handle_t *d)
{
    (void)d;
    return dht11_init();
}

static rt_err_t dht11_op_read(dev_handle_t *d, sensor_sample_t *out)
{
    dht11_data_t src;
    rt_err_t     ret;

    (void)d;

    rt_memset(out, 0, sizeof(*out));
    ret = dht11_read(&src);
    if (ret != RT_EOK)
    {
        return ret;
    }

    out->value     = (float)src.temp;
    out->aux       = (float)src.humi;
    out->aux_valid = 1u;
    out->unit      = (rt_uint8_t)SENSOR_UNIT_CELSIUS;
    out->valid     = (src.valid == RT_TRUE) ? 1u : 0u;

    /* 保留原始 40 bit 帧的前 4 字节：校验和字节不含信息，
     * 前 4 字节恰好是 湿度整数/湿度小数/温度整数/温度小数。 */
    out->raw = ((rt_uint32_t)src.raw[0] << 24)
             | ((rt_uint32_t)src.raw[1] << 16)
             | ((rt_uint32_t)src.raw[2] << 8)
             | ((rt_uint32_t)src.raw[3]);

    return RT_EOK;
}

/* DHT11 没有"模式切换后需要重配"的硬件状态，填 RT_NULL。 */
static const sensor_ops_t s_dht11_ops =
{
    dht11_op_init,
    dht11_op_read,
    RT_NULL,
};

const dev_handle_t dev_dht11 = { "dht11", &s_dht11_ops, RT_NULL };
