/*
 * Copyright (c) 2021-2022, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2024-03-22
 */

#include "drv_hwtimer.h"
#include "esp_log.h"
#ifdef RT_USING_HWTIMER
struct esp32_hwtimer
{
    gptimer_handle_t esp_hwtimer_handle;
    rt_hwtimer_t rt_hwtimer_handle;
};
struct esp32_hwtimer rt_hwtimer = {0};
rt_uint8_t count = 1;
bool esp_timer_on_alarm_cb(gptimer_handle_t timer, const gptimer_alarm_event_data_t *edata, void *user_ctx)
{
    rt_interrupt_enter();
    rt_device_hwtimer_isr((rt_hwtimer_t *)user_ctx);
    rt_interrupt_leave();
}
void timer_init(struct rt_hwtimer_device *timer, rt_uint32_t state)
{
    gptimer_handle_t gptimer = ((struct esp32_hwtimer *)timer->parent.user_data)->esp_hwtimer_handle;
    ESP_ERROR_CHECK(gptimer_enable(gptimer));
    rt_kprintf("end init\n");
}
rt_err_t timer_start(struct rt_hwtimer_device *timer, rt_uint32_t cnt, rt_hwtimer_mode_t mode)
{
    rt_kprintf("enter start\n");
    gptimer_handle_t gptimer = ((struct esp32_hwtimer *)timer->parent.user_data)->esp_hwtimer_handle;
    gptimer_alarm_config_t alarm_config1 = {
        .alarm_count = cnt,
        .flags.auto_reload_on_alarm = (mode == HWTIMER_MODE_ONESHOT) ? 0 : 1,
        .reload_count = 0 // rtt和esp-idf中reload含义不同，esp-idf中reload_count代表了每次计时器发出警告之后重载的值，rtt中reload为在cycle为0之后重新给cycle赋值的值
    };
    ESP_ERROR_CHECK(gptimer_set_alarm_action(gptimer, &alarm_config1));
    ESP_ERROR_CHECK(gptimer_start(gptimer));
    return RT_EOK;
}
void timer_stop(struct rt_hwtimer_device *timer)
{
    gptimer_handle_t gptimer = ((struct esp32_hwtimer *)timer->parent.user_data)->esp_hwtimer_handle;
    ESP_ERROR_CHECK(gptimer_stop(gptimer));
}
rt_uint32_t timer_counter_get(struct rt_hwtimer_device *timer)
{
    gptimer_handle_t gptimer = ((struct esp32_hwtimer *)timer->parent.user_data)->esp_hwtimer_handle;
    // get count number
    uint64_t value;
    ESP_ERROR_CHECK(gptimer_get_raw_count(gptimer, &value));
    return (rt_uint32_t)value;
}
rt_err_t timer_ctrl(struct rt_hwtimer_device *timer, rt_uint32_t cmd, void *args)
{
    return RT_EOK;
}
const static struct rt_hwtimer_ops _mcu_hwtimer_ops =
    {
        timer_init,
        timer_start,
        timer_stop,
        timer_counter_get,
        timer_ctrl,

};
static const struct rt_hwtimer_info _hwtimer_info =
    {
        .maxfreq = 1000000UL,
        .minfreq = 1000000UL,
        .maxcnt = 0xFFFFFFFF,
        .cntmode = HWTIMER_CNTMODE_UP};
int rt_hwtimer_init(void)
{
    gptimer_config_t timer_config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    ESP_ERROR_CHECK(gptimer_new_timer(&timer_config, &rt_hwtimer.esp_hwtimer_handle));
    gptimer_event_callbacks_t cbs = {
        .on_alarm = esp_timer_on_alarm_cb,
    };
    ESP_ERROR_CHECK(gptimer_register_event_callbacks(rt_hwtimer.esp_hwtimer_handle, &cbs, &rt_hwtimer.rt_hwtimer_handle));
    rt_hwtimer.rt_hwtimer_handle.ops = &_mcu_hwtimer_ops;
    rt_hwtimer.rt_hwtimer_handle.info = &_hwtimer_info;
    return rt_device_hwtimer_register(&rt_hwtimer.rt_hwtimer_handle, "hwtimer", &rt_hwtimer);
}
INIT_BOARD_EXPORT(rt_hwtimer_init);
#endif