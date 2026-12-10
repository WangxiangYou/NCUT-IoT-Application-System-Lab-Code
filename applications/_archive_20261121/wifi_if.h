/*****************************************************************************
 *  WiFi 统一接口（实验四封装，供后续实验复用）
 *
 *  设计约定（与用户 2026-11-18 对齐）：
 *    - 只暴露 STA 入口；AP/NEXT 留在归档的实验四代码中，不进入本接口。
 *      2026-11-21 落实：wifi_if_init() 现在会调用 wifi_app_set_sta_only()，
 *      锁定 STA-only（不起 AP、拒绝 AP/NEXT 切换、退避到顶不回 AP）。
 *      需要三模式的实验四改为直接调用 wifi_mgr_start(WIFI_MODE_AP)。
 *    - 异步语义：请求类函数只投递消息，立即返回；结果用 wifi_if_status() 查。
 *    - 不依赖 exp3_core.c / EXP3_PRINT；日志由本模块自己打印步骤。
 *    - 本头文件不含任何 ESP-IDF / HAL 类型。
 *****************************************************************************/
#ifndef __WIFI_IF_H__
#define __WIFI_IF_H__

#include <rtthread.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    WIFI_IF_MODE_NONE = 0,
    WIFI_IF_MODE_AP,
    WIFI_IF_MODE_STA,
} wifi_if_mode_t;

typedef struct
{
    wifi_if_mode_t mode;   /* 当前请求的模式（v1 只有 STA） */
    rt_bool_t      connected;
    int            rssi;   /* dBm；未连接时为 0 */
} wifi_if_status_t;

/* 初始化打印锁与 wifi_mgr 线程；幂等，重复调用返回 RT_EOK */
rt_err_t wifi_if_init(void);

/* 异步请求连接外部热点；ssid/pwd 必填 */
rt_err_t wifi_if_sta_connect(const char *ssid, const char *pwd);

/* 断开 STA（不销毁线程） */
rt_err_t wifi_if_stop(void);

/* 查询当前模式 / 关联状态 / RSSI */
rt_err_t wifi_if_status(wifi_if_status_t *out);

/* 保存或清除 NVS 凭证（线程安全：只投邮箱） */
rt_err_t wifi_if_set_cred(const char *ssid, const char *pwd);
rt_err_t wifi_if_clear_cred(void);

#ifdef __cplusplus
}
#endif

#endif /* __WIFI_IF_H__ */
