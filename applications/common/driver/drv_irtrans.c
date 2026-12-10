/*****************************************************************************
 *  YS-IR05F / IR05T 红外编解码模块驱动 —— 实现文件
 *
 *  === 本驱动只使用 RT-Thread 官方设备接口 ===
 *    rt_device_find / rt_device_open / rt_device_control / rt_device_write
 *  官方框架: components/drivers/serial/dev_serial.c (serial V1),
 *            components/drivers/include/drivers/dev_serial.h。
 *  "uart1" 设备由 BSP 用官方 rt_hw_serial_register 注册, 启用条件与工程里
 *  手加 RT_USING_ADC / RT_USING_PWM 再用官方 rt_adc_* / rt_pwm_* 完全同性质:
 *  只在 rtconfig.h 启用 RT_USING_UART1, 之后一律走官方 API。
 *
 *  不调用 BSP drivers/drv_uart.c 里的任何 mcu_* 内部函数, 不包含任何
 *  ESP-IDF / HAL / LL 头文件, 也不自己配置 UART 寄存器 —— 与 BSP 作者的
 *  实现彻底解耦, 作者代码只作为驱动层存在, 不作为本文件的依据。
 *
 *  === 二进制安全性 ===
 *  官方 dev_serial.c 的 rt_serial_write 只有在设备以 RT_DEVICE_FLAG_STREAM
 *  打开时, 才会把数据里的 0x0A 改写成 0x0D 0x0A。本驱动显式用
 *  RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX 打开(不带 STREAM),
 *  因此 236 字节红外码可以原样送达, 不会多出字节。
 *
 *  === 为什么不用 ESP-IDF 的 uart_write_bytes ===
 *  本 BSP 的 libraries/driver/uart/uart.c 把 uart_driver_install() 整段注释掉了,
 *  uart_write_bytes() 依赖的 p_uart_obj 永远为 NULL, 该路径不可用。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include "drv_irtrans.h"

static rt_bool_t   s_inited = RT_FALSE;
static rt_device_t s_uart   = RT_NULL;

/*****************************************************************************
 * 初始化: 找到官方 "uart1" 设备, 按 9600-8N1 配置。
 *
 * === 为什么要从设备继承当前 config, 而不是用 RT_SERIAL_CONFIG_DEFAULT ===
 * 官方 dev_serial.c 的 RT_DEVICE_CTRL_CONFIG 分支有一句:
 *   if (pconfig->bufsz != serial->config.bufsz && serial->parent.ref_count)
 *       return -RT_EBUSY;      (设备已打开时不允许改缓冲区大小)
 * BSP 给 UART1 初始化的 bufsz 是 256(drv_uart.c 的 default_uart_config),
 * 而 RT_SERIAL_CONFIG_DEFAULT 的 bufsz 是 RT_SERIAL_RB_BUFSZ(本工程=64)。
 * 若直接传默认配置, 设备已被 BSP 预打开(ref_count>0) -> 官方框架直接返回
 * -RT_EBUSY, 连底层 ops->configure 都不会调用, 波特率也设不上。
 * 实测现象: irtrans_init: FAIL。故以设备当前 config 为基准, 只改通信参数。
 *****************************************************************************/
rt_err_t irtrans_init(void)
{
    struct rt_serial_device *serial;
    struct serial_configure   cfg;

    if (s_inited)
    {
        return RT_EOK;
    }

    s_uart = rt_device_find(IRTRANS_DEV_NAME);
    if (s_uart == RT_NULL)
    {
        return -RT_ERROR;
    }

    /* BSP 会预打开非控制台 UART; 仅在没人打开过时才 open, 避免无谓增加 ref_count。
       不带 RT_DEVICE_FLAG_STREAM: 见文件头的二进制安全说明。 */
    if (s_uart->ref_count == 0)
    {
        if (rt_device_open(s_uart,
                           RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX) != RT_EOK)
        {
            return -RT_ERROR;
        }
    }

    /* parent 是 struct rt_serial_device 的首成员, 用官方宏安全取回设备配置 */
    serial = rt_container_of(s_uart, struct rt_serial_device, parent);
    cfg   = serial->config;      /* 继承 bufsz=256, 不触发 -RT_EBUSY */
    cfg.baud_rate = BAUD_RATE_9600;
    cfg.data_bits = DATA_BITS_8;
    cfg.stop_bits = STOP_BITS_1;
    cfg.parity    = PARITY_NONE;

    if (rt_device_control(s_uart, RT_DEVICE_CTRL_CONFIG, &cfg) != RT_EOK)
    {
        return -RT_ERROR;
    }

    s_inited = RT_TRUE;
    return RT_EOK;
}

/*****************************************************************************
 * 发送: 整帧写入官方 serial 设备。红外码中间不能插入其它字节, 故要求
 * rt_device_write 一次写满 len, 否则判失败。
 *****************************************************************************/
rt_err_t irtrans_send(const rt_uint8_t *frame, rt_size_t len)
{
    rt_size_t written;

    if (!s_inited || frame == RT_NULL || len == 0 || s_uart == RT_NULL)
    {
        return -RT_ERROR;
    }

    written = rt_device_write(s_uart, 0, (const void *)frame, len);
    return (written == len) ? RT_EOK : -RT_ERROR;
}

rt_err_t irtrans_send_frame(const rt_uint8_t frame[IRTRANS_FRAME_LEN])
{
    return irtrans_send(frame, IRTRANS_FRAME_LEN);
}
