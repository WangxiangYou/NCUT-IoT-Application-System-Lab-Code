/*
 * Copyright (c) 2019 Winner Microelectronics Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author          Notes
 * 2023-07-25     WCX1024979076   1st version
 */
#include "sdkconfig.h"
#include <rtthread.h>
#include <string.h>
#include <rtdevice.h>

#ifdef RT_USING_WIFI
#include "drv_wifi.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_phy_init.h"
#include "nvs_flash.h"
#include "esp_private/wifi.h"
#include "soc/systimer_reg.h"
#include "soc/plic_reg.h"
#include "soc/interrupt_matrix_reg.h"
#include "soc/interrupts.h"

#define DBG_LEVEL DBG_LOG
#define LOG_TAG  "DRV.WIFI"
#include <rtdbg.h>

#define MAX_ADDR_LEN        (6)

struct drv_wifi
{
    struct rt_wlan_device *wlan;
    wifi_interface_t wifi_if;
    rt_uint8_t dev_addr[MAX_ADDR_LEN];
};

static const struct rt_wlan_dev_ops ops;
static struct drv_wifi wifi_sta;
static struct drv_wifi wifi_ap;

/* 只能扫到 3 个 WiFi 的 BUG——环境实际 6-9 个 AP
   （FLFJ/FLFJ扩展/王少峰Wi-Fi5/王少峰/REDMI/三楼/ChinaNet/CMCC/USER…），数组仅 3 槽
   导致 get_ap_records 只拷贝 3 条（156 轮实测 10 槽扫到 6-9 个）。148 轮修复
   （i < number）配合下，blink 扫描与 join 扫描（rt_wlan_connect 内部）均受益。 */
#define DEFAULT_SCAN_LIST_SIZE 10

/* 2026-11-13 环境移植修复：
 * 删除原 s_retry_num / EXAMPLE_ESP_MAXIMUM_RETRY。原实现在
 * WIFI_EVENT_STA_DISCONNECTED 回调里无条件 esp_wifi_connect()，且计数只增不清，
 * 造成 1) 应用主动断开或切到 AP 后仍反向发起 STA 连接；
 *        2) 上电累计 5 次断连后不再重连（"几乎只能连一次"）。
 * 官方 ESP-IDF Wi-Fi Driver 编程指南 §Wi-Fi Disconnect Phase 把重连交给应用；
 * RT-Thread 管理层也有 auto reconnect（本工程未启用）。
 * 因此 BSP 这里只负责如实上报事件，重连统一由应用层 wifi_app_poll() 定时处理。
 *
 * s_expecting_connect：drv_wlan_join() 发起一次连接时置位，
 * 用于把"连接尝试中的断连事件"转成 RT_WLAN_DEV_EVT_CONNECT_FAIL，
 * 让阻塞的 rt_wlan_connect() 立即返回，而不是等 RT_WLAN_CONNECT_WAIT_MS(10s) 超时。 */
static volatile bool s_expecting_connect = false;

/* STA 连接挂起标志：drv_wlan_join 设置配置后置位，STA_START 事件到达时
 * 仅在该标志下自动 connect。避免框架"先扫描后 join"流程中，扫描阶段
 * 触发的 STA_START 携带无配置的 esp_wifi_connect() 进入连接状态机，
 * 与随后的扫描冲突 → SCAN_DONE 永不产生（README 第四十节）。 */
static volatile bool s_sta_join_pending = false;

/* 删除 g_scan_start_tick（扫描耗时诊断，读点已随诊断块移除） */

/* 删除帧级诊断（frame_sampler/scan_frame_sampler_cb/FRAME# 打印）——
   143-155 轮帧采样诊断已定案（缓冲+92 处帧数据合法），任务完成；
   采样器每次命中打印 3 行、扫描中 esp_timer 任务持续输出 → 刷屏阻塞
   wifi/esp_timer 任务（连接失败 4-way 握手超时的嫌疑之一），整体移除。 */

wifi_ap_record_t ap_info[DEFAULT_SCAN_LIST_SIZE];

static rt_err_t drv_wlan_scan_stop(struct rt_wlan_device *wlan);

static void wifi_event_handler(void *arg, esp_event_base_t event_base,
                               int32_t event_id, void *event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_START) {
        rt_kprintf("[AP-EVT] AP STARTED\r\n");
        rt_wlan_dev_indicate_event_handle(wifi_ap.wlan, RT_WLAN_DEV_EVT_AP_START, RT_NULL);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STOP) {
        rt_kprintf("[AP-EVT] AP STOPPED\r\n");
        rt_wlan_dev_indicate_event_handle(wifi_ap.wlan, RT_WLAN_DEV_EVT_AP_STOP, RT_NULL);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STACONNECTED) {
        /* 客户端关联成功——打印 MAC + AID。
           若手机"连接失败"却收到本事件 → 失败在后续 WPA2 握手阶段；
           若完全没有本事件 → 失败在 802.11 认证/关联早期。 */
        wifi_event_ap_staconnected_t *event = (wifi_event_ap_staconnected_t *) event_data;
        rt_kprintf("[AP-EVT] STA CONNECTED mac=%02x:%02x:%02x:%02x:%02x:%02x aid=%u\r\n",
                   (unsigned)event->mac[0], (unsigned)event->mac[1], (unsigned)event->mac[2],
                   (unsigned)event->mac[3], (unsigned)event->mac[4], (unsigned)event->mac[5],
                   (unsigned)event->aid);
        rt_wlan_dev_indicate_event_handle(wifi_ap.wlan, RT_WLAN_DEV_EVT_AP_ASSOCIATED, RT_NULL);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_STADISCONNECTED) {
        /* 客户端断开——打印 MAC + 802.11 reason 码（定位失败阶段）：
           reason=0 未知、1=UNSPECIFIED、4=DISASSOC_STA_LEAVING、5=DEAUTH_LEAVING、
           15=4WAY_HANDSHAKE_TIMEOUT（握手超时，密码/PMF 问题）、17=AP_BUSY、
           23=ASSOC_LEAVING 等。 */
        wifi_event_ap_stadisconnected_t *event = (wifi_event_ap_stadisconnected_t *) event_data;
        rt_kprintf("[AP-EVT] STA DISCONNECTED mac=%02x:%02x:%02x:%02x:%02x:%02x aid=%u reason=%u\r\n",
                   (unsigned)event->mac[0], (unsigned)event->mac[1], (unsigned)event->mac[2],
                   (unsigned)event->mac[3], (unsigned)event->mac[4], (unsigned)event->mac[5],
                   (unsigned)event->aid, (unsigned)event->reason);
        rt_wlan_dev_indicate_event_handle(wifi_ap.wlan, RT_WLAN_DEV_EVT_AP_DISASSOCIATED, RT_NULL);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_AP_PROBEREQRECVED) {
        /* 收到客户端探测请求（手机扫描/连接时的 802.11 活动）——
           证明 PHY 接收正常，可观察手机连接尝试的发起时刻 */
        wifi_event_ap_probe_req_rx_t *event = (wifi_event_ap_probe_req_rx_t *) event_data;
        rt_kprintf("[AP-EVT] PROBE_REQ rssi=%d mac=%02x:%02x:%02x:%02x:%02x:%02x\r\n",
                   (int)event->rssi,
                   (unsigned)event->mac[0], (unsigned)event->mac[1], (unsigned)event->mac[2],
                   (unsigned)event->mac[3], (unsigned)event->mac[4], (unsigned)event->mac[5]);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        /* 删除 STA_START join_pending 打印（内部机制行） */
        if (s_sta_join_pending) {
            s_sta_join_pending = false;
            esp_wifi_connect();
        }
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_CONNECTED) {
        /* 官方 dev_wlan_mgnt.c:420 收到 CONNECT 会置 RT_WLAN_STATE_CONNECT，
           这里同时清掉 join 等待标志，表示本次连接已有结果。 */
        s_expecting_connect = false;
        rt_wlan_dev_indicate_event_handle(wifi_sta.wlan, RT_WLAN_DEV_EVT_CONNECT, RT_NULL);
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        /* 2026-11-13 环境移植修复。
         * 1) 驱动侧必须上报 RT_WLAN_DEV_EVT_DISCONNECT：
         *    rt_wlan_disconnect() 在 dev_wlan_mgnt.c:1093 等的就是这个事件，
         *    原实现漏报，导致每次主动断开都白等 RT_WLAN_CONNECT_WAIT_MS(10s) 超时。
         * 2) 不再在这里 esp_wifi_connect() 自动重连（官方 Wi-Fi Driver 指南
         *    §Wi-Fi Disconnect Phase：重连由应用决定），避免切到 AP 后残留的
         *    断连事件反向发起 STA 连接、污染模式状态机。
         * 3) 若这是一次尚未有结果的 join，转成 CONNECT_FAIL，
         *    让阻塞的 rt_wlan_connect() 立即返回 -RT_ERROR。 */
        rt_wlan_dev_indicate_event_handle(wifi_sta.wlan, RT_WLAN_DEV_EVT_DISCONNECT, RT_NULL);
        if (s_expecting_connect) {
            s_expecting_connect = false;
            rt_wlan_dev_indicate_event_handle(wifi_sta.wlan, RT_WLAN_DEV_EVT_CONNECT_FAIL, RT_NULL);
        }
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_SCAN_DONE) {
        /* 删除 SCAN_DONE delivered 打印（内部机制行） */
        drv_wlan_scan_stop(RT_NULL);
    }
}

/* STA RX 帧计数——mqtt 应用每周期打印，用于区分
   "无线层下行未到达"（计数不增=无线电/AP 丢帧）还是
   "到达但未匹配"（计数增=协议栈过滤问题），最终定位下行黑洞 */
volatile uint32_t g_wifi_rx_cnt = 0;

static esp_err_t wifi_sta_receive(void *buffer, uint16_t len, void *eb)
{
    /* 见上计数说明 */
    g_wifi_rx_cnt++;
    /* 删除[RX] 抓包打印——纯调试输出（方案C 双板验证
       已定案），对 WiFi 连接/MQTT 功能无作用；帧的实际处理由下方
       sta_netif_rx（mqtt 帧级网络栈）完成。 */
    /* 帧级网络栈（mqtt 应用）接收回调——弱符号：mqtt_main.c
       实现 sta_netif_rx 处理 DHCP OFFER/ACK、ARP 应答、TCP SYN-ACK/ACK、
       MQTT CONNACK；未实现（弱符号空）时跳过。 */
    extern void sta_netif_rx(void *buffer, uint16_t len) __attribute__((weak));
    if (sta_netif_rx != RT_NULL)
    {
        sta_netif_rx(buffer, len);
    }
    rt_wlan_dev_report_data(wifi_sta.wlan, buffer, len);
    /* 未挂 RT_WLAN 协议（not find wlan protocol），RX 缓冲必须由 host 释放。
       官方 lwIP 路径由 esp_netif 的 driver_free_rx_buffer 释放；本工程直接注册 rxcb，
       需在此调用 esp_wifi_internal_free_rx_buffer(eb)，否则持续泄漏固件 RX 缓冲。 */
    if (eb != RT_NULL) {
        esp_wifi_internal_free_rx_buffer(eb);
    }
    return RT_EOK;
}

static esp_err_t wifi_ap_receive(void *buffer, uint16_t len, void *eb)
{
    /* AP 数据帧先交给极简 DHCP/ARP 服务器（手机连上后获取 IP）。
       起 dhcpd 只解析并投递 pending 描述符，由 dhcp_tx 线程独立发送；
       再走框架上报（无协议 attach 时框架丢弃，不影响 dhcpd 处理）。
       ap_dhcpd_rx 改为【弱符号】——mqtt 应用（仅 STA 模式）不编译
       ap_dhcpd.c 时其为空指针，跳过调用（避免链接错误）；WIFI_Connection
       （AP 热点）应用编译 ap_dhcpd.c 时正常调用。 */
    extern void ap_dhcpd_rx(void *buffer, uint16_t len) __attribute__((weak));
    if (ap_dhcpd_rx != RT_NULL)
    {
        ap_dhcpd_rx(buffer, len);
    }
    extern void ap_http_rx(void *buffer, uint16_t len) __attribute__((weak));
    if (ap_http_rx != RT_NULL)
    {
        ap_http_rx(buffer, len);
    }
    rt_wlan_dev_report_data(wifi_ap.wlan, buffer, len);
    /* 同上——AP 模式无协议栈，host 必须释放固件 RX 缓冲 eb。 */
    if (eb != RT_NULL) {
        esp_wifi_internal_free_rx_buffer(eb);
    }
    return RT_EOK;
}

/* 2026-11-13 环境移植修复：这两个函数原先是空实现，导致 rt_wlan_set_mode()
 * 经 drv_wlan_mode() 下发时硬件模式根本没变，切模式全靠后续 join/softap 顺带完成。
 * 官方 esp_wifi.h:312-326 的 esp_wifi_set_mode() 只设置工作模式；
 * esp_wifi_start() 才按当前模式创建控制块并产生 STA_START / AP_START
 * （ESP-IDF Wi-Fi Driver 编程指南 §Wi-Fi Start Phase）。
 * 本 BSP 的 start 在 drv_wlan_scan / drv_wlan_join / drv_wlan_softap 里，
 * 所以这里只 set_mode，绝不 start。ESP_ERR_WIFI_NOT_INIT 出现在设备注册阶段
 * （WiFi 尚未 init），按成功处理，后续 start 会兜底。 */
void wifi_init_sta(void)
{
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_INIT)
    {
        rt_kprintf("[WIFI] set_mode(STA) failed 0x%x\r\n", (unsigned)err);
    }
}

void wifi_init_softap(void)
{
    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_AP);
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_INIT)
    {
        rt_kprintf("[WIFI] set_mode(AP) failed 0x%x\r\n", (unsigned)err);
    }
}


/* Initialize Wi-Fi as sta and set scan method */
/* 预编译库升级 v5.4.1（官方实测可扫到 AP 的固件版本）后，扫描流程回归纯官方。
   移除 43-114 轮积累的全部猜测性诊断/干预（它们基于 v5.1.1 固件反汇编假设，且是写入型操作，
   与固件状态机竞争）：
   - phy_rxon_hook_install()：改写固件 g_phyFuns 函数表（槽0=chip_v7_set_chan、槽33=rx_on），
     固件每次切信道/RX 上电都被 hook 拦截——最危险的干扰；
   - [DSCR] 0x600a4080 bit0、[MACCTL] 0x4c8c/0x4c9c、[TSF] 0x600ad0b4、[TXRX] 0x600a0910：
     循环内持续写寄存器"对抗固件清零"——与固件 MAC 状态机竞争；
   - [REGD] g_wifi_nvs+1036 清零、[PHYCOMBO] phy_param+0x196 清零：改写固件内存；
   - [GSCAN]/[RXDMA]/[WDEV]/[PLICDBG]/[PHYENE]/[RXINIT]/[RXRING]/[PHYFUNS] 等采样打印：
     大量 rt_kprintf 阻塞 esp_timer 线程（优先级 25），拖慢固件扫描定时。
   保留：与官方 scan 例程一致的参数（全信道、ACTIVE、100/200ms）；SCAN_DONE 事件驱动取结果。 */
static rt_err_t drv_wlan_scan(struct rt_wlan_device *wlan, struct rt_scan_info *scan_info)
{
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    esp_err_t serr = esp_wifi_start();
    if (serr != ESP_OK && serr != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(serr);
    }
    wifi_scan_config_t scan_cfg;
    rt_memset(&scan_cfg, 0, sizeof(scan_cfg));
    /* 修正：实验定案——单信道 ch1 PASSIVE 1000ms → lmac14=41（RX 质量好，
       beacon 大量收到）但 ap_count=0 → 候选B：固件解析/登记路径问题（RF/PHY/RX 链正常）。
       恢复全信道 ACTIVE 正常扫描。 */
    scan_cfg.channel = 0;                 /* 全信道 */
    scan_cfg.show_hidden = 1;
    scan_cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    scan_cfg.scan_time.active.min = 100;
    scan_cfg.scan_time.active.max = 200;
    /* esp_wifi_start() 异步：轮询等待 STA 就绪后再 scan_start（避免 NOT_STARTED） */
    esp_err_t sret = ESP_ERR_WIFI_NOT_STARTED;
    for (int i = 0; i < 25 && sret == ESP_ERR_WIFI_NOT_STARTED; i++) {
        if (i) rt_thread_mdelay(20);
        sret = esp_wifi_scan_start(&scan_cfg, false);
    }
    if (sret != ESP_OK) {
        return RT_EOK;
    }
    /* 删除[DMAFIX] 对 0x600a4c8c bit28 的强制写入——
       已实测 bit28 本来就置位（0xb3c8bf2c），写入无意义；且"扫描中写寄存器"
       属于已定案的"驱动干预与固件状态机竞争"类操作，应回归纯官方流程。 */
    /* 删除 [RXEN-MID] 采样（0x0910/BB_CFG/CLK_CONF1 诊断已定案——
       bit9 不是 rx_on 语义，不影响接收）与帧采样器启动（见帧级诊断移除注）。
       扫描为异步：固件后台扫描完成发 WIFI_EVENT_SCAN_DONE → wifi_event_handler →
       drv_wlan_scan_stop 取结果并上报 RT_WLAN_DEV_EVT_SCAN_DONE（框架据此唤醒）。 */
    return RT_EOK;
}

/* 移除 netstack_buf 回调——AP DHCP TX 已改用拷贝版 esp_wifi_internal_tx()，
   不再使用 esp_wifi_internal_tx_by_ref()/自定义 netstack_buf。 */

/* 2026-11-16 修复：事件 ×2 重复上报。
 * rt_hw_wifi_init 注册了 wlan0(STA) 与 wlan1(AP) 两个独立 rt_wlan_device，
 * 二者共用同一 ops，各自首次 rt_device_init 都会调本函数。
 * 原实现每次都 esp_event_handler_instance_register(WIFI_EVENT, ANY_ID,
 * wifi_event_handler) → 同一 handler 注册两遍 → 每个 IDF 事件回调执行两次
 * （日志里 [AP-EVT] AP STARTED / [STA] CONNECTED 全部成对出现的根因），
 * 并让应用层 s_ap_clients++ 翻倍、RGB 档位跳错。
 * 硬件初始化（timer/event loop/wifi init/handler/rxcb）全工程只需一次，
 * 用静态 guard 保证幂等；后续设备复用已初始化的硬件。 */
static rt_bool_t s_wifi_hw_inited = RT_FALSE;

static rt_err_t drv_wlan_init(struct rt_wlan_device *wlan)
{
    if (s_wifi_hw_inited)
    {
        return RT_EOK;
    }

    // 初始化时钟以及事件处理
    esp_timer_init();
    esp_event_loop_create_default();

    /* 202/203 轮的 LP_BOD_SYS 重启修改已回滚——用户
       查明重启是【数据连接线（USB 线）硬件问题】引起（供电不足/接触
       不良导致 RF 电流尖峰时电压跌落触发 BOD），与软件无关；换线后
       不再重启。恢复 201 轮状态（无任何 BOD 处理代码）。 */

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    /* 修复（重启后连接失败 + 连接期崩溃链）：关闭固件 WiFi 配置的
       NVS 持久化（默认 WIFI_STORAGE_FLASH）。
       现象链：首次上电（NVS 空）连接成功 → 重启后连接失败（retry×5 握手
       超时）→ 再重启进入 MEPC=0x80 崩溃循环（崩溃栈：wpa_set_passphrase →
       pbkdf2_sha1 → mbedtls HMAC，S4/S5 指向固件 s_wifi_nvs）→ 偶发成功。
       根因：连接期崩溃（164 轮前刷屏/中断恢复错乱）可能在 NVS 写入中途打断
       → NVS 里固件 WiFi 配置损坏/残留半写状态 → 重启后固件恢复坏配置 →
       连接状态机异常（握手超时）→ 异常状态下的内存访问破坏 → 再次崩溃
       → 每次崩溃又可能写坏 NVS → 恶性循环。
       修复：固件配置仅存 RAM（连接前显式 esp_wifi_set_config，无需持久化），
       从源头消除"损坏 NVS → 异常状态"循环；配合 rt_hw_wifi_init 的一次性
       nvs_flash_erase 清除已写入的损坏配置。 */
    esp_wifi_set_storage(WIFI_STORAGE_RAM);

    /* AP TX 修复后不再使用 by_ref 提交，netstack_buf 注册移除。 */

    esp_event_handler_instance_t instance_any_id;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        &instance_any_id));

    // 注册收到内容回调
    ESP_ERROR_CHECK(esp_wifi_internal_reg_rxcb(WIFI_IF_STA,  wifi_sta_receive));
    ESP_ERROR_CHECK(esp_wifi_internal_reg_rxcb(WIFI_IF_AP,  wifi_ap_receive));

    s_wifi_hw_inited = RT_TRUE;
    return RT_EOK;
}

static rt_err_t drv_wlan_mode(struct rt_wlan_device *wlan, rt_wlan_mode_t mode)
{
    esp_err_t err;

    (void)wlan;

    /* RT-Thread 官方 rt_wlan_set_mode() 在设备角色冲突时会先递归下发
     * RT_WLAN_NONE（dev_wlan_mgnt.c:718-727），所以这里必须三态分开，
     * 绝不能像原实现那样把 NONE 归进 else(AP) 分支。
     * WIFI_MODE_NULL 见 esp_wifi_types.h:21，用于只停接口不 deinit。 */
    switch (mode)
    {
    case RT_WLAN_STATION:
        wifi_init_sta();
        break;
    case RT_WLAN_AP:
        wifi_init_softap();
        break;
    case RT_WLAN_NONE:
        err = esp_wifi_set_mode(WIFI_MODE_NULL);
        if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_INIT)
        {
            rt_kprintf("[WIFI] set_mode(NULL) failed 0x%x\r\n", (unsigned)err);
        }
        s_expecting_connect = false;
        break;
    default:
        return -RT_EINVAL;
    }
    return RT_EOK;
}


static rt_err_t drv_wlan_join(struct rt_wlan_device *wlan, struct rt_sta_info *sta_info)
{
    wifi_config_t wifi_config = {
        .sta = {
            .ssid = "",
            .password = "",
            /* Authmode threshold resets to WPA2 as default if password matches WPA2 standards (pasword len => 8).
             * If you want to connect the device to deprecated WEP/WPA networks, Please set the threshold value
             * to WIFI_AUTH_WEP/WIFI_AUTH_WPA_PSK and set the password with length and format matching to
             * WIFI_AUTH_WEP/WIFI_AUTH_WPA_PSK standards.
             */
            .threshold.authmode = WIFI_AUTH_WPA_WPA2_PSK,
            .sae_pwe_h2e = WPA3_SAE_PWE_BOTH,
        },
    };
    rt_memcpy(wifi_config.sta.ssid, sta_info->ssid.val, sta_info->ssid.len);
    rt_memcpy(wifi_config.sta.password, sta_info->key.val, sta_info->key.len);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    /* 本次 join 开始等待结果：若期间收到 STA_DISCONNECTED，
       事件回调会转成 CONNECT_FAIL 让 rt_wlan_connect() 立即返回。 */
    s_expecting_connect = true;
    /* 置位连接挂起标志：本次 start 触发的 STA_START 事件将执行 connect */
    s_sta_join_pending = true;
    esp_err_t jerr = esp_wifi_start();
    if (jerr != ESP_OK && jerr != ESP_ERR_INVALID_STATE) {
        ESP_ERROR_CHECK(jerr);
    }
    /* join 扫描（rt_wlan_connect 内部）已使 WiFi
       started——此时 esp_wifi_start 返回 ESP_OK（幂等）但【不重新触发 STA_START
       事件】→ 原 pending 机制永远等不到事件 → esp_wifi_connect() 永不执行 →
       连接超时 -1（158 轮回滚后 149 轮版缺陷）。
       修复：start 后等待 200ms，若 STA_START 事件未到（pending 仍置位）则主动
       esp_wifi_connect()——覆盖"新 start（事件会来）"与"已 started（事件不来）"。
       INVALID_STATE 分支（罕见）同样直接 connect。 */
    if (jerr == ESP_ERR_INVALID_STATE) {
        s_sta_join_pending = false;
        esp_wifi_connect();
    }
    rt_thread_mdelay(200);
    if (s_sta_join_pending) {
        s_sta_join_pending = false;
        esp_wifi_connect();
    }
    return RT_EOK;
}

static rt_err_t drv_wlan_softap(struct rt_wlan_device *wlan, struct rt_ap_info *ap_info)
{
    wifi_config_t wifi_config = {
        .ap = {
            .ssid = "",
            .ssid_len = 0,
            .channel = 3,
            .password = "",
            .max_connection = 3,
            .authmode = WIFI_AUTH_WPA_WPA2_PSK,
            .pmf_cfg = {
                .required = false,
            },
        },
    };
    rt_memcpy(wifi_config.ap.ssid, ap_info->ssid.val, ap_info->ssid.len);
    rt_memcpy(wifi_config.ap.password, ap_info->key.val, ap_info->key.len);
    wifi_config.ap.ssid_len = ap_info->ssid.len;
    /* 支持 OPEN 热点（密码为空）——绕开 WPA2 4-way 握手，
       用于验证 AP 数据路径（DHCP/ARP）与对比握手问题。 */
    if (ap_info->key.len == 0)
    {
        wifi_config.ap.authmode = WIFI_AUTH_OPEN;
        wifi_config.ap.password[0] = '\0';
    }
    /* 使用应用指定的信道（原固定 3——手机按扫描结果关联本无碍，
       但配置应反映请求值；ap_info->channel 为 0 时保持默认 3） */
    if (ap_info->channel > 0)
    {
        wifi_config.ap.channel = ap_info->channel;
    }
    /* 输出热点实际配置——手机扫到但连不上时，
       核对 ssid/信道/认证方式/密码长度是否与预期一致 */
    rt_kprintf("[AP] cfg ssid=\"%.*s\" len=%u ch=%u authmode=%d pwlen=%u maxconn=%u\r\n",
               (int)wifi_config.ap.ssid_len, wifi_config.ap.ssid,
               (unsigned)wifi_config.ap.ssid_len, (unsigned)wifi_config.ap.channel,
               (int)wifi_config.ap.authmode, (unsigned)ap_info->key.len,
               (unsigned)wifi_config.ap.max_connection);
    /* 回滚的 esp_wifi_stop()——固件未 start 时 stop 返回
       NOT_STOPPED（无清理作用），且实测 179 轮固件第一次启动 PMK 算错
       （182279f6）疑似受其时序影响；二次重启崩溃根因已在vectors.S
       中断恢复机制修复（MEPC=0x80 = mepc 被覆盖后 mret 跳 0x80，与固件
       残留状态无关——.bss 每次启动清零）。 */
    /* 进入 AP 时取消任何尚未有结果的 STA join，避免残留的
       STA_DISCONNECTED 事件被误判成本次 AP 模式的连接失败。 */
    s_expecting_connect = false;

    /* 官方 esp_wifi_start() 在 driver 已 started 时是幂等的，不会再按新模式
       创建控制块、也不再产生 AP_START。因此从 STA 切回 AP 必须先 stop，
       走官方 §Wi-Fi Deinit Phase 的 disconnect -> stop 再重新
       set_mode -> start，否则会出现"命令返回成功但热点没起来"。
       未启动/未 init 的返回值按成功处理。 */
    {
        esp_err_t serr = esp_wifi_stop();
        if (serr != ESP_OK && serr != ESP_ERR_WIFI_NOT_INIT)
        {
            rt_kprintf("[WIFI] ap_start: pre-stop failed 0x%x\r\n", (unsigned)serr);
        }
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* 删除 AP 启动后的 drv_wlan_scan_stop(RT_NULL)——
       该函数面向 STA 扫描（esp_wifi_scan_stop + 上报 SCAN_DONE），AP 模式下
       无扫描，调用可能干扰刚启动的 AP 状态机。 */

    return RT_EOK;
}

static rt_err_t drv_wlan_disconnect(struct rt_wlan_device *wlan)
{
    esp_err_t err;

    (void)wlan;

    /* 2026-11-13 环境移植修复。
     * 原实现 ESP_ERROR_CHECK(esp_wifi_disconnect())：官方 esp_wifi.h:406-415
     * 说明未 init / 未 start 时返回 ESP_ERR_WIFI_NOT_INIT / NOT_STARTED，
     * ESP_ERROR_CHECK 会直接 abort 复位（从"连接失败过的 STA"切走时触发）。
     * 改为容错：未启动视为已经断开；且驱动必须上报 DISCONNECT 事件，
     * 否则 rt_wlan_disconnect() 的 complete 只能等 10 s 超时。 */
    s_expecting_connect = false;
    err = esp_wifi_disconnect();
    if (err != ESP_OK &&
        err != ESP_ERR_WIFI_NOT_INIT &&
        err != ESP_ERR_WIFI_NOT_STARTED)
    {
        rt_kprintf("[WIFI] disconnect failed 0x%x\r\n", (unsigned)err);
        return -RT_ERROR;
    }
    if (err != ESP_OK)
    {
        /* 未真正启动就不会有 IDF 断连事件，这里补一次上报 */
        rt_wlan_dev_indicate_event_handle(wifi_sta.wlan, RT_WLAN_DEV_EVT_DISCONNECT, RT_NULL);
    }
    return RT_EOK;
}

static rt_err_t drv_wlan_ap_stop(struct rt_wlan_device *wlan)
{
    esp_err_t err;

    (void)wlan;

    /* 2026-11-13 环境移植修复：原实现是空的 return RT_EOK，
     * 导致 rt_wlan_dev_ap_stop() 返回成功但热点从未停止，框架 AP 状态残留，
     * 反复 set_mode/start 后模式切换彻底失效（"不能无痛切回 WiFi 模式"）。
     *
     * 官方依据：esp_wifi.h:357-368 的 esp_wifi_stop() 在 WIFI_MODE_AP 下
     * 停止 soft-AP 并释放控制块；ESP-IDF Wi-Fi Driver 编程指南
     * §Wi-Fi Deinit Phase 给出 disconnect -> stop -> deinit 顺序。
     *
     * WIFI_EVENT_AP_STOP 由 IDF 事件任务产生，本文件 wifi_event_handler():78-80
     * 已经上报 RT_WLAN_DEV_EVT_AP_STOP，此处不要重复上报。
     * ESP_ERR_WIFI_NOT_INIT 表示本来就没启动，按成功处理。 */
    s_expecting_connect = false;
    err = esp_wifi_stop();
    if (err != ESP_OK && err != ESP_ERR_WIFI_NOT_INIT)
    {
        rt_kprintf("[WIFI] ap_stop: esp_wifi_stop failed 0x%x\r\n", (unsigned)err);
        return -RT_ERROR;
    }
    return RT_EOK;
}

static rt_err_t drv_wlan_ap_deauth(struct rt_wlan_device *wlan, rt_uint8_t mac[])
{
    return RT_EOK;
}

static rt_err_t drv_wlan_scan_stop(struct rt_wlan_device *wlan)
{
    struct rt_wlan_info wlan_info;
    struct rt_wlan_buff buff;
    uint16_t number = DEFAULT_SCAN_LIST_SIZE;
    uint16_t ap_count = 0;

    memset(ap_info, 0, sizeof(ap_info));

    /* 删除[CACHE] invalidate——实测 invalidate
       全 DRAM 后缓冲仍垃圾，"缓存一致性"假设已被推翻（C6 无 D-cache），此操作无意义。 */
    /* 删除帧采样器停止与 [FRAME] 捕获汇总打印（采样器整体移除）。 */


    /* 删除扫描结束诊断——[RXDMP]（wDevCtrl RX 链表 dump）、
       [DDMP]（描述符池）、[GSCAN]（g_scan 状态）、[WFUNC]
       （pp_wdev_funcs 表）以及 wDev 计数/0x4c48 残留等采样——
       诊断目标（帧数据在缓冲+92、表已填充、扫描正常），
       全部移除。注意 0x600a4c48 为读清(RC)寄存器，此处的"残留检查"读取
       本身可能抢走固件事件，一并删除（已删 handler 前采样，同源）。 */

    /* 移除诊断寄存器采样（回归纯官方取结果流程） */
    esp_err_t r1 = esp_wifi_scan_get_ap_records(&number, ap_info);
    esp_err_t r2 = esp_wifi_scan_get_ap_num(&ap_count);
    /* 上报循环条件 ap_count → number！
       官方 v5.2.1/v5.4.1 例程同款日志 "Total APs scanned = 0, actual AP number
       ap_info holds = N"——固件的 esp_wifi_scan_get_ap_num 统计路径返回 0，
       但 esp_wifi_scan_get_ap_records 正常拷贝 N 条记录（number 是输入输出参数，
       被改写为实际拷贝数）。官方例程打印用 number；我们此前用 ap_count →
       记录全部被丢弃 → 0 AP 上报。146 轮 ld 修复 + v5.2.1 切换后 number=3（固件
       已登记 AP），此修复让 3 条记录真正上报。 */
    for (int i = 0; (i < DEFAULT_SCAN_LIST_SIZE) && (i < number); i++) {
        /* 驱动层逐条打印 AP——
           join 扫描（rt_wlan_connect 内部）期间框架单槽 event_tab 的
           SCAN_REPORT handler 被 join 回调覆盖（dev_wlan_mgnt.c
           event_tab[event].handler = handler），blink 的列表打印失效
           （"Scan done! total 0" 是 s_ap_count 未更新的显示误导）。
           驱动层打印不受 handler 覆盖影响——任何扫描（blink/join/msh）
           都输出完整 AP 列表。 */
        rt_memset(&wlan_info, 0, sizeof(wlan_info));
        rt_memcpy(&wlan_info.bssid[0], ap_info[i].bssid, 6);
        rt_memcpy(wlan_info.ssid.val, ap_info[i].ssid , strlen(ap_info[i].ssid));

        wlan_info.ssid.len = strlen(ap_info[i].ssid);
        wlan_info.hidden = 0;
        wlan_info.channel = (rt_int16_t)ap_info[i].primary;
        wlan_info.rssi = -(char)(0x100 - ap_info[i].rssi);
        wlan_info.band = RT_802_11_BAND_2_4GHZ;
        wlan_info.security = SECURITY_UNKNOWN;

        buff.data = &wlan_info;
        buff.len = sizeof(wlan_info);
        rt_wlan_dev_indicate_event_handle(wifi_sta.wlan, RT_WLAN_DEV_EVT_SCAN_REPORT, &buff);
    }
    esp_wifi_scan_stop();
    /* 上报扫描完成：rt_wlan_scan_with_info 依赖该事件唤醒（否则 5s 超时返回 -2） */
    rt_wlan_dev_indicate_event_handle(wifi_sta.wlan, RT_WLAN_DEV_EVT_SCAN_DONE, RT_NULL);
    return RT_EOK;
}

static int drv_wlan_get_rssi(struct rt_wlan_device *wlan)
{
    return 0;
}

static rt_err_t drv_wlan_set_powersave(struct rt_wlan_device *wlan, int level)
{
    return RT_EOK;
}

static int drv_wlan_get_powersave(struct rt_wlan_device *wlan)
{
    return 0;
}

static rt_err_t drv_wlan_cfg_promisc(struct rt_wlan_device *wlan, rt_bool_t start)
{
    return RT_EOK;
}

static rt_err_t drv_wlan_cfg_filter(struct rt_wlan_device *wlan, struct rt_wlan_filter *filter)
{
    return -RT_EINVAL;/* not support */
}

static rt_err_t drv_wlan_set_channel(struct rt_wlan_device *wlan, int channel)
{
    return RT_EOK;
}

static int drv_wlan_get_channel(struct rt_wlan_device *wlan)
{
    return 0;
}

static rt_err_t drv_wlan_set_country(struct rt_wlan_device *wlan, rt_country_code_t country_code)
{
    return RT_EOK;
}

static rt_country_code_t drv_wlan_get_country(struct rt_wlan_device *wlan)
{
    return 0;   //RT_EOK;
}

static rt_err_t drv_wlan_set_mac(struct rt_wlan_device *wlan, rt_uint8_t mac[])
{
    return RT_EOK;
}

static rt_err_t drv_wlan_get_mac(struct rt_wlan_device *wlan, rt_uint8_t mac[])
{
    return RT_EOK;
}

static int drv_wlan_recv(struct rt_wlan_device *wlan, void *buff, int len)
{
    return RT_EOK;
}

static int drv_wlan_send(struct rt_wlan_device *wlan, void *buff, int len)
{
    struct drv_wifi* wifi = wlan->user_data;
    esp_wifi_internal_tx(wifi->wifi_if, buff, len);
    return RT_EOK;
}

static const struct rt_wlan_dev_ops ops =
{
    .wlan_init              = drv_wlan_init,
    .wlan_mode              = drv_wlan_mode,
    .wlan_scan              = drv_wlan_scan,
    .wlan_join              = drv_wlan_join,
    .wlan_softap            = drv_wlan_softap,
    .wlan_disconnect        = drv_wlan_disconnect,
    .wlan_ap_stop           = drv_wlan_ap_stop,
    .wlan_ap_deauth         = drv_wlan_ap_deauth,
    .wlan_scan_stop         = drv_wlan_scan_stop,
    .wlan_get_rssi          = drv_wlan_get_rssi,
    .wlan_set_powersave     = drv_wlan_set_powersave,
    .wlan_get_powersave     = drv_wlan_get_powersave,
    .wlan_cfg_promisc       = drv_wlan_cfg_promisc,
    .wlan_cfg_filter        = drv_wlan_cfg_filter,
    .wlan_set_channel       = drv_wlan_set_channel,
    .wlan_get_channel       = drv_wlan_get_channel,
    .wlan_set_country       = drv_wlan_set_country,
    .wlan_get_country       = drv_wlan_get_country,
    .wlan_set_mac           = drv_wlan_set_mac,
    .wlan_get_mac           = drv_wlan_get_mac,
    .wlan_recv              = drv_wlan_recv,
    .wlan_send              = drv_wlan_send,
};

int rt_hw_wifi_init(void)
{
    // 初始化nvs_flash
    esp_err_t esp_ret = nvs_flash_init();

    if (esp_ret == ESP_ERR_NVS_NO_FREE_PAGES || esp_ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        esp_ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(esp_ret);

    /* 修正：移除的无条件 nvs_flash_erase——
       drv_wlan_init 已设 WIFI_STORAGE_RAM（固件不再读写 NVS 的 WiFi 配置），
       历史崩溃写坏的配置对固件无影响（不读取）；无条件 erase 徒增启动期
       NVS 日志量（放大 165 轮定案的 esp_log 并发崩溃窗口），且磨损 flash。
       保留 NO_FREE_PAGES/NEW_VERSION 时的按需擦除。 */
    ESP_ERROR_CHECK(esp_ret);

    // 向系统注册
    static struct rt_wlan_device wlan;
    static struct rt_wlan_device wlan2;

    rt_memset(&wifi_sta, 0, sizeof(wifi_sta));
    wifi_sta.wifi_if = WIFI_IF_STA;
    rt_err_t ret = rt_wlan_dev_register(&wlan, RT_WLAN_DEVICE_STA_NAME, &ops, 0, &wifi_sta);
    wifi_sta.wlan = &wlan;

    rt_memset(&wifi_ap, 0, sizeof(wifi_ap));
    wifi_ap.wifi_if = WIFI_IF_AP;
    ret |= rt_wlan_dev_register(&wlan2, RT_WLAN_DEVICE_AP_NAME, &ops, 0, &wifi_ap);
    wifi_ap.wlan = &wlan2;

    return ret;
}

INIT_DEVICE_EXPORT(rt_hw_wifi_init);

#endif /* RT_USING_WIFI */
