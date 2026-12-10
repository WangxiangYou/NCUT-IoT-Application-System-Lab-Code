#ifndef __TIMESTAMP_DEMO_H__
#define __TIMESTAMP_DEMO_H__

#include <rtthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <math.h>

// 函数声明
void timestamp_demo_init(void);
int64_t get_hardware_timestamp_us(void);
int64_t get_system_timestamp_ms(void);
int64_t get_rtos_timestamp_ticks(void);
int64_t calculate_time_offset(int64_t t1, int64_t t2, int64_t t3, int64_t t4);

#endif