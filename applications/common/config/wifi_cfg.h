/*****************************************************************************
 *  实验四 WiFi 配网 —— 集中配置头文件
 *
 *  所有可调参数集中在这里, 三个模式(AP/STA/配网)共用一份, 避免散落在各 .c 里。
 *
 *  2026-11-12 按用户定稿填写(实验四设计方案.md 决策 5):
 *    AP  = word_esp32 / 10244096     (板子自己开的热点，也是配网热点)
 *    STA = word_phone / ygq20050228  (手机热点，2026-11-13 更换)
 *  全部用 #ifndef 包裹，允许编译期 -D 或上层覆盖，不必改本文件。
 *****************************************************************************/
#ifndef __WIFI_CFG_H__
#define __WIFI_CFG_H__

/* ===== AP(热点/配网热点) 参数 ===== */
#ifndef WIFI_AP_SSID
#define WIFI_AP_SSID          "word_esp32"
#endif
#ifndef WIFI_AP_PASSWORD
#define WIFI_AP_PASSWORD      "10244096"    /* >=8 位, WPA2-PSK */
#endif
#ifndef WIFI_AP_CHANNEL
#define WIFI_AP_CHANNEL       1             /* 1~13 */
#endif

/* ===== STA 要连接的外部热点(手机热点) =====
 * 注意: ESP32-C6 只支持 2.4 GHz，手机热点若只开 5 GHz 会扫不到/连不上，
 *       需在手机"个人热点"设置里把频段设为 2.4 GHz（或"最大兼容性"）。
 * 混合模式下，网页下发的凭证会覆盖这里(cfg_store_save -> NVS)。 */
#ifndef WIFI_STA_SSID
#define WIFI_STA_SSID         "word_phone"
#endif
#ifndef WIFI_STA_PASSWORD
#define WIFI_STA_PASSWORD     "ygq20050228"
#endif

/* ===== AP 侧网络参数(与 ap_dhcpd.c 保持一致) ===== */
#define WIFI_AP_IP            0x0A0A0001u   /* 10.10.0.1, 网关 */
#define WIFI_HTTP_PORT        80

/* ===== 通用参数 =====
 * 2026-11-13：以下两个宏已废弃。BSP 修复后连接失败会立即返回，
 * 重连统一由 wifi_app_poll() 每 10s 定时发起，不再在 wifi_drv_sta_connect()
 * 里做 5 次同步重试（那会阻塞 wifi_mgr 最长 62s）。保留仅为兼容旧配置。 */
#define WIFI_RETRY_TIMES      5             /* DEPRECATED: 不再使用 */
#define WIFI_RETRY_GAP_MS     3000          /* DEPRECATED: 不再使用 */

/* ===== 编程练习 (1) 熔断开关（2026-11-14） =====
 * 1 = 事件启动 + 指数退避 1/2/4/8/16 s（手册要求）
 * 0 = 退回旧的固定 10 s 轮询，用于现场异常时一键回退，无需回滚代码 */
#ifndef EXP4_RETRY_PROBE
#define EXP4_RETRY_PROBE      1
#endif

#endif /* __WIFI_CFG_H__ */
