
#include <string.h>
#include "esp_log.h"
#include "drv_hwtimer.h"
#include <stdio.h>
#include <stdlib.h>
#include "ssd1306.h"
#include "rtthread.h"
#include "rtdevice.h"

#define THREAD_PRIORITY 25
#define THREAD_STACK_SIZE 512
#define THREAD_TIMESLICE 5

//自定义OLED显示库
//...