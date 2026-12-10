/*****************************************************************************
 *  SG90 舵机驱动 —— 头文件
 *
 *  实现文件: drv_servo.c
 *  依赖接口(全部为 RT-Thread 官方 PWM 设备接口):
 *    rt_device_pwm_register / rt_pwm_set_period / rt_pwm_set_pulse / rt_pwm_enable
 *
 *  接线: 信号线(橙) -> GPIO15;
 *        电源线(红) -> 外部 5V(建议, 与开发板共地!);
 *        地线(棕)   -> GND(必须与开发板共地)。
 *
 *  时序: 50Hz(周期 20ms), 脉宽 0.5ms~2.5ms 线性对应 0°~180°
 *        (SG90 常规参数; 个体差异可用 SERVO_PULSE_MIN_NS/MAX_NS 微调校准)
 *****************************************************************************/
#ifndef __DRV_SERVO_H__
#define __DRV_SERVO_H__

#include <rtthread.h>

/* ---------------- 引脚与参数配置 ---------------- */
#ifndef SERVO_PIN
#define SERVO_PIN            15        /* 信号线 -> GPIO15 */
#endif
#define SERVO_DEV_NAME       "servo"   /* 注册的官方 PWM 设备名 */
#define SERVO_CHANNEL        0         /* 本设备唯一通道号(调用官方接口时的参数) */
#define SERVO_FREQ_HZ        50        /* 舵机标准 50Hz */
#define SERVO_PERIOD_NS      20000000u /* 50Hz -> 周期 20ms(官方接口单位: ns) */
#define SERVO_PULSE_MIN_NS   500000u   /* 0.5ms -> 0°   */
#define SERVO_PULSE_MAX_NS   2500000u  /* 2.5ms -> 180° */
#define SERVO_PULSE_90_NS    1500000u  /* 1.5ms -> 90°(上电初始位置) */
#define SERVO_ANGLE_MIN      0
#define SERVO_ANGLE_MAX      180

/* ---------------- 对外接口 ---------------- */
rt_err_t     servo_init(void);               /* 注册 "servo" 设备并输出 90° */
rt_err_t     servo_set_angle(int angle);     /* 设置角度(0~180 整数) */
int          servo_get_angle(void);          /* 查询当前角度 */
rt_uint32_t  servo_get_pulse(void);          /* 查询当前脉宽(ns) */

#endif /* __DRV_SERVO_H__ */
