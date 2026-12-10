/*****************************************************************************
 *  Fan-4020-PWM-5V 风扇模块驱动 —— 头文件
 *
 *  实现文件: drv_fan.c
 *  依赖接口(全部为 RT-Thread 官方 PWM 设备接口):
 *    rt_device_pwm_register / rt_pwm_set_period / rt_pwm_set_pulse / rt_pwm_enable
 *
 *  模块资料: 规格书 K-2103-003(FAN-4020-PWM-5V, DF-4020M05B) + Waveshare wiki。
 *    4 线风扇, 5V / 0.27A / 1.35W, 工作电压 4.5~6.5V, 额定 7500RPM±10%
 *    (运行 3~5 分钟后), 滚珠轴承, 带极性保护与锁定自恢复。
 *
 *  === 线序: 规格书图纸与 wiki FAQ 说法相反, 接线前务必按实物确认 ===
 *  规格书第 7 页 NOTE: 红 (+)(3) / 黑 (-)(4) / 黄 FG(2) / 蓝 PWM(1)
 *  wiki FAQ 却写: 蓝 Tach / 黄 PWM, 并注明"不同批次颜色可能不同, 以实物为准"。
 *  本驱动只用了 PWM 线, 接错时 PWM 线等于悬空 —— 表现见下方第 4 条(全速)。
 *
 *  === 为什么要另起一个 PWM 设备、另用一个 LEDC 定时器 ===
 *  实验二的 drv_servo.c 已占用 LEDC TIMER_1 输出 50Hz 舵机信号,
 *  BSP 的 drivers/drv_pwm.c 占用 TIMER_0 且引脚写死 GPIO22。
 *  同一个 LEDC 定时器的所有通道共享频率, 风扇的 25kHz 绝不能挂到 TIMER_1,
 *  否则舵机 50Hz 会被一起改掉。故本驱动自注册官方 "fan" 设备,
 *  底层独占 TIMER_2 / CHANNEL_2, 与两者彻底隔离。
 *
 *  === 硬件接线与行为注意(依据规格书第 5 页 PWM CONTROL SIGNAL) ===
 *  1. 5V / 0.27A 需外部供电, 不能从 C6 板载取电, 且必须与开发板共地。
 *  2. 高信号 3.3~5V DC、低信号 ≤0.2V DC: C6 的 3.3V GPIO 可直接驱动,
 *     不需要电平转换(此前"3.3V 可能不认"的顾虑已被规格书排除)。
 *  3. 可接受频率 12~50kHz, 首选 25kHz; 100% 占空比=最大转速, 0%=停止。
 *  4. 控制线断开时风扇以最大速度旋转(规格书第 5 条)。即从上电到
 *     fan_init() 接管 GPIO 之前风扇本来就全速, 应用应尽早调用 fan_init()。
 *  5. FG(转速反馈)本驱动不接, 悬空即可。它是开集电极输出(规格书第 4 页,
 *     30V MAX); 若将来要接 C6 GPIO, 上拉必须接 3.3V 而非 5V, 否则会
 *     损坏芯片引脚。
 *
 *  本头文件只声明对外 API 与配置宏, 不含任何底层实现细节, 上层与硬件解耦。
 *****************************************************************************/
#ifndef __DRV_FAN_H__
#define __DRV_FAN_H__

#include <rtthread.h>

/* ---------------- 引脚与参数配置 ---------------- */
#ifndef FAN_PWM_PIN
#define FAN_PWM_PIN          20      /* PWM 线(多数批次为蓝线; 占位值, 按实物确认后修改) */
#endif
#ifndef FAN_PWM_HZ
#define FAN_PWM_HZ           25000   /* 规格书首选 25kHz, 可接受范围 12~50kHz */
#endif
#ifndef FAN_MIN_DUTY_PERCENT
#define FAN_MIN_DUTY_PERCENT 12      /* 规格书第 6 条: 停转后需 >10% 占空比才能起转, 取 12 留余量 */
#endif

#define FAN_DEV_NAME         "fan"   /* 注册的官方 PWM 设备名(与 "servo" / "pwm" 并存) */
#define FAN_CHANNEL          0       /* 本 fan 设备内部的通道号(非 LEDC 通道号) */
#define FAN_PWM_PERIOD_NS    ((rt_uint32_t)(1000000000ull / FAN_PWM_HZ))

/* 规格书实测的转速-占空比对照(PWM 5V / 25kHz), 明显非线性:
 *   100%->7500  75%->5600  50%->3700  25%->1800  0%->0 RPM
 * 本驱动输出的是"占空比"本身, 不换算也不保证转速, 别按线性去估 50%=3750 转。 */
/* ---------------- 对外接口 ---------------- */
rt_err_t    fan_init(void);                      /* 注册设备, 接管引脚并输出 0% 占空比(停转) */
rt_err_t    fan_set_duty(rt_uint8_t percent);    /* 设置占空比 0~100(百分比) */
rt_uint8_t  fan_get_duty(void);                  /* 当前设定占空比 */
rt_err_t    fan_off(void);                       /* 停转, 等价 fan_set_duty(0) */

#endif /* __DRV_FAN_H__ */
