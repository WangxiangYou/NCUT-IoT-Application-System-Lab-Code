/*****************************************************************************
 *  HC-SR501 人体红外感应(PIR)模块驱动 —— 头文件
 *
 *  实现文件: drv_hcsr501.c
 *  依赖接口(全部为 RT-Thread 官方设备接口, 见 components/drivers):
 *    rt_pin_mode / rt_pin_read / rt_pin_attach_irq / rt_pin_irq_enable
 *
 *  本头文件只声明对外 API 与引脚配置, 不包含任何实现细节,
 *  上层(应用/其他模块)通过本文件使用 PIR, 与 GPIO 硬件解耦。
 *****************************************************************************/
#ifndef __DRV_HCSR501_H__
#define __DRV_HCSR501_H__

#include <rtthread.h>

/* ---------------- 引脚与参数配置 ---------------- */
#ifndef HCSR501_PIN
#define HCSR501_PIN             21       /* OUT -> GPIO21(SDIO_DATA1 复用脚, 按实际接线可改) */
#endif
#define HCSR501_DEBOUNCE_MS     50      /* 边沿去抖: 两次有效边沿的最小间隔 */

/* ---------------- 对外接口 ---------------- */
rt_err_t     hcsr501_init(void);                 /* 配置输入 + 双边沿外部中断 */
int          hcsr501_get_level(void);             /* 当前电平: 1=检测到人体, 0=无人 */
rt_uint32_t  hcsr501_edge_count(void);           /* 自启动以来累计边沿数(升+降) */
rt_uint32_t  hcsr501_last_rise_ms(void);         /* 最近上升沿时刻(ms, 0=无) */
rt_uint32_t  hcsr501_last_fall_ms(void);         /* 最近下降沿时刻(ms, 0=无) */
rt_uint32_t  hcsr501_last_edge_ms(void);         /* 最近任意边沿时刻(ms) */
rt_err_t     hcsr501_wait_event(rt_int32_t ms); /* 阻塞等待一次人体事件(ms<0=永久等待) */

#endif /* __DRV_HCSR501_H__ */
