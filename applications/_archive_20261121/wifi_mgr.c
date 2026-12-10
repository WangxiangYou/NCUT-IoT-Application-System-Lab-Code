/*****************************************************************************
 * 实验四 · WiFi 管理线程 —— 实现
 *
 * 一条线程兼顾两件事：
 *   - 阻塞在 s_wifi_cmd_mb（200ms 超时）：处理 msh 用户命令，所有 WiFi 日志在本线程打印；
 *   - 每次循环合并取走事件位图并逐个处理，再调 wifi_app_poll() 巡检。
 *
 * 2026-11-20 IPC 拆分（见 docs/IPC与线程框架检查报告.md）：
 *   - 命令（低频、不可丢）独占邮箱，投递用阻塞等待，不再被高频事件挤满静默丢弃；
 *   - 事件（高频、可合并）改为原子位图：IDF 回调只 OR 置位，不占邮箱；每事件独立
 *     参数槽，避免不同事件互相覆盖与撕裂读；
 *   - 凭证缓冲改双槽轮询，避免连续 wmode cred 覆盖未消费的凭证。
 *
 * 所有打印走 EXP3_PRINT（内含 s_print_mtx），与实验三 5 条线程的日志串行不交错。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>

#include "exp3_cfg.h"      /* EXP3_PRINT（实验三公共打印锁） */
#include "wifi_cfg.h"
#include "wifi_drv.h"
#include "wifi_app.h"
#include "wifi_mgr.h"
#include "cfg_store.h"     /* CFG_SSID_MAX / CFG_PWD_MAX */

/* ---------------- 命令邮箱（只装 WM_MSG_CMD，不可丢） ---------------- */
struct rt_mailbox s_wifi_cmd_mb;
static rt_ubase_t s_wifi_cmd_mb_pool[EXP4_WIFI_MB_DEPTH];

static wifi_mode_t s_default_mode = WIFI_MODE_AP;

/* ---------------- 事件位图（只装 WM_MSG_EVT，可合并） ----------------
 * bit N 对应 (wifi_evt_t)N。IDF 回调（sys_evt 任务上下文）只做原子 OR 置位，
 * 不打印、不取锁、不做慢操作；wifi_mgr 线程用原子 SWAP 一次取走全部再逐个处理。
 * 事件最多 6 种，位图一个 word 足够，不再有"邮箱深度 8 被打满丢事件"的问题。 */
#define WM_EVT_MAX              ((rt_uint32_t)WIFI_EVT_STA_LOST + 1u)
/* 参数最长是 SSID(32) 或 MAC(17)，40 B 足够，避免 6x64 浪费静态 DRAM */
#define WM_EVT_ARG_MAX          40u
static volatile rt_uint32_t s_evt_bits = 0;
static char s_evt_arg[WM_EVT_MAX][WM_EVT_ARG_MAX];   /* 每事件独立参数槽，避免跨事件覆盖 */

/* ---------------- 凭证双缓冲（连续 cred 不覆盖未消费项） ----------------
 * slot 号放在命令 word 的 bit8-15；wifi_mgr 处理 WM_CMD_CRED 时按槽号读取。 */
#define WM_CRED_SLOTS           2u
static char        s_cred_ssid[WM_CRED_SLOTS][CFG_SSID_MAX];
static char        s_cred_pwd[WM_CRED_SLOTS][CFG_PWD_MAX];
static rt_uint8_t  s_cred_slot = 0;

/* 命令投递失败计数（阻塞投递理论上不会发生，保留作最后防线） */
static volatile rt_uint32_t s_cmd_drop_cnt = 0;

static void post_cmd_word(rt_uint32_t op)
{
    rt_err_t e = rt_mb_send_wait(&s_wifi_cmd_mb,
                                 WM_PACK(WM_MSG_CMD, op), RT_WAITING_FOREVER);
    if (e != RT_EOK)
    {
        s_cmd_drop_cnt++;
    }
}

/* ---------------- 投递接口（回调上下文专用，绝不打印、绝不取锁） ---------------- */
void wifi_mgr_post_evt(wifi_evt_t evt, const char *arg)
{
    rt_uint32_t idx = (rt_uint32_t)evt;

    if (idx >= WM_EVT_MAX)
    {
        return;
    }
    if (arg != RT_NULL)
    {
        rt_strncpy(s_evt_arg[idx], arg, sizeof(s_evt_arg[idx]) - 1);
        s_evt_arg[idx][sizeof(s_evt_arg[idx]) - 1] = '\0';
    }
    else
    {
        s_evt_arg[idx][0] = '\0';
    }
    /* 原子置位：与取走方的原子清零配对，事件不丢、可合并 */
    __atomic_fetch_or(&s_evt_bits, (1u << idx), __ATOMIC_SEQ_CST);
}

void wifi_mgr_post_cmd(rt_uint32_t op)
{
    post_cmd_word(op);
}

void wifi_mgr_post_cred(const char *ssid, const char *pwd)
{
    /* 原子取号：msh 线程与 MQTT 线程可能并发调用，避免两个 cred 拿到同一槽覆盖 */
    rt_uint8_t slot = (rt_uint8_t)(__atomic_fetch_add(&s_cred_slot, 1, __ATOMIC_SEQ_CST) % WM_CRED_SLOTS);
    rt_strncpy(s_cred_ssid[slot], (ssid != RT_NULL) ? ssid : "", CFG_SSID_MAX - 1);
    s_cred_ssid[slot][CFG_SSID_MAX - 1] = '\0';
    rt_strncpy(s_cred_pwd[slot], (pwd != RT_NULL) ? pwd : "", CFG_PWD_MAX - 1);
    s_cred_pwd[slot][CFG_PWD_MAX - 1] = '\0';
    post_cmd_word(WM_CMD_CRED | ((rt_uint32_t)slot << 8));
}

/* ---------------- 消息处理（全部在本线程上下文） ---------------- */
static void handle_cmd(rt_uint32_t v)
{
    /* 低 8 位是子命令，高位可能携带参数（如 WM_CMD_PS 等级、CRED 槽号） */
    switch (v & 0xFFu)
    {
    case WM_CMD_AP:      wifi_app_request_mode(WIFI_MODE_AP);   break;
    case WM_CMD_STA:     wifi_app_request_mode(WIFI_MODE_STA);  break;
    case WM_CMD_NEXT:    wifi_app_request_mode(WIFI_MODE_NEXT); break;
    case WM_CMD_STATUS:  wifi_app_status();                     break;
    case WM_CMD_CLEAR:   wifi_app_clear_cred();                 break;
    case WM_CMD_CRED:
    {
        rt_uint32_t slot = (v >> 8) & 0xFFu;
        if (slot >= WM_CRED_SLOTS) slot = 0;
        wifi_app_set_cred(s_cred_ssid[slot], s_cred_pwd[slot]);
        break;
    }
    case WM_CMD_HELP:    wifi_app_help();                       break;
    case WM_CMD_RESET:   wifi_app_clear_cred();
                         wifi_app_request_mode(WIFI_MODE_AP);  break;
    case WM_CMD_PROBE:   wifi_app_probe();                     break;
    case WM_CMD_PS:
    {
        /* bit8-15 = 等级；0xFF 表示只查询当前等级 */
        int lv = (int)((v >> 8) & 0xFFu);
        wifi_app_set_ps((lv == 0xFF) ? -1 : lv);
        break;
    }
    default:                                                    break;
    }
}

/* 一次取走所有 pending 事件位并逐个处理（本线程上下文）。
 * 同类事件连续到达在取走前被合并成一位——这正是"事件可合并"的语义。 */
static void drain_events(void)
{
    rt_uint32_t bits = __atomic_fetch_and(&s_evt_bits, 0u, __ATOMIC_SEQ_CST);
    rt_uint32_t i;

    for (i = 0; i < WM_EVT_MAX; i++)
    {
        if (bits & (1u << i))
        {
            wifi_app_on_evt((wifi_evt_t)i,
                            s_evt_arg[i][0] ? s_evt_arg[i] : RT_NULL);
        }
    }
}

static void th_wifi_mgr(void *param)
{
    (void)param;

    /* 2026-11-21：横幅按调用方指定的默认模式区分。
     * 旧实现无条件打"实验四 WiFi 配网 (1 firmware / 3 modes)"，
     * 实验五（纯 STA）也会看到 AP 配网横幅，把排查方向带偏。 */
    if (s_default_mode == WIFI_MODE_STA)
    {
        EXP3_PRINT("\r\n===== WiFi STA (实验五 MQTT) =====\r\n");
        EXP3_PRINT("  STA target: %s (NVS 凭证存在时优先)\r\n", WIFI_STA_SSID);
        EXP3_PRINT("  cmd: wmode status | wmode cred <ss> <pw>\r\n");
    }
    else
    {
        EXP3_PRINT("\r\n===== 实验四 WiFi 配网 (1 firmware / 3 modes) =====\r\n");
        EXP3_PRINT("  AP : %s / ch%d   STA target: %s\r\n",
                   WIFI_AP_SSID, (int)WIFI_AP_CHANNEL, WIFI_STA_SSID);
        EXP3_PRINT("  cmd: wmode ap|sta|next|status|clear|cred\r\n");
    }

    /* WiFi 初始化也放在本线程：wait_device() 有 mdelay，且所有打印需走打印锁 */
    wifi_app_init(s_default_mode);

    for (;;)
    {
        rt_ubase_t word;

        /* 命令邮箱：200ms 超时兼作周期巡检节拍 */
        if (rt_mb_recv(&s_wifi_cmd_mb, &word,
                       rt_tick_from_millisecond(EXP4_WIFI_POLL_MS)) == RT_EOK)
        {
            handle_cmd(WM_VAL(word));
        }

        if (s_cmd_drop_cnt)
        {
            rt_uint32_t dropped = s_cmd_drop_cnt;
            s_cmd_drop_cnt = 0;
            EXP3_PRINT("[WMB ] command mailbox full, %u dropped (-RT_EFULL)\r\n",
                       (unsigned)dropped);
        }

        /* 合并取走事件位图并逐个处理（事件不进邮箱） */
        drain_events();

        /* 周期巡检：模式切换、配网凭证生效、STA 掉线重连 */
        wifi_app_poll();
    }
}

rt_err_t wifi_mgr_start(wifi_mode_t default_mode)
{
    rt_thread_t t;

    if (rt_mb_init(&s_wifi_cmd_mb, "e4_wcmd", s_wifi_cmd_mb_pool,
                   EXP4_WIFI_MB_DEPTH, RT_IPC_FLAG_PRIO) != RT_EOK)
    {
        return -RT_ERROR;
    }

    s_default_mode = default_mode;

    t = rt_thread_create("wifi_mgr", th_wifi_mgr, RT_NULL,
                         EXP4_WIFI_STACK, EXP4_WIFI_PRIO, 10);
    if (t == RT_NULL)
    {
        return -RT_ERROR;
    }
    rt_thread_startup(t);
    return RT_EOK;
}
