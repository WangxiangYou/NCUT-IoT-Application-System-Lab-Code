#ifndef __RT_PORT_H__
#define __RT_PORT_H__

#include "rtthread.h"
#include "sdkconfig.h"
#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdio.h>
#include "spinlock.h"
#include "soc/intpri_reg.h"
#include "esp_macros.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_rom_sys.h"
#include "esp_heap_caps.h"
#include "esp_system.h"             /* required by esp_get_...() functions in portable.h. [refactor-todo] Update portable.h */
#define RT_SCHEDULER_NOT_START 0
#define RT_SCHEDULER_RUNNING 1
#define RT_SCHEDULER_SUSPEND 2

void rtt_enter_critical();
void rtt_exit_critical();
void rtt_start();
rt_base_t rt_scheduler_state();
rt_ubase_t rt_queue_messageswaiting( rt_mq_t xQueue );
rt_err_t rt_mq_send_from_isr(rt_mq_t mq, const void *buffer,rt_size_t size);
FORCE_INLINE_ATTR rt_bool_t rt_port_canYield()
{
    uint32_t threshold = REG_READ(INTPRI_CORE0_CPU_INT_THRESH_REG);
    /* when enter critical code, FreeRTOS will mask threshold to RVHAL_EXCM_LEVEL
     * and exit critical code, will recover threshold value (1). so threshold <= 1
     * means not in critical code
     */
    return (threshold <= 1) ? RT_TRUE : RT_FALSE;
}

#endif /* __RT_PORT_H__ */