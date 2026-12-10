#include "sdkconfig.h"
#include <string.h>
#include "esp_log.h"
#include "rtthread.h"
#include "port.h"
#include <stdio.h>
static rt_base_t level = 0;
static rt_base_t critical_nesting = 0;
static rt_base_t rt_running = RT_FALSE;

void rtt_enter_critical(void)
{
    if (critical_nesting == 0)
    {
        level = rt_hw_interrupt_disable();
    }
    critical_nesting += 1;
}

void rtt_exit_critical(void)
{
    critical_nesting -= 1;
    if (critical_nesting == 0)
    {
        rt_hw_interrupt_enable(level);
    }
}
void rtt_start()
{
    rt_running = RT_TRUE;
#ifdef ESP_PLATFORM
    extern int rtthread_startup(void);
    rtthread_startup();
#endif
}
rt_base_t rt_scheduler_state()
{
    rt_base_t ans;

    if (rt_running == RT_FALSE)
    {
        ans = RT_SCHEDULER_NOT_START;
    }
    else
    {
        if (rt_critical_level() == 0)
        {
            ans = RT_SCHEDULER_RUNNING;
        }
        else
        {
            ans = RT_SCHEDULER_SUSPEND;
        }
    }
    return ans;
}
struct _reent *__getreent(void)
{
    // No lock needed because if this changes, we won't be running anymore.
    struct _reent *ret;
    ret = _GLOBAL_REENT;
    return ret;
}

rt_ubase_t rt_queue_messageswaiting(rt_mq_t xQueue)
{
    rt_ubase_t uxReturn = 0;
    rt_uint8_t type;
    rt_base_t level;
    RT_ASSERT(xQueue != RT_NULL);
    level = rt_hw_interrupt_disable();
    uxReturn = xQueue->entry;
    rt_hw_interrupt_enable(level);
    return uxReturn;
}

/* ---------------------------------------------------- Variables ------------------------------------------------------
 *
 * ------------------------------------------------------------------------------------------------------------------ */

static const char *TAG = "cpu_start";

// --------------------- App Start-up ----------------------

/* [refactor-todo]: See if we can include this through a header */
//extern void esp_startup_start_app_common(void);

void esp_startup_start_app(void)
{
    // esp_startup_start_app_common();

    ESP_EARLY_LOGI(TAG, "Starting scheduler.");
    // vTaskStartScheduler();
    rtt_start();
}
