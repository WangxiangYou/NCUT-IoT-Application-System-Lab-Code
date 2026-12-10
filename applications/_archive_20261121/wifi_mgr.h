/*****************************************************************************
 * 实验四 · WiFi 管理线程 —— 对外接口
 *
 * 设计要点（见 实验四设计方案.md §4/§5/§6）：
 *   1. 只建一条 wifi_mgr 线程（prio 14 / 2560 B，原 2048 实测 96% 已小幅扩容；
 *      DRAM 无 2 KB 余量，无法扩到 4096），内部按 AP/STA/NEXT 三种状态分派。
 *      BSP 的 drv_wlan_mode() 是单模式二选一、无 APSTA，所以不能做成三条并发线程。
 *   2. 独立命令邮箱 s_wifi_cmd_mb：必须独立于实验三的 s_mb（邮箱"取走即消费"，
 *      ctrl 与 wifi_mgr 共用会互相抢消息）。2026-11-20 起命令独占该邮箱、阻塞投递
 *      不可丢；WiFi 事件改为原子位图合并（不占邮箱、可合并），彻底消除事件洪泛
 *      打满邮箱导致用户命令被静默丢弃的竞态。
 *   3. rt_wlan 事件回调 / HTTP 帧回调跑在 ESP-IDF 系统任务上下文，不是用户线程，
 *      不能调用含互斥量的打印宏。它们只调 *_post_* 投递，打印和执行动作全在本线程做。
 *****************************************************************************/
#ifndef __WIFI_MGR_H__
#define __WIFI_MGR_H__

#include <rtthread.h>
#include "wifi_drv.h"      /* wifi_evt_t */
#include "wifi_app.h"      /* wifi_mode_t */

/* ---------------- 线程参数 ---------------- */
#ifndef EXP4_WIFI_PRIO
#define EXP4_WIFI_PRIO      14      /* 低于 main(10)、高于 tshell(20) 与慢采样 */
#endif
#ifndef EXP4_WIFI_STACK
/* 2026-11-16：探针 B 实测本线程栈 max used 96%（2048 B 仅剩 ~82 B），
 * 且当时退避重连链尚未跑。wifi_drv_sta_connect()→rt_wlan_connect() 调用链很深，需扩容。
 * 当时的判断「dram0_0_seg 只剩几百 B，扩到 4096 会溢出 1424 B」是错的：
 * 本线程由 rt_thread_create() 创建，栈在运行时从 .heap 分配，改这个宏不动 bss。
 * 2026-11-18 实测把 2048 改到 3072，dram0_0_seg 变化 0 B。
 * 现在按实测历史峰值 95%（约 1946 B）直接给 3072 B，目标水位约 63%。 */
#define EXP4_WIFI_STACK     3072
#endif
#ifndef EXP4_WIFI_POLL_MS
#define EXP4_WIFI_POLL_MS   200     /* 邮箱超时 = 周期巡检节拍 */
#endif
#ifndef EXP4_WIFI_MB_DEPTH
#define EXP4_WIFI_MB_DEPTH  8       /* 4 B x 8 = 32 B */
#endif

/* ---------------- 命令邮箱消息编码（命令独占 s_wifi_cmd_mb） ---------------- */
#define WM_MSG_CMD          2u      /* msh 命令（事件不再走邮箱，改为位图合并） */
#define WM_PACK(t, v)       (((rt_ubase_t)(t) << 24) | ((rt_ubase_t)(v) & 0xFFFFFFu))
#define WM_TYPE(w)          ((rt_uint8_t)((w) >> 24))
#define WM_VAL(w)           ((rt_uint32_t)((w) & 0xFFFFFFu))

/* WM_MSG_CMD 的子命令 */
#define WM_CMD_AP           0u
#define WM_CMD_STA          1u
#define WM_CMD_NEXT         2u
#define WM_CMD_STATUS       3u
#define WM_CMD_CLEAR        4u
#define WM_CMD_CRED         5u
#define WM_CMD_HELP         6u
#define WM_CMD_RESET        7u      /* 2026-11-14: clear NVS credential and force AP */
#define WM_CMD_PROBE        8u      /* 2026-11-14: read-only diagnostics for Probe B */
#define WM_CMD_PS           9u      /* 2026-11-17: 省电等级，bit8-15 携带 0..2；0xFF=查询 */

/* 建立 s_wifi_cmd_mb 并启动 wifi_mgr 线程。default_mode 为上电默认模式（本次定稿 AP）。 */
rt_err_t wifi_mgr_start(wifi_mode_t default_mode);

/* 以下三个函数供"非用户线程上下文"调用：只投递，不打印、不取锁、不做慢操作 */
void wifi_mgr_post_evt(wifi_evt_t evt, const char *arg);
void wifi_mgr_post_cmd(rt_uint32_t op);
void wifi_mgr_post_cred(const char *ssid, const char *pwd);

#endif /* __WIFI_MGR_H__ */
