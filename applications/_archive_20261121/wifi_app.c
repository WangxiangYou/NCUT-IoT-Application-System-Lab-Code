/*****************************************************************************
 *  实验四 · WiFi 应用层（三种模式的统一调度）—— 实现
 *
 *  ── 三种模式 ────────────────────────────────────────────────
 *   AP   : 板子开热点, 内置 DHCP/ARP 服务器, 客户端连上即拿到 10.10.0.100+
 *   STA  : 连接外部热点, 关闭省电, 事件回调上报成功/失败/断开
 *   NEXT : 先开热点 + HTTP 配网页, 浏览器提交目标热点凭证 -> 存 NVS -> 切 STA
 *
 *  ── 2026-11-12 重构（配合 wifi_mgr 线程）────────────────────
 *   1. 原 wifi_app_run() 的 while(1) 拆成 wifi_app_init() + wifi_app_poll()，
 *      由 wifi_mgr 线程驱动；一个固件里不再有两个永不返回的主循环。
 *   2. rt_wlan 事件回调 / HTTP 帧回调跑在 ESP-IDF 系统任务上下文，
 *      这里只调 wifi_mgr_post_* 投递邮箱，不打印、不取锁、不写 NVS。
 *      打印与动作全部在 wifi_mgr 线程里做（见 wifi_mgr.c 与 EXPERIMENT_NOTES 坑 34）。
 *   3. 所有应用日志走 EXP3_PRINT（实验三公共打印锁），与 5 条传感器线程串行不交错。
 *   4. msh 命令统一改名 wmode（官方框架已占用 `wifi`，见坑 33），
 *      命令函数本身不打印，只投邮箱。
 *
 *  ── 2026-11-14 编程练习（手册 P20）────────────────────────────
 *   (3) 上电时若 NVS 已有凭证则直接进 STA；新增 wmode reset 清凭证回 AP。
 *   (1) 断线事件启动指数退避重连 1/2/4/8/16 s，打印次数，到顶停止并回 AP。
 *   (2) AP/NEXT 下用板载 RGB LED 按接入客户端数 0/1/>=2 显示红/绿/蓝。
 *   wmode probe 是探针 B 的只读诊断入口（栈/堆仍用 list_thread / free 查看）。
 *   重连仍是"事件启动 + wifi_app_poll() 到点执行"的单执行点模型（决策 D-015 不变），
 *   不新增线程、不新增 IPC 对象、不触碰 drivers/。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>

#include "exp3_cfg.h"      /* EXP3_PRINT / s_print_mtx（实验三公共骨架） */
#include "wifi_cfg.h"
#include "wifi_drv.h"
#include "wifi_app.h"
#include "wifi_mgr.h"
#include "cfg_store.h"
#include "net_dhcpd.h"
#include "net_httpd.h"
#include "drv_rgb.h"       /* 编程练习 (2)：板载 WS2812B，只在实验四分支编译 */

/* WiFi 模式切换通知的弱默认实现：不含 exp3_core.c 的固件（如 MQTT）用它，
 * 避免引用 s_evt 造成未定义符号。含实验三骨架的固件由 exp3_core.c 的强实现覆盖。 */
void wifi_mode_changed_notify(void) __attribute__((weak));
void wifi_mode_changed_notify(void) { }

/* ======================= 模块状态 ======================= */
static wifi_mode_t          s_cur_mode   = WIFI_MODE_AP;
static volatile wifi_mode_t s_req_mode   = WIFI_MODE_AP;
static rt_bool_t            s_running    = RT_FALSE;
static rt_tick_t            s_last_retry = 0;

/* 配网阶段: 网页提交后由 wifi_mgr 线程写入 */
static volatile rt_bool_t s_cred_ready = RT_FALSE;
static char               s_new_ssid[CFG_SSID_MAX];
static char               s_new_pwd[CFG_PWD_MAX];

/* 当前 STA 目标(来自 NVS 或宏) */
static char s_sta_ssid[CFG_SSID_MAX];
static char s_sta_pwd[CFG_PWD_MAX];

/* ---- 编程练习 (1)：指数退避重连 ----
 * 这些变量只在 wifi_mgr 线程上下文读写（wmode 命令只投邮箱，不碰状态），
 * 因此不需要原子/volatile；IDF 事件回调也只投邮箱。零竞态、零新增线程/IPC。 */
static const rt_uint32_t s_backoff_ms[5] = { 1000, 2000, 4000, 8000, 16000 };
static rt_bool_t  s_retry_active = RT_FALSE;   /* 是否有一个待执行的退避重连 */
static rt_uint8_t s_retry_cnt    = 0;          /* 本轮已发起的重连次数 0..5 */
static rt_tick_t  s_retry_due    = 0;          /* 下一次重连的 tick 截止点 */
static rt_bool_t  s_intentional  = RT_FALSE;   /* 主动断开/切模式，禁止触发退避 */

/* ---- 编程练习 (2)：AP 客户端计数 ---- */
static int s_ap_clients = 0;

/* ---- 2026-11-21：STA-only 锁定（实验五 MQTT）----
 * 由 wifi_if_init() 在 wifi_mgr 线程创建之前置位，之后只在 wifi_mgr 线程读，
 * 无并发。三条语义见 wifi_app.h 的声明处。 */
static rt_bool_t s_sta_only = RT_FALSE;

/* ---- 2026-11-20：非阻塞模式切换两阶段状态机（取代 rt_thread_mdelay(500)）----
 * 旧实现在 wifi_mgr 线程里阻塞 500ms，让 prio 更高的本线程挤掉 relay_evt(20)/
 * display(25)，现场实测 msg latency max=891ms。现改成：
 *   阶段1：停旧模式、记下目标与到期 tick，立即返回（不阻塞）；
 *   阶段2：后续 wifi_app_poll() 到点后再启动新模式。
 * 期间 wifi_mgr 仍能收邮箱/巡检，调度抖动消失。全部变量只在 wifi_mgr 线程上下文读写。 */
typedef enum
{
    SW_IDLE = 0,
    SW_PENDING,          /* 已停旧模式，等待 500ms 后启动新模式 */
} sw_state_t;
static sw_state_t   s_sw_state   = SW_IDLE;
static wifi_mode_t  s_sw_target  = WIFI_MODE_AP;
static rt_tick_t    s_sw_due     = 0;
#define WIFI_SWITCH_DELAY_MS     500u

/* ---- 编程练习 (4)：STA 模式 RSSI -> RGB 亮度，2 s 采样一次 ---- */
static rt_tick_t s_rssi_tick = 0;

static const char *ps_name(int level)
{
    switch (level)
    {
    case WIFI_DRV_PS_NONE:      return "none";
    case WIFI_DRV_PS_MIN_MODEM: return "min";
    case WIFI_DRV_PS_MAX_MODEM: return "max";
    default:                    return "n/a";
    }
}

const char *wifi_mode_name(wifi_mode_t mode)
{
    switch (mode)
    {
    case WIFI_MODE_AP:   return "AP";
    case WIFI_MODE_STA:  return "STA";
    case WIFI_MODE_NEXT: return "NEXT";
    default:             return "?";
    }
}

wifi_mode_t wifi_app_get_mode(void)
{
    return s_cur_mode;
}

/* 2026-11-21：STA-only 锁定，见 wifi_app.h 声明处。
 * 只允许在 wifi_mgr 线程创建前调用（wifi_if_init 就是这么用的）。 */
void wifi_app_set_sta_only(rt_bool_t on)
{
    s_sta_only = on;
}

/* ======================= 回调上下文：只投递，绝不打印 ======================= */
/* 注册给 wifi_drv_set_evt_cb()。它跑在 rt_wlan 事件回调上下文（ESP-IDF 系统任务），
 * 不能调用含互斥量的 EXP3_PRINT，也不能做 NVS 写这类慢操作。 */
static void app_evt_dispatch(wifi_evt_t evt, const char *arg)
{
    wifi_mgr_post_evt(evt, arg);
}

/* 配网页面提交回调：同样在 HTTP 帧回调上下文，只投递凭证 */
static void on_credential(const char *ssid, const char *pwd)
{
    wifi_mgr_post_cred(ssid, pwd);
}

/* 退避序列：由断连事件调用，只在本线程（wifi_mgr）上下文执行 */
static void retry_on_lost(void)
{
    rt_uint32_t wait;

    if (!EXP4_RETRY_PROBE || s_intentional ||
        s_cur_mode != WIFI_MODE_STA || s_req_mode != WIFI_MODE_STA)
    {
        return;
    }

    if (s_retry_cnt >= 5)
    {
        /* 2026-11-21：STA-only（实验五 MQTT）绝不能回 AP。
         * wifi_if 接口层没有"从 AP 拉回 STA"的入口，一旦回 AP 就永久掉线；
         * 这里把计数钉在最后一档（16 s）继续重试，链路恢复后仍能自愈。 */
        if (s_sta_only)
        {
            EXP3_PRINT("[STA ] retry count reached 5, STA-only: keep retrying (16 s)\r\n");
            s_retry_cnt = 4;
        }
        else
        {
            /* 达到上限：停止、提示、自动回 AP。回 AP 本身会置 s_intentional，
               不会再启动新一轮重连。 */
            EXP3_PRINT("[STA ] retry limit reached (5), stop and fall back to AP\r\n");
            s_retry_active = RT_FALSE;
            wifi_app_request_mode(WIFI_MODE_AP);
            return;
        }
    }

    if (!s_retry_active)
    {
        wait = s_backoff_ms[s_retry_cnt];
        s_retry_active = RT_TRUE;
        s_retry_due = rt_tick_get() + rt_tick_from_millisecond(wait);
        EXP3_PRINT("[STA ] backoff: attempt #%u in %u ms (tick=%u)\r\n",
                   (unsigned)(s_retry_cnt + 1), (unsigned)wait,
                   (unsigned)rt_tick_get());
    }
    /* 已在序列中：不重置计数，避免 IDF 连发断连事件把退避永远卡在 1 s */
}

/* ======================= 事件日志（只由 wifi_mgr 线程调用） ======================= */
void wifi_app_on_evt(wifi_evt_t evt, const char *arg)
{
    switch (evt)
    {
    case WIFI_EVT_AP_STARTED:
        EXP3_PRINT("[AP  ] hotspot started: ssid=\"%s\" ch=%d\r\n",
                   WIFI_AP_SSID, (int)WIFI_AP_CHANNEL);
        break;

    case WIFI_EVT_AP_STA_JOIN:
        EXP3_PRINT("[AP  ] station connected: %s\r\n",
                   (arg != RT_NULL) ? arg : "?");
        EXP3_PRINT("[AP  ] DHCP will assign 10.10.0.100+\r\n");
        s_ap_clients++;
        if (s_cur_mode == WIFI_MODE_AP || s_cur_mode == WIFI_MODE_NEXT)
        {
            rgb_show_client_count(s_ap_clients);
        }
        break;

    case WIFI_EVT_AP_STA_LEAVE:
        EXP3_PRINT("[AP  ] station disconnected\r\n");
        if (s_ap_clients > 0)
        {
            s_ap_clients--;
        }
        if (s_cur_mode == WIFI_MODE_AP || s_cur_mode == WIFI_MODE_NEXT)
        {
            rgb_show_client_count(s_ap_clients);
        }
        break;

    case WIFI_EVT_STA_CONNECTED:
        /* 连接成功：退避计数清零，供下一次掉线重新从 1 s 开始 */
        s_retry_active = RT_FALSE;
        s_retry_cnt    = 0;
        EXP3_PRINT("[STA ] CONNECTED to \"%s\" ! (retry counter reset)\r\n",
                   (arg != RT_NULL && arg[0]) ? arg : s_sta_ssid);
        /* 上电 init 时 WiFi 可能还没起来（0x3001），这里补一次省电等级下发 */
        if (wifi_drv_apply_ps() != RT_EOK)
        {
            EXP3_PRINT("[PS  ] apply after connect failed\r\n");
        }
        s_rssi_tick = 0;        /* 下一轮 poll 立即采样 RSSI */
        break;

    case WIFI_EVT_STA_FAIL:
        /* 首次连接失败（含扫不到 AP / 握手失败）也要启动退避。
         * 原实现只打印，导致上电直接 STA 失败后 active=0、永不重连
         * （日志里 "connect failed, keep retrying in background" 是空话）。
         * retry_on_lost() 内含模式/主动断开/上限判定，可安全复用。 */
        EXP3_PRINT("[STA ] CONNECT FAILED (ssid \"%s\")\r\n", s_sta_ssid);
        if (s_cur_mode == WIFI_MODE_STA)
        {
            rgb_off();          /* 只在仍处于 STA 时灭灯；见下方 STA_LOST 的说明 */
        }
        retry_on_lost();
        break;

    case WIFI_EVT_STA_LOST:
        EXP3_PRINT("[STA ] DISCONNECTED, will retry\r\n");
        /* 2026-11-17 修复：IDF 的断连事件是异步的，wmode ap 触发的主动断开
         * 会晚一轮才到这里。此时模式已切到 AP、红灯刚由 mode_start(AP) 点亮，
         * 若无条件 rgb_off() 就会把新模式的灯灭掉（现场现象：切 AP 后灯灭）。
         * 只有"确实还在 STA"才需要熄灭 RSSI 指示灯。 */
        if (s_cur_mode == WIFI_MODE_STA)
        {
            rgb_off();
        }
        retry_on_lost();
        break;

    default:
        break;
    }
}

/* ======================= 各模式的启停 ======================= */
static void mode_stop(wifi_mode_t mode)
{
    switch (mode)
    {
    case WIFI_MODE_AP:
    case WIFI_MODE_NEXT:
        wifi_drv_ap_stop();
        rgb_off();                 /* 切走 AP：熄灭状态灯 */
        s_ap_clients = 0;
        break;
    case WIFI_MODE_STA:
        /* 主动断开：置标志，防止这次断开事件被误判成"掉线"而启动退避 */
        s_intentional   = RT_TRUE;
        s_retry_active  = RT_FALSE;
        wifi_drv_sta_disconnect();
        break;
    default:
        break;
    }
    s_running = RT_FALSE;
}

static rt_err_t mode_start(wifi_mode_t mode)
{
    rt_uint8_t mac[6];
    rt_err_t   ret = RT_EOK;

    switch (mode)
    {
    case WIFI_MODE_AP:
        ret = wifi_drv_ap_start(WIFI_AP_SSID, WIFI_AP_PASSWORD, WIFI_AP_CHANNEL);
        if (ret == RT_EOK && wifi_drv_get_ap_mac(mac) == RT_EOK)
        {
            ap_dhcpd_init(mac);          /* DHCP + ARP 服务器 */
        }
        s_ap_clients = 0;
        rgb_show_client_count(0);       /* 0 个客户端 -> 红 */
        break;

    case WIFI_MODE_NEXT:
        /* 配网阶段: 先当 AP，再加 HTTP 表单服务器 */
        ret = wifi_drv_ap_start(WIFI_AP_SSID, WIFI_AP_PASSWORD, WIFI_AP_CHANNEL);
        if (ret == RT_EOK && wifi_drv_get_ap_mac(mac) == RT_EOK)
        {
            ap_dhcpd_init(mac);
            httpd_init(mac, on_credential);
            s_cred_ready = RT_FALSE;
            EXP3_PRINT("[NEXT] config portal ready: 连接热点 \"%s\", 浏览器打开 "
                       "http://10.10.0.1/\r\n", WIFI_AP_SSID);
        }
        s_ap_clients = 0;
        rgb_show_client_count(0);
        break;

    case WIFI_MODE_STA:
        /* 重新进入 STA：清掉上一轮的退避计数与主动断开标志 */
        s_intentional   = RT_FALSE;
        s_retry_active  = RT_FALSE;
        s_retry_cnt     = 0;
        rgb_off();              /* STA 用 RSSI 亮度，先灭灯等首个采样 */
        s_rssi_tick     = 0;

        /* 优先用 NVS 里存的凭证, 没有再用宏里的默认值 */
        if (cfg_store_load(s_sta_ssid, sizeof(s_sta_ssid),
                           s_sta_pwd, sizeof(s_sta_pwd)) != RT_EOK)
        {
            rt_strncpy(s_sta_ssid, WIFI_STA_SSID, sizeof(s_sta_ssid) - 1);
            rt_strncpy(s_sta_pwd,  WIFI_STA_PASSWORD, sizeof(s_sta_pwd) - 1);
            EXP3_PRINT("[STA ] no credential in NVS, use built-in default\r\n");
        }
        else
        {
            EXP3_PRINT("[STA ] credential loaded from NVS: ssid=\"%s\"\r\n", s_sta_ssid);
        }
        EXP3_PRINT("[STA ] connecting to \"%s\" ...\r\n", s_sta_ssid);
        ret = wifi_drv_sta_connect(s_sta_ssid, s_sta_pwd);
        if (ret != RT_EOK)
        {
            /* 扫描阶段同步失败（not find ap）不发事件，这里直接启动退避，
               否则上电首次连不上就永远停在未连接态（2026-11-16 现场所见）。 */
            EXP3_PRINT("[STA ] connect failed, start backoff in background\r\n");
            retry_on_lost();
        }
        break;

    default:
        ret = -RT_EINVAL;
        break;
    }

    s_running = (ret == RT_EOK);

    /* 2026-11-20：模式已落地（含上电初始化），通知 relay_evt 重新下发 ADC 配置。
     * 用弱符号钩子解耦：exp3_core.c 提供强实现（发 EVT_WIFI_MODE）；
     * MQTT 分支不编译 exp3_core.c 时走本文件弱空实现，不产生未定义符号。 */
    if (ret == RT_EOK)
    {
        wifi_mode_changed_notify();
    }
    return ret;
}

/* ======================= 初始化与周期巡检（由 wifi_mgr 线程驱动） ======================= */
rt_err_t wifi_app_init(wifi_mode_t default_mode)
{
    if (wifi_drv_init() != RT_EOK)
    {
        EXP3_PRINT("[APP ] wifi init failed\r\n");
        return -RT_ERROR;
    }
    wifi_drv_set_evt_cb(app_evt_dispatch);

    rgb_init();   /* 编程练习 (2)：配置 GPIO8 并熄灭 */

    /* status 命令在还没进过 STA 时也能显示默认目标 */
    rt_strncpy(s_sta_ssid, WIFI_STA_SSID, sizeof(s_sta_ssid) - 1);
    s_sta_ssid[sizeof(s_sta_ssid) - 1] = '\0';
    rt_strncpy(s_sta_pwd, WIFI_STA_PASSWORD, sizeof(s_sta_pwd) - 1);
    s_sta_pwd[sizeof(s_sta_pwd) - 1] = '\0';

    /* 编程练习 (3)：NVS 已有凭证时上电直接 STA，无需再次配网。
       用户仍可用 wmode ap/next 强制回配网，wmode reset 清凭证。 */
    if (s_sta_only)
    {
        /* 2026-11-21：实验五纯 STA，不看凭证、不起 AP/NEXT。
         * 旧逻辑在没有凭证时会真的 ap_start + DHCP 服务器起来，与实验五无关。 */
        EXP3_PRINT("[APP ] STA-only locked: start STA directly (no AP)\r\n");
        default_mode = WIFI_MODE_STA;
    }
    else if (cfg_store_exist())
    {
        EXP3_PRINT("[APP ] credential found in NVS, boot directly into STA\r\n");
        default_mode = WIFI_MODE_STA;
    }
    else
    {
        EXP3_PRINT("[APP ] no credential in NVS, boot into AP (default)\r\n");
    }

    s_cur_mode   = default_mode;
    s_req_mode   = default_mode;
    /* 从"启动完成"开始计时，而不是启动之前：否则一次耗时的 connect
       会被算进重连间隔，poll() 一返回就立刻又发起一次连接。 */
    {
        rt_err_t ret = mode_start(default_mode);
        s_last_retry = rt_tick_get();
        return ret;
    }
}

void wifi_app_poll(void)
{
    /* 模式切换两阶段状态机（2026-11-20，取代 wiki_app 内的 500ms 阻塞）：
     *   阶段1 停旧模式+记到期点，阶段2 到点后启动新模式。
     * 状态机放在最前，确保本轮里所有判断看到的 s_cur_mode 是一致的。 */

    /* 阶段2：到点后启动目标模式（不阻塞） */
    if (s_sw_state == SW_PENDING &&
        (rt_tick_t)(rt_tick_get() - s_sw_due) < (rt_tick_t)(RT_TICK_MAX / 2))
    {
        s_sw_state = SW_IDLE;
        s_cur_mode = s_sw_target;
        s_last_retry = rt_tick_get();
        mode_start(s_cur_mode);
        s_last_retry = rt_tick_get();   /* 从启动完成起算 */
    }

    /* 阶段1a：wmode 发来的模式切换请求（SW_PENDING 期间不重复启动） */
    if (s_sw_state == SW_IDLE && s_req_mode != s_cur_mode)
    {
        EXP3_PRINT("[APP ] switching %s -> %s ...\r\n",
                   wifi_mode_name(s_cur_mode), wifi_mode_name(s_req_mode));
        mode_stop(s_cur_mode);
        s_sw_target  = s_req_mode;
        s_sw_due     = rt_tick_get() + rt_tick_from_millisecond(WIFI_SWITCH_DELAY_MS);
        s_sw_state   = SW_PENDING;
    }

    /* 阶段1b：NEXT 配网模式收到凭证后切 STA（凭证已由 wifi_mgr 线程存进 NVS）。
     * 凭证在阶段1 就拷进 s_sta_*，与旧实现在 mdelay 后拷贝行为等价；
     * 同时把 s_req_mode 设为 STA，让阶段2 的 mode_start 用新凭证。 */
    if (s_sw_state == SW_IDLE && s_cur_mode == WIFI_MODE_NEXT && s_cred_ready)
    {
        s_cred_ready = RT_FALSE;
        EXP3_PRINT("[NEXT] credential received, AP -> STA ...\r\n");
        mode_stop(WIFI_MODE_NEXT);

        rt_strncpy(s_sta_ssid, s_new_ssid, sizeof(s_sta_ssid) - 1);
        s_sta_ssid[sizeof(s_sta_ssid) - 1] = '\0';
        rt_strncpy(s_sta_pwd, s_new_pwd, sizeof(s_sta_pwd) - 1);
        s_sta_pwd[sizeof(s_sta_pwd) - 1] = '\0';

        s_sw_target = WIFI_MODE_STA;
        s_sw_due    = rt_tick_get() + rt_tick_from_millisecond(WIFI_SWITCH_DELAY_MS);
        s_sw_state  = SW_PENDING;
        s_req_mode  = WIFI_MODE_STA;   /* 供后续 RSSI/重连判定 */
    }

    /* SW_PENDING 期间尚未真正切换，本轮不再做 RSSI/重连巡检 */
    if (s_sw_state == SW_PENDING)
    {
        return;
    }

    /* 3) STA 已连接：每 2 s 采样一次 RSSI，用 RGB 亮度指示（编程练习 (4)）
     *    必须在下面的"非 STA 直接 return"之前，否则永远走不到。 */
    if (s_cur_mode == WIFI_MODE_STA && s_req_mode == WIFI_MODE_STA &&
        !s_intentional && wifi_drv_sta_is_connected() &&
        (rt_tick_t)(rt_tick_get() - s_rssi_tick) >= rt_tick_from_millisecond(2000))
    {
        int rssi;

        s_rssi_tick = rt_tick_get();
        if (wifi_drv_sta_get_rssi(&rssi) == RT_EOK)
        {
            rgb_show_rssi(rssi);
        }
    }

    /* 4) STA 掉线重连
     *    默认：事件启动 + 指数退避，本函数只按 deadline 推进（唯一的执行点）。
     *    EXP4_RETRY_PROBE=0：熔断，退回旧的固定 10 s 轮询。 */
    if (s_cur_mode != WIFI_MODE_STA || s_req_mode != WIFI_MODE_STA ||
        s_intentional || wifi_drv_sta_is_connected())
    {
        return;
    }

    if (EXP4_RETRY_PROBE)
    {
        if (s_retry_active &&
            (rt_tick_t)(rt_tick_get() - s_retry_due) < (rt_tick_t)(RT_TICK_MAX / 2))
        {
            rt_err_t cret;
            s_retry_active = RT_FALSE;
            s_retry_cnt++;
            EXP3_PRINT("[STA ] reconnect #%u/5 (tick=%u) to \"%s\"\r\n",
                       (unsigned)s_retry_cnt, (unsigned)rt_tick_get(), s_sta_ssid);
            cret = wifi_drv_sta_connect(s_sta_ssid, s_sta_pwd);
            /* 2026-11-16 修复：区分两种失败路径——
             *   返回 RT_EOK：框架已发起 join，结果由后续事件判定
             *     （成功 -> STA_CONNECTED 清零；失败 -> STA_LOST 推进下一档）。
             *   返回非 EOK：扫描阶段就失败（如 not find ap, dev_wlan_mgnt.c:936），
             *     框架【不发任何事件】，若不等这里主动推进，s_retry_active=0
             *     且无后续事件 → 永久卡在当前档位（现场实测卡在 #1/5）。
             * retry_on_lost() 内部已判上限（>=5 回 AP）与模式，可安全复用。 */
            if (cret != RT_EOK)
            {
                retry_on_lost();
            }
        }
    }
    else if ((rt_tick_get() - s_last_retry) > rt_tick_from_millisecond(10000))
    {
        s_last_retry = rt_tick_get();
        EXP3_PRINT("[STA ] retry connecting \"%s\" ... (fixed 10s fallback)\r\n",
                   s_sta_ssid);
        wifi_drv_sta_connect(s_sta_ssid, s_sta_pwd);
    }
}

/* ======================= 命令动作（只由 wifi_mgr 线程调用） ======================= */
void wifi_app_request_mode(wifi_mode_t mode)
{
    /* 2026-11-21：STA-only 锁定下拒绝任何非 STA 切换（含 msh 的 wmode ap/next/reset）。
     * 否则一次误操作就会把实验五拉到 AP，MQTT 再也回不来。 */
    if (s_sta_only && mode != WIFI_MODE_STA)
    {
        EXP3_PRINT("[APP ] STA-only locked: reject %s request\r\n",
                   wifi_mode_name(mode));
        return;
    }

    /* 离开 STA 的请求先封锁退避：避免 mode_stop() 尚未执行时，
       残留的断连事件反向发起 STA 重连（坑 49 的原始病根）。 */
    if (mode != WIFI_MODE_STA)
    {
        s_retry_active = RT_FALSE;
        s_intentional  = RT_TRUE;
    }

    if (mode == s_cur_mode)
    {
        EXP3_PRINT("[APP ] already in %s mode\r\n", wifi_mode_name(mode));
        s_req_mode = mode;
        return;
    }
    s_req_mode = mode;
    EXP3_PRINT("[APP ] request %s -> %s, will switch shortly\r\n",
               wifi_mode_name(s_cur_mode), wifi_mode_name(mode));
}

void wifi_app_status(void)
{
    int ps = wifi_drv_get_ps();

    EXP3_PRINT("[APP ] mode=%s, ap_running=%d, sta_connected=%d, ps=%s\r\n",
               wifi_mode_name(s_cur_mode), (int)s_running,
               (int)wifi_drv_sta_is_connected(), ps_name(ps));
    EXP3_PRINT("[APP ] AP ssid=\"%s\" ch=%d, sta target=\"%s\"\r\n",
               WIFI_AP_SSID, (int)WIFI_AP_CHANNEL, s_sta_ssid);

    if ((s_cur_mode == WIFI_MODE_AP || s_cur_mode == WIFI_MODE_NEXT) && s_running)
    {
        /* 编程练习 (4)：AP 设备列表 + 事件计数交叉校验。
         * wifi_client_t 数组在栈上（4x8=32 B），不占静态区。 */
        wifi_client_t cl[4];
        int n = wifi_drv_ap_get_clients(cl, 4);
        int i;

        if (n < 0)
        {
            EXP3_PRINT("[AP  ] client list unavailable (err=%d)\r\n", n);
        }
        else
        {
            EXP3_PRINT("[AP  ] clients: events=%d, sta_list.num=%d%s\r\n",
                       s_ap_clients, n,
                       (n != s_ap_clients) ? "  <-- MISMATCH (event lost?)" : "");
            for (i = 0; i < n; i++)
            {
                EXP3_PRINT("[AP  ]   #%d %02x:%02x:%02x:%02x:%02x:%02x rssi=%d dBm\r\n",
                           i,
                           cl[i].mac[0], cl[i].mac[1], cl[i].mac[2],
                           cl[i].mac[3], cl[i].mac[4], cl[i].mac[5],
                           (int)cl[i].rssi);
            }
        }
    }
    else if (s_cur_mode == WIFI_MODE_STA && wifi_drv_sta_is_connected())
    {
        int rssi;

        if (wifi_drv_sta_get_rssi(&rssi) == RT_EOK)
        {
            EXP3_PRINT("[STA ] rssi=%d dBm (RGB brightness follows)\r\n", rssi);
        }
    }
}

/* 编程练习 (4)：低功耗等级。level<0 表示只查询。
 * 注意 esp_wifi_set_ps 只对 STA 生效；AP 模式下直接拒绝，避免"测不出变化"被误判。 */
void wifi_app_set_ps(int level)
{
    rt_err_t ret;
    int readback;

    if (level < 0)
    {
        readback = wifi_drv_get_ps();
        EXP3_PRINT("[PS  ] current level=%d (%s)\r\n",
                   readback, ps_name(readback));
        return;
    }

    if (s_cur_mode != WIFI_MODE_STA)
    {
        EXP3_PRINT("[PS  ] only effective in STA mode (current %s)\r\n",
                   wifi_mode_name(s_cur_mode));
        return;
    }

    ret      = wifi_drv_set_ps(level);
    readback = wifi_drv_get_ps();
    EXP3_PRINT("[PS  ] request=%s ret=%d readback=%s\r\n",
               ps_name(level), (int)ret, ps_name(readback));
    if (ret != RT_EOK || readback != level)
    {
        EXP3_PRINT("[PS  ] WARNING: not applied (WiFi not init? not connected?)\r\n");
    }
}

/* 探针 B 的只读诊断入口：不修改任何状态 */
void wifi_app_probe(void)
{
    rt_tick_t now = rt_tick_get();
    rt_int32_t remain = s_retry_active
        ? (rt_int32_t)(s_retry_due - now) : -1;

    EXP3_PRINT("[PROBE] mode=%s req=%s ap_running=%d sta_connected=%d\r\n",
               wifi_mode_name(s_cur_mode), wifi_mode_name(s_req_mode),
               (int)s_running, (int)wifi_drv_sta_is_connected());
    EXP3_PRINT("[PROBE] retry: probe=%d active=%d cnt=%u/5 due_in=%d tick intentional=%d\r\n",
               (int)EXP4_RETRY_PROBE, (int)s_retry_active,
               (unsigned)s_retry_cnt, (int)remain, (int)s_intentional);
    EXP3_PRINT("[PROBE] ap_clients=%d nvs_cred=%s tick=%u\r\n",
               s_ap_clients, cfg_store_exist() ? "yes" : "no", (unsigned)now);
    EXP3_PRINT("[PROBE] for stack/heap run: list_thread / free / list mq\r\n");
}

void wifi_app_clear_cred(void)
{
    if (cfg_store_clear() == RT_EOK)
    {
        EXP3_PRINT("[APP ] credential cleared\r\n");
    }
    else
    {
        EXP3_PRINT("[APP ] clear failed\r\n");
    }
}

void wifi_app_set_cred(const char *ssid, const char *pwd)
{
    rt_strncpy(s_new_ssid, ssid, sizeof(s_new_ssid) - 1);
    s_new_ssid[sizeof(s_new_ssid) - 1] = '\0';
    rt_strncpy(s_new_pwd, pwd, sizeof(s_new_pwd) - 1);
    s_new_pwd[sizeof(s_new_pwd) - 1] = '\0';

    if (cfg_store_save(s_new_ssid, s_new_pwd) == RT_EOK)
    {
        EXP3_PRINT("[NEXT] credentials saved to NVS: ssid=\"%s\"\r\n", s_new_ssid);
    }
    else
    {
        EXP3_PRINT("[NEXT] save to NVS failed, will use RAM only\r\n");
    }
    s_cred_ready = RT_TRUE;      /* wifi_app_poll() 会据此完成 AP -> STA */
}

void wifi_app_help(void)
{
    EXP3_PRINT("usage: wmode <ap|sta|next|status|clear|cred|reset|probe|ps>\r\n");
    EXP3_PRINT("       ap             - hotspot + DHCP/ARP (word_esp32)\r\n");
    EXP3_PRINT("       sta            - connect external hotspot\r\n");
    EXP3_PRINT("       next           - config portal, browser http://10.10.0.1/\r\n");
    EXP3_PRINT("       status         - mode/link + AP client list + RSSI + ps\r\n");
    EXP3_PRINT("       clear          - erase saved credential in NVS\r\n");
    EXP3_PRINT("       cred <ss> <pw> - set STA credential at runtime\r\n");
    EXP3_PRINT("       reset          - clear credential and force back to AP\r\n");
    EXP3_PRINT("       probe          - read-only diagnostics for Probe B\r\n");
    EXP3_PRINT("       ps [none|min|max] - WiFi power save (STA only), no arg = show\r\n");
}

/* ======================= msh 命令：只投邮箱，不打印 ======================= */
static void wmode(int argc, char **argv)
{
    if (argc < 2)
    {
        wifi_mgr_post_cmd(WM_CMD_HELP);
        return;
    }

    if (rt_strcmp(argv[1], "ap") == 0)
    {
        wifi_mgr_post_cmd(WM_CMD_AP);
    }
    else if (rt_strcmp(argv[1], "sta") == 0)
    {
        wifi_mgr_post_cmd(WM_CMD_STA);
    }
    else if (rt_strcmp(argv[1], "next") == 0)
    {
        wifi_mgr_post_cmd(WM_CMD_NEXT);
    }
    else if (rt_strcmp(argv[1], "status") == 0)
    {
        wifi_mgr_post_cmd(WM_CMD_STATUS);
    }
    else if (rt_strcmp(argv[1], "clear") == 0)
    {
        wifi_mgr_post_cmd(WM_CMD_CLEAR);
    }
    else if (rt_strcmp(argv[1], "reset") == 0)
    {
        wifi_mgr_post_cmd(WM_CMD_RESET);
    }
    else if (rt_strcmp(argv[1], "probe") == 0)
    {
        wifi_mgr_post_cmd(WM_CMD_PROBE);
    }
    else if (rt_strcmp(argv[1], "ps") == 0)
    {
        /* 无参数 = 查询；bit8-15 携带等级，0xFF 表示查询 */
        int level = 0xFF;

        if (argc >= 3)
        {
            if (rt_strcmp(argv[2], "none") == 0)
            {
                level = WIFI_DRV_PS_NONE;
            }
            else if (rt_strcmp(argv[2], "min") == 0)
            {
                level = WIFI_DRV_PS_MIN_MODEM;
            }
            else if (rt_strcmp(argv[2], "max") == 0)
            {
                level = WIFI_DRV_PS_MAX_MODEM;
            }
            else
            {
                wifi_mgr_post_cmd(WM_CMD_HELP);
                return;
            }
        }
        wifi_mgr_post_cmd(WM_PACK(WM_MSG_CMD,
                                  WM_CMD_PS | ((rt_uint32_t)level << 8)));
    }
    else if (rt_strcmp(argv[1], "cred") == 0)
    {
        if (argc < 4)
        {
            wifi_mgr_post_cmd(WM_CMD_HELP);
        }
        else
        {
            wifi_mgr_post_cred(argv[2], argv[3]);
        }
    }
    else
    {
        wifi_mgr_post_cmd(WM_CMD_HELP);
    }
}
MSH_CMD_EXPORT(wmode, WiFi mode: ap sta next status clear cred reset probe ps);
