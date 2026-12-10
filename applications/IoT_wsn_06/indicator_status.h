/*****************************************************************************
 *  IoT_wsn_06 —— MQTT 连接状态指示灯（声明）
 *
 *  断连闪红 / 在线暗绿。事件集唤醒 + 读当前 mqtt_is_up() 状态驱动。
 *****************************************************************************/
#ifndef __INDICATOR_STATUS_H__
#define __INDICATOR_STATUS_H__

#include <rtthread.h>

/* 启动 RGB 状态线程（幂等）。须在 mqtt_init 之后、进入主循环之前调用。 */
rt_err_t indicator_status_start(void);

/* MQTT 会话状态翻转时由 app_main 调用，唤醒 RGB 线程重新读状态。
 * 只在主循环（线程上下文）调用，不可在收帧回调里调用。 */
void indicator_status_notify(void);

#endif /* __INDICATOR_STATUS_H__ */
