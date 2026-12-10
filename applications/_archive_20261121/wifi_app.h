/*****************************************************************************
 *  实验四 · WiFi 应用层（三种模式的统一调度）—— 头文件
 *
 *  2026-11-12 重构：
 *    - 原来的 wifi_app_run()（自带 while(1) 主循环）拆成 wifi_app_init() + wifi_app_poll()，
 *      由 wifi_mgr 线程驱动，避免一个固件里出现两个永不返回的主循环。
 *    - 事件回调只投递邮箱，打印与动作统一交给 wifi_mgr 线程（见 wifi_mgr.c）。
 *    - 三种模式共用这一套初始化/事件/日志代码，运行时用 wmode 命令切换。
 *****************************************************************************/
#ifndef __WIFI_APP_H__
#define __WIFI_APP_H__

#include <rtthread.h>
#include "wifi_drv.h"      /* wifi_evt_t */

typedef enum
{
    WIFI_MODE_AP = 0,       /* 热点节点: 板子开热点 + DHCP/ARP 服务器 */
    WIFI_MODE_STA,          /* 连接节点: 连外部热点 */
    WIFI_MODE_NEXT,         /* 快捷配网: 先 AP 后 STA */
} wifi_mode_t;

const char *wifi_mode_name(wifi_mode_t mode);
/* 2026-11-20：供 wifi_if_status() 实时查询当前模式，取代接口层本地缓存，
 * 避免内部 5 次退避自动回 AP 后状态陈旧。 */
wifi_mode_t wifi_app_get_mode(void);

/* ---------- 以下函数只由 wifi_mgr 线程调用（打印与动作都发生在线程上下文） ---------- */
rt_err_t wifi_app_init(wifi_mode_t default_mode);            /* 驱动初始化 + 启动默认模式 */
void     wifi_app_poll(void);                                /* 周期巡检：切换 / 配网 / 重连 */
void     wifi_app_on_evt(wifi_evt_t evt, const char *arg);   /* 打印 WiFi 事件 */
void     wifi_app_request_mode(wifi_mode_t mode);
void     wifi_app_status(void);
void     wifi_app_probe(void);                            /* 探针 B：只读诊断，不改状态 */
void     wifi_app_clear_cred(void);
void     wifi_app_set_cred(const char *ssid, const char *pwd);
void     wifi_app_set_ps(int level);      /* 编程练习 (4)：level<0 表示查询当前等级 */
void     wifi_app_help(void);

/* ---------- 2026-11-21：STA-only 锁定（实验五 MQTT 用） ----------
 * 实验五全程只需 STA，AP/NEXT 配网是实验四的产物。置位后：
 *   1) wifi_app_init() 强制以 STA 启动，不再看 NVS 凭证决定 AP；
 *   2) wifi_app_request_mode() 拒绝 AP/NEXT 请求；
 *   3) 退避重连到顶（5 次）时不再回 AP，而是封顶在最长档继续重试。
 * 必须在 wifi_mgr_start() 之前调用：wifi_mgr 线程尚未创建，无并发。 */
void     wifi_app_set_sta_only(rt_bool_t on);

#endif /* __WIFI_APP_H__ */
