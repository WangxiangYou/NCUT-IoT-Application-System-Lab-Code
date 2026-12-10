/*****************************************************************************
 *  5V 继电器模块驱动 —— 头文件
 *
 *  实现文件: drv_relay.c
 *  依赖接口(全部为 RT-Thread 官方设备接口): rt_pin_mode / rt_pin_write
 *
 *  为什么把触发电平做成宏: 5V 继电器模块多为"低电平吸合"(光耦+三极管倒相),
 *  但高电平吸合的模块同样常见。写死会导致上电状态与预期相反, 甚至误动作。
 *
 *  本头文件只暴露引脚配置与少量 API, 不含任何实现细节, 上层与硬件解耦。
 *****************************************************************************/
#ifndef __DRV_RELAY_H__
#define __DRV_RELAY_H__

#include <rtthread.h>

/* ---------------- 引脚与参数配置 ---------------- */
#ifndef RELAY_PIN
#define RELAY_PIN            10     /* IO -> GPIO10 -> 继电器模块 IN(按实际接线可改) */
#endif
#ifndef RELAY_ACTIVE_LEVEL
#define RELAY_ACTIVE_LEVEL   0       /* 吸合时的物理电平: 0=低电平触发(常见), 1=高电平触发 */
#endif

/* ---------------- 对外接口 ---------------- */
rt_err_t  relay_init(void);            /* 配置输出并置为断开(上电不误动作) */
rt_err_t  relay_set(rt_bool_t on);     /* RT_TRUE=吸合, RT_FALSE=断开 */
rt_bool_t relay_get(void);             /* 当前逻辑状态, 不受触发电平极性影响 */

#endif /* __DRV_RELAY_H__ */
