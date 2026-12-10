/*****************************************************************************
 *  IoT_wsn_06 —— MQTT 连接状态指示灯（状态驱动 + 事件集唤醒）
 *
 *  需求（用户 2026-11-28 确认，去掉原"省电=暗蓝"档）：
 *    完全断开 MQTT  -> 红灯闪烁
 *    正常连上       -> 暗绿色常亮
 *
 *  设计要点：
 *    1. 状态驱动而非事件驱动：事件集只负责"状态可能变了，唤醒去看一眼"，
 *       线程醒来后读 mqtt_is_up() 的当前状态决定显示——避免"事件到达顺序
 *       与真实状态不一致"导致的灯错。
 *    2. 事件由 app_main 在 MQTT 会话状态翻转时 post（连接成功 / 判死掉线），
 *       本文件只提供 post 入口，不直接读网络栈内部状态。
 *    3. 不新增任何接口：灯通过现有 dev_rgb 的 IND_CLIENT_COUNT 语义显示
 *       （level 0=红、1=绿；亮度 30/255 已是暗色）；IPC 用现有 run_ipc 事件集。
 *    4. 红灯闪烁用 500ms 周期翻转（亮/灭各 500ms），在线时常亮不刷新。
 *       周期是本文件本地常量，用户未指定，取演示默认值。
 *
 *  线程：由 app_main 调用 indicator_status_start() 启动，走 run_task 组件，
 *        优先级 24（低于网络 worker 16、高于 sys 显示类），栈 1024 B。
 *****************************************************************************/
#include <rtthread.h>

#include "dev.h"
#include "dev_indicator.h"
#include "run_ipc.h"
#include "run_task.h"
#include "svc_mqtt.h"

/* 状态变化事件位：连上 / 掉线都用同一位，醒来读当前状态即可 */
#define IND_EVT_LINK_CHANGE   (1u << 0)

/* 红灯闪烁周期（用户未指定，演示默认 500ms 翻转一次） */
#define IND_BLINK_PERIOD_MS   500u

static ipc_event_t s_ind_evt;
static rt_bool_t   s_inited  = RT_FALSE;
static rt_bool_t   s_running = RT_FALSE;
static rt_bool_t   s_last_online = RT_FALSE;   /* 上次显示对应的状态，避免重复刷新 */
static rt_bool_t   s_red_phase   = RT_FALSE;   /* 红灯闪烁相位 */

/* app_main 在 MQTT 状态翻转时调用；ISR 不可调用（事件集 post 需线程上下文语义，
 * 这里只在主循环调用）。状态可能连发，事件集按位合并，天然去重。 */
void indicator_status_notify(void)
{
    if (s_inited == RT_TRUE)
    {
        (void)ipc_event_post(&s_ind_evt, IND_EVT_LINK_CHANGE);
    }
}

static void show_by_state(rt_bool_t online)
{
    if (online == RT_TRUE)
    {
        /* 在线：暗绿常亮。level=1 -> rgb_show_client_count(1) -> 绿色，亮度 30/255 */
        (void)indicator_show(&dev_rgb, (rt_uint8_t)IND_CLIENT_COUNT, 1);
    }
    else
    {
        /* 断连：红/灭交替。level=0 -> 红色；IND_IDLE -> 熄灭 */
        if (s_red_phase != RT_FALSE)
        {
            (void)indicator_show(&dev_rgb, (rt_uint8_t)IND_CLIENT_COUNT, 0);
        }
        else
        {
            (void)indicator_show(&dev_rgb, (rt_uint8_t)IND_IDLE, 0);
        }
        s_red_phase = (s_red_phase == RT_FALSE) ? RT_TRUE : RT_FALSE;
    }
}

static void indicator_thread_entry(void *arg)
{
    rt_uint32_t recv = 0u;

    (void)arg;

    /* 首帧：按当前状态显示，不等事件 */
    s_last_online = (mqtt_is_up() == RT_TRUE) ? RT_TRUE : RT_FALSE;
    show_by_state(s_last_online);

    for (;;)
    {
        rt_bool_t online;

        /* 断连时 500ms 超时唤醒用于翻转红灯；在线时等待状态变化事件。
         * 超时返回 -RT_ETIMEOUT 是"没事件但到点要翻灯"，不是错误，照常读状态。 */
        if (s_last_online == RT_TRUE)
        {
            (void)ipc_event_wait(&s_ind_evt, IND_EVT_LINK_CHANGE,
                                 RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                                 IPC_WAIT_FOREVER, &recv);
        }
        else
        {
            (void)ipc_event_wait(&s_ind_evt, IND_EVT_LINK_CHANGE,
                                 RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                                 IND_BLINK_PERIOD_MS, &recv);
        }

        /* 状态驱动的核心：不信任事件内容，一律读当前状态 */
        online = (mqtt_is_up() == RT_TRUE) ? RT_TRUE : RT_FALSE;

        if (online != s_last_online)
        {
            s_last_online = online;
            s_red_phase   = RT_FALSE;   /* 切换状态时从"灭"开始，闪烁相位重置 */
        }
        show_by_state(s_last_online);
    }
}

rt_err_t indicator_status_start(void)
{
    /* task_start() 把 cfg 内容拷进槽表、不保存指针，所以配置放栈上：
     * 启动完成后即释放，不占静态 RAM（Probe A 静态 RAM 预算 256B 很紧）。 */
    const task_cfg_t cfg =
    {
        "ind_status", indicator_thread_entry, RT_NULL,
        24u,        /* prio：低于 net_sta worker(16)，高于常规显示 */
        1024u,      /* stack：RGB 线程只调 led_strip，栈需求小；实测前保守取 1024 */
        5u          /* tick */
    };
    rt_err_t ret;

    if (s_running == RT_TRUE)
    {
        return RT_EOK;              /* 幂等：重复调用不重复建线程 */
    }
    if (s_inited != RT_TRUE)
    {
        ret = ipc_event_init(&s_ind_evt, "ind_evt");
        if (ret != RT_EOK)
        {
            return ret;
        }
        s_inited = RT_TRUE;
    }

    ret = indicator_init(&dev_rgb);
    if (ret != RT_EOK)
    {
        return ret;
    }

    ret = task_start(&cfg);
    if (ret == RT_EOK)
    {
        s_running = RT_TRUE;
    }
    return ret;
}
