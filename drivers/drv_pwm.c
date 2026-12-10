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
#include "drv_pwm.h"

#ifdef RT_USING_PWM
rt_bool_t PWM_RUNNING = RT_FALSE;
struct esp_pwm
{
    struct rt_device_pwm rt_esp_pwm;
    ledc_channel_config_t *esp_channel_cfg;
    ledc_timer_config_t *esp_timer_cfg;
};
struct esp_pwm rt_pwm = {0};
ledc_timer_config_t ledc_timer =
    {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .clk_cfg = LEDC_AUTO_CLK};

ledc_channel_config_t ledc_channel =
    {
        .channel=LEDC_CHANNEL_0,
        .gpio_num = 22,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_sel = LEDC_TIMER_0};
rt_err_t mcu_pwm_control(struct rt_device_pwm *device, int cmd, void *arg)
{
    struct esp_pwm *pwm = (struct esp_pwm *)(device->parent.user_data);
    struct rt_pwm_configuration *configuration = (struct rt_pwm_configuration *)arg;
    switch (cmd)
    {
    case PWM_CMD_ENABLE:
        ESP_ERROR_CHECK(ledc_timer_config(pwm->esp_timer_cfg));
        ESP_ERROR_CHECK(ledc_channel_config(pwm->esp_channel_cfg));
        PWM_RUNNING = RT_TRUE;
        break;
    case PWM_CMD_DISABLE:
        ESP_ERROR_CHECK(ledc_stop(LEDC_LOW_SPEED_MODE, configuration->channel, 1));
        break;
    case PWM_CMD_SET_PERIOD:
        pwm->esp_timer_cfg->freq_hz = 1000000000 / configuration->period;
        pwm->esp_channel_cfg->channel = configuration->channel;
        break;
    case PWM_CMD_SET_PULSE:
        if (!PWM_RUNNING)
        {
            rt_uint32_t duty;
            float period_ns = 1000000000.0 / pwm->esp_timer_cfg->freq_hz; // 计算周期（以纳秒为单位）
            float pulse_ns = configuration->pulse;                        // 输入的脉冲宽度（以纳秒为单位）
            float duty_float = (pulse_ns / period_ns) * ((1 << 13) - 1);
            duty = (rt_uint32_t)duty_float;
            pwm->esp_channel_cfg->duty = duty;
        }
        else
        {
            // rt_kprintf("pulse is %d\n",configuration->pulse);
            rt_uint32_t duty;
            float period_ns = 1000000000.0 / pwm->esp_timer_cfg->freq_hz; // 计算周期（以纳秒为单位）
            float pulse_ns = configuration->pulse;                        // 输入的脉冲宽度（以纳秒为单位）
            float duty_float = (pulse_ns / period_ns) * ((1 << 13) - 1);
            duty = (rt_uint32_t)duty_float;
            // rt_kprintf("duty is %d\n",(int)duty);
            ESP_ERROR_CHECK(ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty));
            ESP_ERROR_CHECK(ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0));
        }
        break;
    default:
        break;
    }
}

const static struct rt_pwm_ops _mcu_pwm_ops =
    {
        mcu_pwm_control,
};

int rt_hw_pwm_init(void)
{
    rt_pwm.esp_channel_cfg = &ledc_channel;
    rt_pwm.esp_timer_cfg = &ledc_timer;
    rt_err_t err = rt_device_pwm_register(&rt_pwm.rt_esp_pwm, "pwm", &_mcu_pwm_ops, &rt_pwm);
    return err;
}
INIT_BOARD_EXPORT(rt_hw_pwm_init);

#endif
