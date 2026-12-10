#pragma once
#ifndef KEY_H
#define KEY_H
#include <rtthread.h>
#include "board.h"
#include <rtdevice.h>
#define LED_PIN    3               //引脚编号 
#define KEY1_PIN    0               //按键引脚定义
#define KEY2_PIN    1               
/* 按键状态枚举 */
typedef enum {
    KEY_IDLE,
    KEY_PRESSED,
    KEY_LONG_PRESS
} key_state_t;
extern int key1_val;
extern int key2_val;
#ifdef __cplusplus
extern "C" {
#endif

void pin_led_sample(void);

#ifdef __cplusplus
}
#endif

#endif