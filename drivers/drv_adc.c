/*
 * Copyright (c) 2021-2022, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2024-03-22
 */

#include <rtthread.h>
#include <rtdevice.h>
#include "drv_adc.h"
#include "driver/gpio.h"
#ifdef RT_USING_ADC
#define ADC_GET_IO_NUM(unit, channel) (adc_channel_io_map[unit][channel])
struct esp32_adc rt_esp32_adc = {0};
rt_int8_t rt_channnel_2_esp(rt_int8_t channel)
{
    adc_channel_t esp_channel;
    switch (channel)
    {
    case 0:
        esp_channel = ADC_CHANNEL_0;
        break;
    case 1:
        esp_channel = ADC_CHANNEL_1;
        break;
    case 2:
        esp_channel = ADC_CHANNEL_2;
        break;
    case 3:
        esp_channel = ADC_CHANNEL_3;
        break;
    case 4:
        esp_channel = ADC_CHANNEL_4;
        break;
    case 5:
        esp_channel = ADC_CHANNEL_5;
        break;
    case 6:
        esp_channel = ADC_CHANNEL_6;
        break;
    case 7:
        esp_channel = ADC_CHANNEL_7;
        break;
    default:
        esp_channel = -1;
        break;
    }
    return esp_channel;
}
rt_err_t mcu_adc_enabled(struct rt_adc_device *device, rt_int8_t channel, rt_bool_t enabled)
{
    adc_oneshot_unit_handle_t handle = ((struct esp32_adc *)device->parent.user_data)->rt_adc1_handle;
    esp_err_t err = ESP_OK;
    if (enabled == RT_TRUE)
    {
        adc_channel_t RT_ADC_CHANNEL = rt_channnel_2_esp(channel);
        adc_oneshot_chan_cfg_t rt_chan_config = {
            .bitwidth = ADC_BITWIDTH_DEFAULT,
            .atten = ADC_ATTEN_DB_11,
        };
        err = adc_oneshot_config_channel(handle, RT_ADC_CHANNEL, &rt_chan_config);
    }
    if (err == ESP_OK)
    {
        uint32_t io_num = ADC_GET_IO_NUM(ADC_UNIT_1, channel);
        err = gpio_set_pull_mode(io_num, GPIO_PULLDOWN_ONLY);
    }
    /* 显式返回结果——RT-Thread rt_adc_enable 检查
       返回值，缺失 return 为未定义行为 */
    return (err == ESP_OK) ? RT_EOK : -RT_ERROR;
}
rt_err_t mcu_adc_convert(struct rt_adc_device *device, rt_int8_t channel, rt_uint32_t *value)
{
    adc_oneshot_unit_handle_t handle = ((struct esp32_adc *)device->parent.user_data)->rt_adc1_handle;
    adc_channel_t RT_ADC_CHANNEL = rt_channnel_2_esp(channel);
    esp_err_t err = adc_oneshot_read(handle, RT_ADC_CHANNEL, value);
    /* 显式返回结果——rt_adc_read 检查返回值，
       缺失 return 为未定义行为 */
    return (err == ESP_OK) ? RT_EOK : -RT_ERROR;
}
rt_uint8_t mcu_adc_get_resolution(struct rt_adc_device *device)
{
    return ((struct esp32_adc *)device->parent.user_data)->resolution;
}
rt_int16_t mcu_adc_get_vref(struct rt_adc_device *device)
{
    return ((struct esp32_adc *)device->parent.user_data)->vref;
}
const static struct rt_adc_ops _mcu_adc_ops =
    {
        mcu_adc_enabled,
        mcu_adc_convert,
        mcu_adc_get_resolution,
        mcu_adc_get_vref,
};

int rt_hw_adc_init(void)
{
    /* resolution 改为 12（ESP32-C6 ADC 12 位）——
       原 2048 赋值给 rt_uint8_t 截断为 0，rt_adc_voltage 换算错误；
       vref 与 ADC_ATTEN_DB_11 满量程（约 3.1V）一致 */
    rt_esp32_adc.vref = (rt_int16_t)3100;
    rt_esp32_adc.resolution = (rt_uint8_t)12;
    adc_oneshot_unit_handle_t handle;
    adc_oneshot_unit_init_cfg_t rt_adc1_cfg = (adc_oneshot_unit_init_cfg_t){
        .unit_id = ADC_UNIT_1,
        .ulp_mode = ADC_ULP_MODE_DISABLE};
    ESP_ERROR_CHECK(adc_oneshot_new_unit(&rt_adc1_cfg, &rt_esp32_adc.rt_adc1_handle));
    rt_err_t err = rt_hw_adc_register(&rt_esp32_adc._adc, "adc", &_mcu_adc_ops, &rt_esp32_adc);
    return err;
}
INIT_BOARD_EXPORT(rt_hw_adc_init);

#endif
