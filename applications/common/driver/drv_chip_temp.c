/*****************************************************************************
 *  ESP32-C6 片内温度传感器驱动 —— 实现文件
 *
 *  官方接口: temperature_sensor_install / enable / get_celsius / disable
 *           (ESP-IDF 官方驱动, 源码 libraries/driver/temperature_sensor/temperature_sensor.c
 *            已由 libraries/SConscript 第 414 行编入工程)
 *
 *  === 为什么必须加互斥锁 ===
 *  temperature_sensor_get_celsius() 内部要启动一次 ADC 转换并等待完成(约几 ms)。
 *  若两个线程(例如 msh 命令与采集线程)同时进来, 会互相打乱转换时序,
 *  读数失真甚至返回 ESP_FAIL。因此把"读一次温度"的整个过程串行化。
 *
 *  === 关于接口破例 ===
 *  片内温度传感器没有对应的 RT-Thread 设备类, 只能用芯片厂商驱动(见头文件说明)。
 *  该依赖仅存在于本 .c 内, 头文件不含任何 ESP-IDF 头, 上层零感知 ——
 *  与本目录 drv_dht11 / drv_irtrans 的处理方式一致。
 *
 *  算法与量程沿用实验三旧版片内温度驱动(原 IoT_wsn_03/drv_temp.c, 已实测编译通过;
 *  该旧文件已于 2026-11-10 随实验三整理删除)。本驱动状态完全独立,
 *  不与其它驱动 include 对方, 也不共享全局变量。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include "driver/temperature_sensor.h"
#include "drv_chip_temp.h"

/* ---------------- 模块内部状态 ---------------- */
static temperature_sensor_handle_t s_tsens  = RT_NULL;   /* 官方驱动句柄 */
static struct rt_mutex             s_mtx;                 /* 采样互斥锁 */
static rt_bool_t                   s_inited = RT_FALSE;

/*****************************************************************************
 * 初始化: 安装并使能片内温度传感器
 *****************************************************************************/
rt_err_t chip_temp_init(void)
{
    rt_err_t  rt_err;
    esp_err_t err;
    temperature_sensor_config_t cfg =
        TEMPERATURE_SENSOR_CONFIG_DEFAULT(CHIP_TEMP_RANGE_MIN, CHIP_TEMP_RANGE_MAX);

    if (s_inited)
    {
        return RT_EOK;
    }

    /* 用优先级继承标志: 高优先级线程等待低优先级线程释放采样锁时不至于被中等
       优先级任务无限期抢占(优先级反转)。 */
    rt_err = rt_mutex_init(&s_mtx, "ctmp_mtx", RT_IPC_FLAG_PRIO);
    if (rt_err != RT_EOK)
    {
        return rt_err;
    }

    err = temperature_sensor_install(&cfg, &s_tsens);
    if (err != ESP_OK)
    {
        return -RT_ERROR;
    }

    err = temperature_sensor_enable(s_tsens);
    if (err != ESP_OK)
    {
        /* 使能失败要卸掉已经安装好的驱动, 避免占用句柄且下次 init 反复失败 */
        (void)temperature_sensor_uninstall(s_tsens);
        s_tsens = RT_NULL;
        return -RT_ERROR;
    }

    s_inited = RT_TRUE;
    return RT_EOK;
}

/*****************************************************************************
 * 读一次结温(℃)。celsius 不能为 RT_NULL, 且必须先 chip_temp_init()。
 *****************************************************************************/
rt_err_t chip_temp_read(float *celsius)
{
    esp_err_t err;

    if (!s_inited || celsius == RT_NULL || s_tsens == RT_NULL)
    {
        return -RT_ERROR;
    }

    /* 临界区: ADC 转换期间不允许并发进入 */
    if (rt_mutex_take(&s_mtx, RT_WAITING_FOREVER) != RT_EOK)
    {
        return -RT_ERROR;
    }
    err = temperature_sensor_get_celsius(s_tsens, celsius);
    rt_mutex_release(&s_mtx);

    return (err == ESP_OK) ? RT_EOK : -RT_ERROR;
}
