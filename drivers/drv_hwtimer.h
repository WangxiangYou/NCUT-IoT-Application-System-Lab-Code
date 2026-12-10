#include <rtthread.h>
#include <rtdevice.h>
#include "driver/gptimer.h"
#include <rtconfig.h>

#ifdef RT_USING_HWTIMER
int rt_hwtimer_init(void);
#endif