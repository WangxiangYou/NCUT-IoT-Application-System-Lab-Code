/*****************************************************************************
 * 实验三 · 公共骨架（2026-11-12 从 exp3_main.c 物理抽出，核心逻辑一字未改）
 *
 *  本文件不含 main()，实验三与实验四共用。对外只暴露 exp3_core_start()。
 *  改动本文件等于同时改动两个实验，必须两边都回归编译。
 *
 * 五种 IPC 各归其位：
 *   信号量   PIR 中断 -> pir_evt
 *   事件集   pir_evt / env_smp -> display（叫醒）
 *   消息队列 同上 -> display（送数据）
 *   邮箱     tshell -> ctrl（4 字节命令字）
 *   互斥量   共享快照 / 红外独占 UART1 / 统一打印
 *
 * 关键约束：只调 RT-Thread 官方接口 + common/wsn_drivers.h 的驱动 API；
 * 红外一帧 236B @9600 约 245ms，必须由 s_ir_mtx 独占。
 *****************************************************************************/
#include <stdlib.h>
#include <string.h>
#include "wsn_drivers.h"
#include "exp3_cfg.h"
#include "exp3_core.h"

/* ---------------- IPC 对象与全局状态 ---------------- */
struct rt_event        s_evt;
struct rt_messagequeue s_mq;
struct rt_mailbox      s_mb;
struct rt_mutex        s_state_mtx;
struct rt_mutex        s_ir_mtx;
struct rt_mutex        s_print_mtx;
exp3_state_t           g_state;
rt_uint32_t            g_report_period_ms = EXP3_REPORT_PERIOD_MS;
volatile rt_bool_t     g_relay_test = RT_FALSE;

static rt_uint8_t s_mq_pool[RT_MQ_BUF_SIZE(sizeof(exp3_msg_t), EXP3_MQ_DEPTH)];
static rt_ubase_t s_mb_pool[EXP3_MB_DEPTH];

/* ---------------- 执行器封装 ---------------- */
static rt_err_t ac_emit(const rt_uint8_t *frame, const char *tag)
{
    rt_err_t e;

    if (frame == RT_NULL)
    {
        return -RT_ERROR;
    }
    rt_mutex_take(&s_ir_mtx, RT_WAITING_FOREVER);
    e = irtrans_send_frame(frame);
    rt_mutex_release(&s_ir_mtx);

    EXP3_PRINT("[AC] %-10s %s (236B)\r\n", tag ? tag : "?",
               (e == RT_EOK) ? "sent OK" : "SEND FAIL");
    if (e == RT_EOK)
    {
        g_state.ac_cnt++;
    }
    return e;
}

/* ---------------- msh 命令执行（只在 ctrl 线程里跑） ---------------- */
static void cmd_execute(rt_ubase_t word)
{
    rt_uint8_t  c = CMD_TYPE(word);
    rt_uint32_t v = CMD_VAL(word);

    switch (c)
    {
    case CMD_SERVO:
        servo_set_angle((int)v);
        rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
        g_state.servo_angle = (rt_uint8_t)v;
        g_state.cmd_cnt++;
        rt_mutex_release(&s_state_mtx);
        EXP3_PRINT("[CMD] servo %u deg\r\n", (unsigned)v);
        break;

    case CMD_FAN:
        if (v > 100u) v = 100u;
        fan_set_duty((rt_uint8_t)v);
        rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
        g_state.fan_duty = (rt_uint8_t)v;
        g_state.cmd_cnt++;
        rt_mutex_release(&s_state_mtx);
        EXP3_PRINT("[CMD] fan %u%%\r\n", (unsigned)v);
        break;

    case CMD_IR:
        ac_emit(exp3_cmd_frame((int)v), exp3_cmd_alias((int)v));
        rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
        g_state.cmd_cnt++;
        rt_mutex_release(&s_state_mtx);
        break;

    case CMD_RELAY_TEST:
    {
        int       i;
        rt_bool_t cur;

        g_relay_test = RT_TRUE;
        for (i = 0; i < 3; i++)
        {
            relay_set(RT_TRUE);
            EXP3_PRINT("[RELAY-TEST] %d/3 ON  -> GPIO%d=%d\r\n",
                       i + 1, (int)RELAY_PIN, (int)RELAY_ACTIVE_LEVEL);
            rt_thread_mdelay(500);
            relay_set(RT_FALSE);
            EXP3_PRINT("[RELAY-TEST] %d/3 OFF -> GPIO%d=%d\r\n",
                       i + 1, (int)RELAY_PIN,
                       (int)(RELAY_ACTIVE_LEVEL ? 0 : 1));
            rt_thread_mdelay(500);
        }
        rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
        cur = g_state.relay_on;
        rt_mutex_release(&s_state_mtx);
        relay_set(cur);
        g_relay_test = RT_FALSE;
        EXP3_PRINT("[RELAY-TEST] done, restored %s\r\n", cur ? "ON" : "OFF");
        break;
    }

    default:
        break;
    }
}

/* ---------------- 线程 1: pir_evt (prio 8) ----------------
 * 信号量等待 -> 发消息队列 + 置事件位。只搬运，不打印，避免串口拖慢中断链路。 */
static void th_pir(void *param)
{
    (void)param;
    for (;;)
    {
        rt_err_t   e;
        rt_uint8_t level;
        rt_uint32_t edges;
        exp3_msg_t m;

        e = hcsr501_wait_event(EXP3_PIR_SLICE_MS);
        if (e != RT_EOK)
        {
            continue;   /* 超时：只是切片到点，不算事件唤醒 */
        }
        g_state.wake_pir++;

        level = (rt_uint8_t)hcsr501_get_level();
        edges = hcsr501_edge_count();

        rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
        g_state.pir_level = level;
        g_state.pir_edges = edges;
        rt_mutex_release(&s_state_mtx);

        rt_memset(&m, 0, sizeof(m));
        m.src   = MSG_SRC_PIR;
        m.level = level;
        m.edges = edges;
        m.tick  = rt_tick_get();
        if (rt_mq_send(&s_mq, &m, sizeof(m)) == RT_EOK)
        {
            rt_event_send(&s_evt, EVT_PIR);
        }
    }
}

/* ---------------- 线程 2: ctrl (prio 12) ----------------
 * 阻塞在邮箱；一次唤醒后把邮箱排空，所有执行器动作串行在这里。 */
static void th_ctrl(void *param)
{
    (void)param;
    for (;;)
    {
        rt_ubase_t word;
        rt_uint32_t batch = 0;

        if (rt_mb_recv(&s_mb, &word, RT_WAITING_FOREVER) != RT_EOK)
        {
            continue;
        }
        g_state.wake_ctrl++;

        do
        {
            cmd_execute(word);
            batch++;
        } while (rt_mb_recv(&s_mb, &word, 0) == RT_EOK);

        if (batch > g_state.mb_batch_max)
        {
            g_state.mb_batch_max = batch;
        }
    }
}

/* ---------------- 线程 3: relay_evt (prio 20) ----------------
 * 光敏唯一采样者：200ms 读一次，写共享快照，按 35/50 滞回控继电器。
 * 只有 valid=TRUE 才参与判定，避免读失败时 lux=0 被误判成"很暗"。
 * 2026-11-20：等事件集而不是纯 mdelay —— 平时 200ms 超时照常采样；
 * WiFi 模式切换完成时收到 EVT_WIFI_MODE，先重新下发 ADC 通道配置再采样，
 * 让共用 ADC1 的模拟前端在 PHY 校准后自愈。本线程只 Clear 自己关心的位，
 * 不会吃掉 display 等待的 EVT_PIR/EVT_ENV。 */
static void th_relay(void *param)
{
    rt_uint32_t fails = 0;

    (void)param;
    for (;;)
    {
        ldr_data_t  d;
        rt_err_t    e;
        rt_uint32_t got = 0;

        rt_event_recv(&s_evt, EVT_WIFI_MODE,
                      RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                      rt_tick_from_millisecond(EXP3_LDR_PERIOD_MS), &got);
        if (got & EVT_WIFI_MODE)
        {
            rt_err_t re = ldr_reconfigure();
            EXP3_PRINT("[SENS] wifi mode changed, ldr reconfigure %s\r\n",
                       (re == RT_EOK) ? "OK" : "FAIL");
        }

        /* relay test 执行期间暂停自动控制，否则 200ms 周期会把测试状态覆盖掉 */
        if (g_relay_test)
        {
            continue;
        }

        e = ldr_read(&d);

        g_state.wake_relay++;

        if ((e == RT_EOK) && d.valid)
        {
            rt_bool_t cur;
            rt_bool_t want;

            if (fails)
            {
                EXP3_PRINT("[SENS] ldr recovered after %u fails\r\n", (unsigned)fails);
                fails = 0;
            }

            rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
            g_state.lux = d.lux;
            cur = g_state.relay_on;
            rt_mutex_release(&s_state_mtx);

            want = exp3_biz_relay_should_on(d.lux, cur);
            if (want != cur)
            {
                relay_set(want);
                rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
                g_state.relay_on = want;
                rt_mutex_release(&s_state_mtx);
                EXP3_PRINT("[RELAY] %s lux=%u\r\n",
                           want ? "ON " : "OFF", (unsigned)d.lux);
            }
        }
        else
        {
            fails++;
            if ((fails == 1u) || ((fails % 50u) == 0u))
            {
                EXP3_PRINT("[SENS] ldr FAILED count=%u err=%d valid=%d\r\n",
                           (unsigned)fails, (int)e, (int)d.valid);
            }
        }
    }
}

/* ---------------- 线程 4: env_smp (prio 22) ----------------
 * DHT11 + 结温；温度写快照，温湿度发消息队列。最坏 3s，所以放低优先级。 */
static void th_env(void *param)
{
    (void)param;
    for (;;)
    {
        dht11_data_t d;
        float        chip = 0.0f;
        rt_err_t     e1;
        rt_err_t     e2;
        exp3_msg_t   m;

        e1 = dht11_read(&d);
        e2 = chip_temp_read(&chip);
        g_state.wake_env++;

        rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
        if ((e1 == RT_EOK) && d.valid)
        {
            g_state.temp_x10 = (rt_int16_t)(d.temp * 10);
            g_state.humi     = (rt_uint8_t)d.humi;
        }
        if (e2 == RT_EOK)
        {
            g_state.chip_x10 = (rt_int16_t)(chip * 10.0f);
        }
        rt_mutex_release(&s_state_mtx);

        rt_memset(&m, 0, sizeof(m));
        m.src  = MSG_SRC_ENV;
        m.tick = rt_tick_get();
        if ((e1 == RT_EOK) && d.valid)
        {
            m.level    = 1;
            m.temp_x10 = (rt_int16_t)(d.temp * 10);
            m.humi     = (rt_uint8_t)d.humi;
        }
        if (rt_mq_send(&s_mq, &m, sizeof(m)) == RT_EOK)
        {
            rt_event_send(&s_evt, EVT_ENV);
        }

        rt_thread_mdelay(EXP3_ENV_PERIOD_MS);
    }
}

/* ---------------- 线程 5: display (prio 25) ----------------
 * 阻塞在事件集（1s 超时）：有事件立即打印，没事件按周期打快照。
 * 唤醒后非阻塞排空消息队列——事件集只叫醒，数据从队列取，两者必须配对。 */
static void th_display(void *param)
{
    (void)param;
    for (;;)
    {
        rt_uint32_t got = 0;
        rt_ssize_t  len;
        rt_uint32_t batch = 0;
        exp3_msg_t  m;

        rt_event_recv(&s_evt, EVT_PIR | EVT_ENV,
                      RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                      rt_tick_from_millisecond(g_report_period_ms), &got);

        g_state.wake_display++;
        g_state.evt_bits = got;

        while ((len = rt_mq_recv(&s_mq, &m, sizeof(m), 0)) > 0)
        {
            rt_uint32_t lat;

            if ((rt_size_t)len != sizeof(m))
            {
                continue;
            }
            batch++;
            lat = (rt_uint32_t)(rt_tick_get() - m.tick);
            if (lat < g_state.lat_min) g_state.lat_min = lat;
            if (lat > g_state.lat_max) g_state.lat_max = lat;
            g_state.lat_sum += lat;
            g_state.lat_cnt++;

            if (m.src == MSG_SRC_PIR)
            {
                g_state.pir_msg_cnt++;
                EXP3_PRINT("[PIR] edge=%u level=%u lat=%ums\r\n",
                           (unsigned)m.edges, (unsigned)m.level, (unsigned)lat);
            }
            else if (m.src == MSG_SRC_ENV)
            {
                g_state.env_msg_cnt++;
                if (m.level)
                {
                    EXP3_PRINT("[ENV] T=%d.%dC RH=%u%% lat=%ums\r\n",
                               (int)(m.temp_x10 / 10), (int)(m.temp_x10 % 10),
                               (unsigned)m.humi, (unsigned)lat);
                }
                else
                {
                    EXP3_PRINT("[ENV] N/A (dht11 read failed) lat=%ums\r\n",
                               (unsigned)lat);
                }
            }
        }
        if (batch > g_state.mq_batch_max)
        {
            g_state.mq_batch_max = batch;
        }

        {
            exp3_state_t s;

            rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
            s = g_state;
            rt_mutex_release(&s_state_mtx);

            EXP3_PRINT("[RPT] lux=%u relay=%s T=%d.%dC RH=%u%% CHIP=%d.%dC "
                       "servo=%u fan=%u%% pir=%u env=%u\r\n",
                       (unsigned)s.lux, s.relay_on ? "ON " : "OFF",
                       (int)(s.temp_x10 / 10), (int)(s.temp_x10 % 10),
                       (unsigned)s.humi,
                       (int)(s.chip_x10 / 10), (int)(s.chip_x10 % 10),
                       (unsigned)s.servo_angle, (unsigned)s.fan_duty,
                       (unsigned)s.pir_msg_cnt, (unsigned)s.env_msg_cnt);
        }
    }
}

/* ---------------- 初始化 ---------------- */
static void drivers_init(void)
{
#define INIT_ONE(fn) do { \
    rt_err_t _e = fn(); \
    EXP3_PRINT("[INIT] %-16s %s\r\n", #fn, (_e == RT_EOK) ? "OK" : "FAIL"); \
} while (0)

    /* 风扇必须尽早接管：规格书写明控制线断开时风扇全速旋转 */
    INIT_ONE(fan_init);
    INIT_ONE(relay_init);
    INIT_ONE(servo_init);
    INIT_ONE(hcsr501_init);
    INIT_ONE(ldr_init);
    INIT_ONE(dht11_init);
    INIT_ONE(chip_temp_init);
    INIT_ONE(irtrans_init);
#undef INIT_ONE
}

static rt_err_t ipc_init(void)//
{
    /* 打印锁最先就绪：之后所有 EXP3_PRINT 都依赖它 */
    if (rt_mutex_init(&s_print_mtx, "e3_prt", RT_IPC_FLAG_PRIO) != RT_EOK) return -RT_ERROR;//
    if (rt_event_init(&s_evt, "e3_evt", RT_IPC_FLAG_PRIO) != RT_EOK) return -RT_ERROR;
    if (rt_mq_init(&s_mq, "e3_mq", s_mq_pool, sizeof(exp3_msg_t),
                   sizeof(s_mq_pool), RT_IPC_FLAG_PRIO) != RT_EOK) return -RT_ERROR;
    if (rt_mb_init(&s_mb, "e3_mb", s_mb_pool,
                   EXP3_MB_DEPTH, RT_IPC_FLAG_PRIO) != RT_EOK) return -RT_ERROR;
    if (rt_mutex_init(&s_state_mtx, "e3_st", RT_IPC_FLAG_PRIO) != RT_EOK) return -RT_ERROR;
    if (rt_mutex_init(&s_ir_mtx, "e3_ir", RT_IPC_FLAG_PRIO) != RT_EOK) return -RT_ERROR;
    return RT_EOK;
}

#define CREATE_THREAD(name, entry, stack, prio) do { \
    rt_thread_t _t = rt_thread_create(name, entry, RT_NULL, stack, prio, 10); \
    if (_t != RT_NULL) { rt_thread_startup(_t); } \
    else { EXP3_PRINT("[INIT] thread %s FAIL\r\n", name); } \
} while (0)


/* ---------------- WiFi 模式切换通知（wifi_app.c 弱钩子的强实现） ----------------
 * 实验四固件里 exp3_core.c 与 wifi_app.c 同编，本强实现覆盖弱空实现：
 * WiFi 模式切换成功后置 EVT_WIFI_MODE，唤醒 relay_evt 重新下发 ADC 配置。
 * 只置位不塞数据，用 OR|CLEAR 取走，不干扰 display 等待的 PIR/ENV 位。 */
void wifi_mode_changed_notify(void)
{
    rt_event_send(&s_evt, EVT_WIFI_MODE);
}

/* ---------------- 对外入口（不含 main，供实验三/四共用） ---------------- */
rt_err_t exp3_core_start(void) {
    exp3_biz_reset(&g_state);
    g_report_period_ms = EXP3_REPORT_PERIOD_MS;

    /* 打印锁就绪后才能用 EXP3_PRINT；失败分支只能用裸 rt_kprintf */
    if (ipc_init() != RT_EOK)
    {
        rt_kprintf("[INIT] IPC init FAILED\r\n");
        return -RT_ERROR;
    }

    EXP3_PRINT("\r\n=== EXP3 IPC demo (2026-11-09) ===\r\n");
    EXP3_PRINT("5 threads | 5 IPC | relay %u/%u lux | ldr %ums env %ums rpt %ums\r\n",
               (unsigned)EXP3_RELAY_ON_LUX, (unsigned)EXP3_RELAY_OFF_LUX,
               (unsigned)EXP3_LDR_PERIOD_MS, (unsigned)EXP3_ENV_PERIOD_MS,
               (unsigned)EXP3_REPORT_PERIOD_MS);
    EXP3_PRINT("pins: PIR=%d DHT11=%d LDR=%d RELAY=%d SERVO=%d FAN=%d IR=%s\r\n",
               (int)HCSR501_PIN, (int)DHT11_PIN, (int)LDR_PIN, (int)RELAY_PIN,
               (int)SERVO_PIN, (int)FAN_PWM_PIN, IRTRANS_DEV_NAME);

    drivers_init();

#if EXP3_RELAY_BOOT_TEST
    /* 上电自检：翻转 3 次，用来定位"日志变了但继电器不响"到底卡在哪一层。
     *   听到 3 次"啪" 且 IN 灯随 ON/OFF 变化 -> 硬件通路正常，问题在运行逻辑
     *   完全没反应，IN 灯也不变              -> GPIO 没有输出（脚被占用/配置失败）
     *   IN 灯变但继电器不吸合                -> 模块供电、共地或驱动能力不足
     * 测完自动回到"断开"，不影响后续自动逻辑。 */
    EXP3_PRINT("[RELAY-TEST] boot self-test 3x, watch IN led and listen\r\n");
    {
        int i;
        for (i = 0; i < 3; i++)
        {
            relay_set(RT_TRUE);
            EXP3_PRINT("[RELAY-TEST] %d/3 ON  -> GPIO%d=%d\r\n",
                       i + 1, (int)RELAY_PIN, (int)RELAY_ACTIVE_LEVEL);
            rt_thread_mdelay(600);
            relay_set(RT_FALSE);
            EXP3_PRINT("[RELAY-TEST] %d/3 OFF -> GPIO%d=%d\r\n",
                       i + 1, (int)RELAY_PIN,
                       (int)(RELAY_ACTIVE_LEVEL ? 0 : 1));
            rt_thread_mdelay(600);
        }
    }
    EXP3_PRINT("[RELAY-TEST] boot self-test done, relay restored to OFF\r\n");
#endif

    CREATE_THREAD("pir_evt",  th_pir,     STACK_PIR,     PRIO_PIR);
    CREATE_THREAD("ctrl",     th_ctrl,    STACK_CTRL,    PRIO_CTRL);
    CREATE_THREAD("relay_evt",th_relay,   STACK_RELAY,   PRIO_RELAY);
    CREATE_THREAD("env_smp",  th_env,     STACK_ENV,     PRIO_ENV);
    CREATE_THREAD("display",  th_display, STACK_DISPLAY, PRIO_DISPLAY);

    EXP3_PRINT("[INIT] 5 threads started. msh: servo fan ir sensor flow bench pins report\r\n");
    return RT_EOK;
}
