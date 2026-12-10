/*****************************************************************************
 * 板载 RGB LED（WS2812B）—— 实验四编程练习 (2)
 *
 * 硬件：GPIO8，单线 GRB 时序；时序参数来自已烧录验证的
 *       applications/01_blink_LED/blink.TXT（用户 2026-11-14 确认可用）。
 *
 * 为什么只在数据帧期间关中断：
 *   官方 RT-Thread 中断管理文档要求 rt_hw_interrupt_disable() 的临界区"非常短"。
 *   24 bit 数据约 30 us 必须连续；而 WS2812B 的 RES(≥50 us) 只是保持低电平，
 *   期间中断可正常响应，所以 RES 阶段放在开中断之后执行。
 *   且 WS2812B 内部锁存，一帧发完颜色保持，不需要周期刷新 ——
 *   只在客户端数变化 / 模式切换时发一帧，关中断次数极少。
 *
 * 对外头文件不含 ESP-IDF / HAL 类型（公共驱动约定）；
 * gpio_config/gpio_set_level 仅留在本 .c 内，属"手册例程的必要破例"。
 *****************************************************************************/
#ifndef __DRV_RGB_H__
#define __DRV_RGB_H__

#include <rtthread.h>

#define RGB_LED_PIN          8      /* 板载 WS2812B 数据脚 */
#define RGB_LED_BRIGHTNESS   30     /* 0..255，低亮度避免刺眼 */
#define RGB_RSSI_MIN_BRIGHT  3      /* RSSI 最弱时的亮度下限（保证仍可见） */

/* 配置 GPIO8 并熄灭；只在 wifi_app_init() 里调用一次 */
rt_err_t rgb_init(void);

/* 熄灭并清除"上次显示"缓存 */
void rgb_off(void);

/* 按当前接入客户端数显示：0=红，1=绿，>=2=蓝。
   同一档位重复调用不会重复发送波形（减少关中断次数）。 */
void rgb_show_client_count(int clients);

/* STA 模式：用绿色亮度表示 RSSI 强度（编程练习 (4)）。
   >= -50 dBm 满亮；-50..-90 线性衰减；<= -90 用 RGB_RSSI_MIN_BRIGHT。
   与上次亮度差 <2 时不刷新，避免 RSSI 抖动导致闪烁。 */
void rgb_show_rssi(int rssi);

#endif /* __DRV_RGB_H__ */
