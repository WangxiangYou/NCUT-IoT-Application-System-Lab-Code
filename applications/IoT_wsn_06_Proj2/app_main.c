/*****************************************************************************
 *  IoT_wsn_06_Proj2 —— 四线程重构版（社区经典 MQTT 模型）
 *
 *  与 IoT_wsn_06_Proj 的差异：把"一个 main 干所有事"拆成四条用户线程，
 *  并把 MQTT 发布改成非阻塞（mqtt_publish_nb），消除最坏 15 s 的 ACK 等待。
 *
 *  线程（优先级数值越小越高）：
 *    保连 MQTT  mqtt_thread   prio 8   —— 唯一调用 mqtt_client 的线程
 *    执行器     act_thread    prio 12  —— 收命令块、执行、回执块
 *    net_sta                  prio 16  —— 链路状态机（组件内，不动）
 *    业务       biz_thread    prio 18  —— 收采样、组 payload、投发布块
 *    采集       samp_thread   prio 22  —— DHT11/LDR/片温/PIR 同步采样
 *    ind_sta                  prio 24  —— 状态灯（组件内，不动）
 *
 *  IPC（全部由本文件持有，符合 run_ipc.h 的对象归属约定）：
 *    s_data_q   采集 -> 业务    消息队列，定长 sample_msg_t
 *    s_pub_mb   业务 -> 保连    邮箱，发布块指针
 *    s_cmd_mb   保连 -> 执行器  邮箱，命令块指针
 *    s_rsp_mb   执行器 -> 保连  邮箱，回执块指针
 *    s_blk_pool 统一工作块内存池（发布/命令/回执共用一种块）
 *
 *  所有权规则（Q1A/Q2A 确认）：
 *    块从池中取出 -> 经邮箱传指针 -> 接收方处理后把同一块发往下一站 ->
 *    保连线程最终归池。任何一站 send 失败由该站自己归池。
 *
 *  设计来源：最终设计文档.md 与 kb/experiments/exp6-thingspanel.md；
 *  本文件不新增公共接口，只调用 dev.h / run.h / svc_mqtt.h / run_ipc.h。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>
#include <msh.h>

#include "dev.h"
#include "run.h"
#include "svc_mqtt.h"
#include "run_ipc.h"
#include "ac_codes.h"
#include "indicator_status.h"

/* ====== 应用配置（沿用 Proj，不改任何协议常量） ====== */
#define APP_WIFI_SSID       "word_phone"
#define APP_WIFI_PASSWORD   "ygq20050228"

#define APP_MQTT_IP         0x0AD0A846u   /* 10.208.168.70 */
#define APP_MQTT_PORT       1883u
#define APP_MQTT_CLIENT_ID  "esp32c6_tp"
#define APP_MQTT_USERNAME   "tp-31e4d886-145e-438e-b142-82f9262b5fe7"
#define APP_MQTT_PASSWORD   "_6gQKsZUPb7ucz1FrLvFCqMVWk71rFH6buq8-iIng0A"
#define APP_MQTT_KEEPALIVE  30u

#define APP_DEVICE_NUMBER   "3cc98fba-c3ee-4f67-814b-0e93a875a39a"

#define APP_TELEMETRY_TOPIC "devices/telemetry"
#define APP_ATTR_PREFIX     "devices/attributes/"
#define APP_EVT_PREFIX      "devices/event/"
#define APP_CMD_SUB_TOPIC   "devices/command/" APP_DEVICE_NUMBER "/+"
#define APP_ATTR_SUB_TOPIC  "devices/attributes/set/" APP_DEVICE_NUMBER "/+"
#define APP_REPLY_PREFIX    "devices/command/response/"
#define APP_ATTR_REPLY_PREFIX "devices/attributes/set/response/"
#define APP_EVT_METHOD      "motionDetected"

#define APP_CMD_SERVO       "control_servo"
#define APP_CMD_RELAY       "control_relay"
#define APP_CMD_FAN         "control_fan"
#define APP_CMD_AC          "control_ac"
#define APP_P_SERVO_ANGLE   "angle"
#define APP_P_RELAY_STATE   "target_state"
#define APP_P_FAN_SPEED     "speed"
#define APP_P_AC_CODE       "code"

#define APP_AC_IDX_ON       0
#define APP_AC_IDX_OFF      1

#define APP_CHIP_TEMP_HOT_C 80
#define APP_CHIP_TEMP_COOL_C 70
#define APP_PROTECT_FAN_SPEED 70

#define APP_PUBLISH_PERIOD_MS   30000u
#define APP_NET_WAIT_MS         30000u
#define APP_EVT_MIN_INTERVAL_MS 60000u
#define APP_BACKOFF_MAX_MS      30000u
#define APP_IP_STALE_AFTER      3u
#define APP_EVT_QUEUE_LEN       8u

/* ====== 工作块与 IPC ====== */
#define WB_TOPIC_LEN   96u
#define WB_PAYLOAD_LEN 192u
#define WB_COUNT       6u

typedef struct
{
    char        topic[WB_TOPIC_LEN];
    char        payload[WB_PAYLOAD_LEN];
    char        method[24];     /* 命令名：回执必须回填，平台靠它把回执对上命令 */
    rt_int32_t  result;
} work_block_t;

/* valid 位掩码：读失败/无效的传感器不进 payload（与 Proj 的“缺键不补 0”一致） */
#define SM_LIGHT  0x01u
#define SM_DHT    0x02u
#define SM_CHIP   0x04u

typedef struct
{
    rt_uint8_t  kind;        /* 0=采样, 1=PIR 边沿 */
    rt_uint8_t  valid;       /* SM_* 位或 */
    rt_int32_t  light;
    rt_int32_t  temperature;
    rt_int32_t  humidity;
    rt_int32_t  chip_temp;
    rt_int32_t  pir_level;
} sample_msg_t;

/* 坑 70：静态 RAM 每批预算仅 256 B。工作块池/队列缓冲/邮件池全部从堆创建，
 * 静态区只留 5 个句柄（20 B）——这是 Probe A 能通过的前提，不要改回静态数组。 */
static rt_mp_t       s_pool = RT_NULL;
static rt_mq_t       s_data_q = RT_NULL;
static rt_mailbox_t  s_pub_mb = RT_NULL;
static rt_mailbox_t  s_cmd_mb = RT_NULL;
static rt_mailbox_t  s_rsp_mb = RT_NULL;

/* ====== 共享状态（单写者或加锁说明见后） ====== */
/* 跨线程共享标志：单写者 + 多读者，必须 volatile，否则读者可能一直看到旧值 */
static volatile rt_bool_t s_protect_on = RT_FALSE;   /* biz 写（片温），act 读（风扇让位） */
static volatile rt_bool_t s_mqtt_up_prev = RT_FALSE; /* mqtt_biz 写，biz（补传门控）读 */

/* 回执重发槽（保连线程独占）。gen-1 用阻塞 mqtt_publish，内部自带 5 次重试；
 * 非阻塞版必须自己补上重试，否则链路抖动时回执直接丢，平台判命令“未响应”。 */
static work_block_t *s_rsp_pending = RT_NULL;
static rt_uint32_t   s_rsp_pending_ms = 0u;
#define APP_REPLY_RETRY_MS 15000u

static rt_uint32_t s_pir_baseline;
static rt_int32_t  s_pir_last_level = -1;
static rt_uint32_t s_pir_last_evt_ms;

static char s_pend_attr[128];
static rt_bool_t s_pend_attr_valid = RT_FALSE;
static char s_pend_evt[APP_EVT_QUEUE_LEN][64];
static rt_uint8_t s_evt_head, s_evt_tail, s_evt_cnt;
static rt_uint32_t s_next_flush_ms;
static rt_uint32_t s_flush_backoff_ms;

static rt_uint32_t s_next_connect_ms;
static rt_uint32_t s_backoff_ms;
static rt_uint32_t s_connect_fails;
static rt_uint32_t s_last_pub_ms;

/* ====== 工具函数（沿用 Proj） ====== */
static void log_ip(const char *tag, rt_uint32_t ip)
{
    log_printf("[%s] %u.%u.%u.%u\r\n", tag,
               (unsigned)((ip >> 24) & 0xFFu), (unsigned)((ip >> 16) & 0xFFu),
               (unsigned)((ip >> 8) & 0xFFu), (unsigned)(ip & 0xFFu));
}

static void make_topic(char *buf, rt_size_t cap, const char *prefix)
{
    rt_snprintf(buf, cap, "%s%u", prefix, (unsigned)(run_ms() % 10000000u));
}

static void topic_msgid(const char *topic, char *out, rt_size_t cap)
{
    const char *p = topic;
    const char *last = topic;
    rt_size_t n;

    while (*p != '\0')
    {
        if (*p == '/') last = p + 1;
        p++;
    }
    n = rt_strlen(last);
    if (n >= cap) n = cap - 1u;
    rt_memcpy(out, last, n);
    out[n] = '\0';
}

static rt_err_t wait_link(rt_uint32_t timeout_ms)
{
    net_status_t st;
    rt_uint32_t t0 = run_ms();

    for (;;)
    {
        if ((net_status(&dev_sta, &st) == RT_EOK) && (st.state == NET_UP))
        {
            log_printf("[APP] STA up, ip ");
            log_ip("NET", st.ip);
            return RT_EOK;
        }
        if (run_elapsed(t0, timeout_ms) == RT_TRUE) return -RT_ETIMEOUT;
        run_delay_ms(500u);
    }
}

static rt_err_t app_mqtt_connect(void)
{
    rt_err_t ret;

    ret = mqtt_connect();
    if (ret == RT_EOK)
    {
        log_printf("[APP] MQTT connected (keepalive %u s)\r\n",
                   (unsigned)APP_MQTT_KEEPALIVE);
        return RT_EOK;
    }

    s_connect_fails++;
    if (s_connect_fails >= APP_IP_STALE_AFTER)
    {
        log_printf("[APP] WARNING: %u connect failures - check broker IP\r\n",
                   (unsigned)s_connect_fails);
        log_ip("broker", APP_MQTT_IP);
        s_connect_fails = 0u;
    }
    return ret;
}

static int rnd_i(float v)
{
    return (int)(v + 0.5f);
}

static void chip_protect_update(int temp_c)
{
    if ((s_protect_on == RT_FALSE) && (temp_c >= APP_CHIP_TEMP_HOT_C))
    {
        s_protect_on = RT_TRUE;
        log_printf("[APP] PROTECT ON: chip %d C -> fan %u%%\r\n",
                   temp_c, (unsigned)APP_PROTECT_FAN_SPEED);
        (void)actuator_set(&dev_fan, APP_PROTECT_FAN_SPEED);
    }
    else if ((s_protect_on == RT_TRUE) && (temp_c <= APP_CHIP_TEMP_COOL_C))
    {
        s_protect_on = RT_FALSE;
        log_printf("[APP] PROTECT OFF: chip %d C -> fan 0\r\n", temp_c);
        (void)actuator_set(&dev_fan, 0);
    }
}

/* ====== 块池辅助 ====== */
static work_block_t *blk_alloc(void)
{
    return (work_block_t *)rt_mp_alloc(s_pool, IPC_NO_WAIT);
}

static void blk_free(work_block_t *b)
{
    if (b != RT_NULL) rt_mp_free(b);
}

/* ====== 采集线程 ====== */
#define SAMP_TICK_MS       200u
#define SAMP_ENV_EVERY     (APP_PUBLISH_PERIOD_MS / SAMP_TICK_MS)   /* 150 拍 = 30 s */

static void samp_thread_entry(void *arg)
{
    rt_uint32_t env_cnt = 0u;      /* 0 表示本轮采环境量 */

    (void)arg;
    for (;;)
    {
        sample_msg_t m;
        sensor_sample_t s;
        int level;

        /* 环境量按上报周期取（30 s 一轮）；PIR 必须按 SAMP_TICK_MS 轮询——
         * 跟着 30 s 周期走的话"触发后立即上报"不成立，边沿还会被整周期漏掉。 */
        if (env_cnt == 0u)
        {
            rt_memset(&m, 0, sizeof(m));
            m.kind = 0u;

            if ((sensor_read(&dev_ldr, &s) == RT_EOK) && (s.valid != 0u))
            {
                m.light = rnd_i(s.value);
                m.valid |= SM_LIGHT;
            }
            else
            {
                log_printf("[APP] ldr skip (read fail or saturated)\r\n");
            }

            if ((sensor_read(&dev_dht11, &s) == RT_EOK) && (s.valid != 0u))
            {
                m.temperature = rnd_i(s.value);
                m.humidity = rnd_i(s.aux);
                m.valid |= SM_DHT;
            }
            else
            {
                log_printf("[APP] dht11 skip (read fail or no ACK)\r\n");
            }

            if ((sensor_read(&dev_chip_temp, &s) == RT_EOK) && (s.valid != 0u))
            {
                m.chip_temp = rnd_i(s.value);
                m.valid |= SM_CHIP;
                chip_protect_update(m.chip_temp);
            }

            if (m.valid != 0u)
            {
                if (rt_mq_send(s_data_q, &m, sizeof(m)) != RT_EOK)
                {
                    log_printf("[APP] sample dropped: data queue full\r\n");
                }
            }
        }
        env_cnt = (env_cnt + 1u) % SAMP_ENV_EVERY;

        /* PIR 边沿检测（双边沿 + 60 s 去重），作为另一类消息投递 */
        level = -1;
        if (sensor_read(&dev_pir, &s) == RT_EOK)
        {
            if (s.raw != s_pir_baseline)
            {
                s_pir_baseline = s.raw;
                {
                    int now = (s.value != 0.0f) ? 1 : 0;
                    if ((now != s_pir_last_level) &&
                        ((s_pir_last_evt_ms == 0u) ||
                         (run_elapsed(s_pir_last_evt_ms,
                                      APP_EVT_MIN_INTERVAL_MS) == RT_TRUE)))
                    {
                        s_pir_last_level = now;
                        s_pir_last_evt_ms = run_ms();
                        level = now;
                    }
                }
            }
        }
        if (level >= 0)
        {
            sample_msg_t ev;
            rt_memset(&ev, 0, sizeof(ev));
            ev.kind = 1u;
            ev.pir_level = level;
            log_printf("[APP] PIR edge -> %s\r\n",
                       (level != 0) ? "SOMEONE" : "CLEAR");
            if (rt_mq_send(s_data_q, &ev, sizeof(ev)) != RT_EOK)
            {
                log_printf("[APP] PIR event dropped: data queue full\r\n");
            }
        }

        run_delay_ms(SAMP_TICK_MS);
    }
}

/* ====== 缓存辅助（业务线程独占） ====== */
static void cache_attr(const char *payload)
{
    rt_size_t n = rt_strlen(payload);
    if (n >= sizeof(s_pend_attr)) n = sizeof(s_pend_attr) - 1u;
    rt_memcpy(s_pend_attr, payload, n);
    s_pend_attr[n] = '\0';
    s_pend_attr_valid = RT_TRUE;
}

static void cache_event(const char *payload)
{
    if (s_evt_cnt >= APP_EVT_QUEUE_LEN)
    {
        s_evt_head = (rt_uint8_t)((s_evt_head + 1u) % APP_EVT_QUEUE_LEN);
        s_evt_cnt--;
    }
    {
        rt_uint8_t idx = (rt_uint8_t)((s_evt_head + s_evt_cnt) % APP_EVT_QUEUE_LEN);
        rt_size_t n = rt_strlen(payload);
        if (n >= 64u) n = 63u;
        rt_memcpy(s_pend_evt[idx], payload, n);
        s_pend_evt[idx][n] = '\0';
        s_evt_cnt++;
    }
}

/* 业务线程：把一条块投给保连线程；发送失败由本线程归池 */
static rt_err_t post_pub(work_block_t *b)
{
    rt_err_t ret = rt_mb_send(s_pub_mb, (rt_ubase_t)b);
    if (ret != RT_EOK) blk_free(b);
    return ret;
}

static void flush_pending(void)
{
    work_block_t *b;
    char tbuf[48];

    if ((s_mqtt_up_prev != RT_TRUE) ||
        (run_elapsed(s_next_flush_ms, 0u) != RT_TRUE))
    {
        return;
    }

    if (s_pend_attr_valid == RT_TRUE)
    {
        b = blk_alloc();
        if (b != RT_NULL)
        {
            /* 主题必须是 devices/attributes/<msgid>，不能写死 "cache"：
             * 平台按主题后缀区分报文，"cache" 会被当成固定 msgid。 */
            make_topic(tbuf, sizeof(tbuf), APP_ATTR_PREFIX);
            rt_snprintf(b->topic, sizeof(b->topic), "%s", tbuf);
            rt_snprintf(b->payload, sizeof(b->payload), "%s", s_pend_attr);
            if (post_pub(b) == RT_EOK)
            {
                s_pend_attr_valid = RT_FALSE;
                /* 用局部 tbuf 打印：b 的所有权已经交给保连线程，不能再读 b->topic */
                log_printf("[APP] cache flush attr via %s\r\n", tbuf);
            }
        }
    }

    while (s_evt_cnt > 0u)
    {
        b = blk_alloc();
        if (b == RT_NULL)
        {
            break;
        }
        make_topic(tbuf, sizeof(tbuf), APP_EVT_PREFIX);
        rt_snprintf(b->topic, sizeof(b->topic), "%s", tbuf);
        rt_snprintf(b->payload, sizeof(b->payload), "%s", s_pend_evt[s_evt_head]);
        if (post_pub(b) != RT_EOK)
        {
            break;      /* 发送失败：事件留在队列里，下一轮再补，不丢 */
        }
        s_evt_head = (rt_uint8_t)((s_evt_head + 1u) % APP_EVT_QUEUE_LEN);
        s_evt_cnt--;
        log_printf("[APP] cache flush event via %s (%u left)\r\n",
                   tbuf, (unsigned)s_evt_cnt);
    }

    s_next_flush_ms = run_ms() + s_flush_backoff_ms;
    s_flush_backoff_ms = (s_flush_backoff_ms == 0u) ? 15000u :
                         (s_flush_backoff_ms < 60000u) ? s_flush_backoff_ms * 2u : 60000u;
}

/* ====== 业务线程 ====== */
static void biz_thread_entry(void *arg)
{
    sample_msg_t m;
    rt_ssize_t   bytes = 0;

    (void)arg;
    s_next_flush_ms = run_ms();
    s_flush_backoff_ms = 15000u;

    for (;;)
    {
        /* 坑 28：rt_mq_recv 返回收到的字节数(rt_ssize_t)，不是 RT_EOK */
        bytes = rt_mq_recv(s_data_q, &m, sizeof(m), 20);
        if (bytes > 0)
        {
            work_block_t *b;
            char topic[48];

            if (m.kind == 0u)
            {
                char body[176];
                rt_size_t w = 0u;
                int n;

                body[0] = '\0';
                if ((m.valid & SM_LIGHT) != 0u)
                {
                    n = rt_snprintf(body + w, sizeof(body) - w,
                                    "\"visible_light\":%d", (int)m.light);
                    if (n > 0) w += (rt_size_t)n;
                }
                if ((m.valid & SM_DHT) != 0u)
                {
                    n = rt_snprintf(body + w, sizeof(body) - w,
                                    "%s\"temperature\":%d,\"humidity\":%d",
                                    (w > 0u) ? "," : "",
                                    (int)m.temperature, (int)m.humidity);
                    if (n > 0) w += (rt_size_t)n;
                }
                if ((m.valid & SM_CHIP) != 0u)
                {
                    n = rt_snprintf(body + w, sizeof(body) - w,
                                    "%s\"chip_temp\":%d",
                                    (w > 0u) ? "," : "", (int)m.chip_temp);
                    if (n > 0) w += (rt_size_t)n;
                }
                if (w == 0u)
                {
                    run_delay_ms(20u);
                    continue;
                }
                b = blk_alloc();
                if (b == RT_NULL)
                {
                    cache_attr(body);
                    run_delay_ms(20u);
                    continue;
                }
                rt_snprintf(b->payload, sizeof(b->payload), "{%s}", body);
                rt_snprintf(b->topic, sizeof(b->topic), "%s", APP_TELEMETRY_TOPIC);
                post_pub(b);

                b = blk_alloc();
                if (b != RT_NULL)
                {
                    rt_snprintf(b->payload, sizeof(b->payload), "{%s}", body);
                    make_topic(topic, sizeof(topic), APP_ATTR_PREFIX);
                    rt_snprintf(b->topic, sizeof(b->topic), "%s", topic);
                    post_pub(b);
                }
                log_printf("[APP] telemetry + attribute queued: {%s}\r\n", body);
            }
            else
            {
                b = blk_alloc();
                if (b != RT_NULL)
                {
                    rt_snprintf(b->payload, sizeof(b->payload),
                                "{\"method\":\"%s\",\"params\":{\"pir\":%d}}",
                                APP_EVT_METHOD, (int)m.pir_level);
                    make_topic(topic, sizeof(topic), APP_EVT_PREFIX);
                    rt_snprintf(b->topic, sizeof(b->topic), "%s", topic);
                    post_pub(b);
                }
            }
        }
        else
        {
            flush_pending();
        }
        run_delay_ms(5u);
    }
}

/* ====== JSON 解析小工具（执行器线程用） ====== */
static const char *json_value(const char *js, const char *key)
{
    static char buf[48];
    const char *p;

    if ((js == RT_NULL) || (key == RT_NULL)) return RT_NULL;
    p = strstr(js, key);
    if (p == RT_NULL) return RT_NULL;
    p = strchr(p, ':');
    if (p == RT_NULL) return RT_NULL;
    p++;
    while ((*p == ' ') || (*p == '\t')) p++;
    {
        rt_size_t i = 0u;
        while ((*p != '\0') && (*p != ',') && (*p != '}') &&
               (*p != ' ') && (i < sizeof(buf) - 1u))
        {
            if (*p == '"') { p++; continue; }
            buf[i++] = *p++;
        }
        buf[i] = '\0';
    }
    return (buf[0] != '\0') ? buf : RT_NULL;
}

static rt_bool_t json_int(const char *js, const char *key, rt_int32_t *out)
{
    const char *v = json_value(js, key);
    if (v == RT_NULL) return RT_FALSE;
    *out = (rt_int32_t)atoi(v);
    return RT_TRUE;
}

static rt_bool_t json_bool(const char *js, const char *key, rt_int32_t *out)
{
    const char *v = json_value(js, key);
    if (v == RT_NULL) return RT_FALSE;
    *out = (rt_strncmp(v, "true", 4u) == 0) ? 1 : 0;
    return RT_TRUE;
}

/* ====== 执行器线程 ====== */
static void act_thread_entry(void *arg)
{
    rt_ubase_t raw;

    (void)arg;
    for (;;)
    {
        if (rt_mb_recv(s_cmd_mb, &raw, RT_WAITING_FOREVER) != RT_EOK)
        {
            continue;
        }
        {
            work_block_t *b = (work_block_t *)raw;
            char msgid[16];
            char method[24];
            const char *v;
            rt_int32_t val = 0, cur = 0;
            rt_err_t ret = -RT_EINVAL;
            rt_bool_t need_reply = RT_FALSE;

            topic_msgid(b->topic, msgid, sizeof(msgid));
            v = json_value(b->payload, "method");
            if (v != RT_NULL)
            {
                rt_size_t n = rt_strlen(v);
                if (n >= sizeof(method)) n = sizeof(method) - 1u;
                rt_memcpy(method, v, n);
                method[n] = '\0';
            }
            else
            {
                method[0] = '\0';
            }

            if (rt_strcmp(method, APP_CMD_SERVO) == 0)
            {
                if (json_int(b->payload, APP_P_SERVO_ANGLE, &val) == RT_TRUE)
                {
                    ret = actuator_set(&dev_servo, val);
                    (void)actuator_get(&dev_servo, &cur);
                    log_printf("[CMD] servo angle=%d -> %s (now=%d)\r\n",
                               (int)val, (ret == RT_EOK) ? "OK" : "FAIL", (int)cur);
                    need_reply = RT_TRUE;
                }
            }
            else if (rt_strcmp(method, APP_CMD_RELAY) == 0)
            {
                if (json_bool(b->payload, APP_P_RELAY_STATE, &val) == RT_TRUE)
                {
                    ret = actuator_set(&dev_relay, val);
                    (void)actuator_get(&dev_relay, &cur);
                    log_printf("[CMD] relay state=%d -> %s (now=%d)\r\n",
                               (int)val, (ret == RT_EOK) ? "OK" : "FAIL", (int)cur);
                    need_reply = RT_TRUE;
                }
            }
            else if (rt_strcmp(method, APP_CMD_FAN) == 0)
            {
                if (json_int(b->payload, APP_P_FAN_SPEED, &val) == RT_TRUE)
                {
                    if (s_protect_on == RT_TRUE)
                    {
                        log_printf("[CMD] fan speed=%d REJECTED (thermal protect)\r\n",
                                   (int)val);
                    }
                    else
                    {
                        ret = actuator_set(&dev_fan, val);
                        (void)actuator_get(&dev_fan, &cur);
                        log_printf("[CMD] fan speed=%d -> %s (now=%d)\r\n",
                                   (int)val, (ret == RT_EOK) ? "OK" : "FAIL", (int)cur);
                    }
                    need_reply = RT_TRUE;
                }
            }
            else if (rt_strcmp(method, APP_CMD_AC) == 0)
            {
                if ((json_int(b->payload, APP_P_AC_CODE, &val) != RT_TRUE) &&
                    (json_int(b->payload, "mode", &val) != RT_TRUE))
                {
                    log_printf("[CMD] ac: missing code/mode\r\n");
                }
                else if ((val < 0) || (val >= AC_CODE_COUNT))
                {
                    log_printf("[CMD] ac: code %d out of range 0..%d\r\n",
                               (int)val, AC_CODE_COUNT - 1);
                }
                else
                {
                    ret = actuator_write(&dev_ir, s_ac_codes[val].data, AC_CODE_LEN);
                    log_printf("[CMD] ac code=%d -> %s\r\n", (int)val,
                               (ret == RT_EOK) ? "sent" : "FAIL");
                    need_reply = RT_TRUE;
                }
            }
            else
            {
                log_printf("[CMD] unknown method: %s\r\n", method);
            }

            if (need_reply == RT_TRUE)
            {
                b->result = (ret == RT_EOK) ? 0 : 1;
                rt_snprintf(b->method, sizeof(b->method), "%s", method);
                if (rt_mb_send(s_rsp_mb, (rt_ubase_t)b) != RT_EOK)
                {
                    log_printf("[CMD] reply mailbox full, drop result\r\n");
                    blk_free(b);
                }
            }
            else
            {
                blk_free(b);
            }
        }
    }
}

/* ====== 下行回调（mqtt_poll 上下文，只拷块不执行） ====== */
static void on_downlink(const char *topic, const char *payload)
{
    work_block_t *b;
    rt_size_t n;

    if ((topic == RT_NULL) || (payload == RT_NULL)) return;
    if ((rt_strncmp(topic, "devices/command/", 16u) != 0) &&
        (rt_strncmp(topic, "devices/attributes/set/", 23u) != 0))
    {
        return;
    }

    b = blk_alloc();
    if (b == RT_NULL)
    {
        log_printf("[DOWN] block pool full, command dropped\r\n");
        return;
    }
    n = rt_strlen(topic);
    if (n >= sizeof(b->topic)) n = sizeof(b->topic) - 1u;
    rt_memcpy(b->topic, topic, n);
    b->topic[n] = '\0';

    n = rt_strlen(payload);
    if (n >= sizeof(b->payload)) n = sizeof(b->payload) - 1u;
    rt_memcpy(b->payload, payload, n);
    b->payload[n] = '\0';

    if (rt_mb_send(s_cmd_mb, (rt_ubase_t)b) != RT_EOK)
    {
        log_printf("[DOWN] command mailbox full, dropped\r\n");
        blk_free(b);
    }
}

/* ====== 回执发送（带重试，保连线程上下文） ======
 * payload 必须带 method —— 平台用 method + msgid 把回执对上命令；
 * gen-1 的格式是 {"result":0,"message":"success","method":"control_relay"}，
 * 这里少了 method 会导致命令在平台上一直显示“未执行”。 */
static rt_bool_t reply_try_flush(void)
{
    char msgid[16];
    char topic[80];
    char payload[128];

    if (s_rsp_pending == RT_NULL)
    {
        return RT_TRUE;
    }

    topic_msgid(s_rsp_pending->topic, msgid, sizeof(msgid));
    rt_snprintf(topic, sizeof(topic), "%s%s", APP_REPLY_PREFIX, msgid);
    rt_snprintf(payload, sizeof(payload),
                "{\"result\":%d,\"message\":\"%s\",\"method\":\"%s\"}",
                (int)s_rsp_pending->result,
                (s_rsp_pending->result == 0) ? "success" : "fail",
                s_rsp_pending->method);

    if (mqtt_publish_nb(topic, payload) == RT_EOK)
    {
        log_printf("[CMD] reply OK: %s %s\r\n", msgid, s_rsp_pending->method);
        blk_free(s_rsp_pending);
        s_rsp_pending = RT_NULL;
        return RT_TRUE;
    }

    /* 发不出去就一直留在 pending 里，直到超时；期间执行新的命令不受影响 */
    if (run_elapsed(s_rsp_pending_ms, APP_REPLY_RETRY_MS) == RT_TRUE)
    {
        log_printf("[CMD] reply DROP: %s %s (link down)\r\n",
                   msgid, s_rsp_pending->method);
        blk_free(s_rsp_pending);
        s_rsp_pending = RT_NULL;
        return RT_TRUE;
    }
    return RT_FALSE;
}

/* ====== 保连 MQTT 线程（唯一调用 mqtt_client） ====== */
static void mqtt_thread_entry(void *arg)
{
    rt_ubase_t raw;

    (void)arg;
    for (;;)
    {
        net_status_t st;
        rt_bool_t net_ok;
        rt_err_t ie;

        /* 1. 链路一致性：网络掉了就作废 MQTT 会话（坑 62） */
        if ((mqtt_is_up() == RT_TRUE) &&
            ((net_status(&dev_sta, &st) != RT_EOK) || (st.state != NET_UP)))
        {
            mqtt_mark_down();
        }

        /* 2. 重连（指数退避，与 Proj 一致） */
        if (mqtt_is_up() != RT_TRUE)
        {
            net_ok = ((net_status(&dev_sta, &st) == RT_EOK) && (st.state == NET_UP))
                     ? RT_TRUE : RT_FALSE;
            if ((net_ok == RT_TRUE) &&
                ((rt_int32_t)(run_ms() - s_next_connect_ms) >= 0))
            {
                ie = app_mqtt_connect();
                if (ie != RT_EOK)
                {
                    s_backoff_ms = (s_backoff_ms == 0u) ? 1000u :
                                   (s_backoff_ms < APP_BACKOFF_MAX_MS) ? s_backoff_ms * 2u
                                                                       : APP_BACKOFF_MAX_MS;
                    s_next_connect_ms = run_ms() + s_backoff_ms;
                }
                else
                {
                    s_backoff_ms = 0u;
                    s_next_connect_ms = run_ms();
                }
            }
        }

        /* 3. mqtt_poll：ACK / 下行取回 / PINGREQ / 掉线判定，非阻塞 */
        (void)mqtt_poll();

        /* 4. 非阻塞发布：取发布块 -> 发一帧 -> 立即归池 */
        if (rt_mb_recv(s_pub_mb, &raw, RT_WAITING_NO) == RT_EOK)
        {
            work_block_t *b = (work_block_t *)raw;
            if (mqtt_publish_nb(b->topic, b->payload) == RT_EOK)
            {
                log_printf("[MQTT] nb publish: %s\r\n", b->topic);
            }
            else
            {
                log_printf("[MQTT] nb publish FAIL: %s\r\n", b->topic);
            }
            blk_free(b);   /* fire-and-forget，不等 ACK */
        }
        /* 4b. 回执：与发布解耦，发布邮箱里有块也照样推进回执，
         *     否则组包忙时回执会被饿住；失败进 pending 重试 */
        if ((s_rsp_pending == RT_NULL) &&
            (rt_mb_recv(s_rsp_mb, &raw, RT_WAITING_NO) == RT_EOK))
        {
            s_rsp_pending = (work_block_t *)raw;
            s_rsp_pending_ms = run_ms();
        }
        (void)reply_try_flush();

        /* 5. 状态翻转通知（只在翻转时 post，避免每 20 ms 刷事件集） */
        {
            rt_bool_t up_now = (mqtt_is_up() == RT_TRUE) ? RT_TRUE : RT_FALSE;
            if (up_now != s_mqtt_up_prev)
            {
                s_mqtt_up_prev = up_now;
                indicator_status_notify();
                log_printf("[APP] MQTT link -> %s\r\n", (up_now) ? "UP" : "DOWN");
            }
        }
        (void)s_last_pub_ms;

        run_delay_ms(20u);
    }
}

/* ====== 静态线程配置（栈上 const，task_start 只拷贝不存指针） ====== */
static void start_threads(void)
{
    /* 坑 70：task_start 把 cfg 拷进槽表、不保存指针，配置放栈上不占静态 RAM */
    const task_cfg_t c_mqtt = { "mqtt_biz", mqtt_thread_entry, RT_NULL, 8u,  2048u, 5u };
    const task_cfg_t c_act  = { "act",      act_thread_entry,  RT_NULL, 12u, 1024u, 5u };
    const task_cfg_t c_biz  = { "biz",      biz_thread_entry,  RT_NULL, 18u, 2048u, 5u };
    const task_cfg_t c_samp = { "samp",     samp_thread_entry, RT_NULL, 22u, 2048u, 5u };

    (void)task_start(&c_mqtt);
    (void)task_start(&c_act);
    (void)task_start(&c_biz);
    (void)task_start(&c_samp);
}

/* ====== 入口：只做初始化与启动 ====== */
int main(void)
{
    log_printf("\r\n[APP] IoT_wsn_06_Proj2: 4-thread MQTT architecture\r\n");
    log_printf("[APP] device_number=%s\r\n", APP_DEVICE_NUMBER);

    if (net_init(&dev_sta) != RT_EOK) return -1;
    if (net_open(&dev_sta, APP_WIFI_SSID, APP_WIFI_PASSWORD) != RT_EOK) return -1;
    (void)wait_link(APP_NET_WAIT_MS);

    {
        rt_err_t le = sensor_init(&dev_ldr);
        rt_err_t pe = sensor_init(&dev_pir);
        rt_err_t de = sensor_init(&dev_dht11);
        rt_err_t ce = sensor_init(&dev_chip_temp);
        rt_err_t se = actuator_init(&dev_servo);
        rt_err_t re = actuator_init(&dev_relay);
        rt_err_t fe = actuator_init(&dev_fan);
        rt_err_t ie = actuator_init(&dev_ir);
        log_printf("[APP] sensors: ldr=%s pir=%s dht11=%s chip=%s | "
                   "act: servo=%s relay=%s fan=%s ir=%s\r\n",
                   (le == RT_EOK) ? "OK" : "FAIL", (pe == RT_EOK) ? "OK" : "FAIL",
                   (de == RT_EOK) ? "OK" : "FAIL", (ce == RT_EOK) ? "OK" : "FAIL",
                   (se == RT_EOK) ? "OK" : "FAIL", (re == RT_EOK) ? "OK" : "FAIL",
                   (fe == RT_EOK) ? "OK" : "FAIL", (ie == RT_EOK) ? "OK" : "FAIL");

        /* 读一次 PIR 建立基线，避免上电第一个边沿误报 */
        {
            sensor_sample_t pir_s;
            if (sensor_read(&dev_pir, &pir_s) == RT_EOK)
            {
                s_pir_baseline = pir_s.raw;
                s_pir_last_level = (pir_s.value != 0.0f) ? 1 : 0;
            }
        }
    }

    {
        static const mqtt_cfg_t cfg =
        {
            APP_MQTT_IP, APP_MQTT_PORT, APP_MQTT_CLIENT_ID,
            APP_MQTT_USERNAME, APP_MQTT_PASSWORD, APP_MQTT_KEEPALIVE
        };
        if (mqtt_init(&cfg) != RT_EOK)
        {
            return -1;
        }
    }
    (void)mqtt_set_subscribe_topics(APP_CMD_SUB_TOPIC, APP_ATTR_SUB_TOPIC);
    (void)mqtt_set_downlink_cb(on_downlink);
    (void)app_mqtt_connect();

    /* IPC 全部从堆创建：静态 RAM 只留 5 个句柄，Probe A 才能过 256 B 预算 */
    /* 注意参数顺序是 (name, block_count, block_size)。写反会创建 292 个 6 字节块，
     * 每块写入 292 字节结构 → 踩烂相邻堆内存，表现为 topic 被截断 + Load access fault。 */
    s_pool = rt_mp_create("wb_pool", WB_COUNT, sizeof(work_block_t));
    s_data_q = rt_mq_create("data_q", sizeof(sample_msg_t), 8u, RT_IPC_FLAG_FIFO);
    s_pub_mb = rt_mb_create("pub_mb", 4u, RT_IPC_FLAG_FIFO);
    s_cmd_mb = rt_mb_create("cmd_mb", 2u, RT_IPC_FLAG_FIFO);
    s_rsp_mb = rt_mb_create("rsp_mb", 2u, RT_IPC_FLAG_FIFO);
    if ((s_pool == RT_NULL) || (s_data_q == RT_NULL) ||
        (s_pub_mb == RT_NULL) || (s_cmd_mb == RT_NULL) || (s_rsp_mb == RT_NULL))
    {
        log_printf("[APP] FATAL: IPC create failed (heap low)\r\n");
        return -1;
    }

    (void)indicator_status_start();
    s_mqtt_up_prev = (mqtt_is_up() == RT_TRUE) ? RT_TRUE : RT_FALSE;
    s_last_pub_ms = run_ms();

    start_threads();
    log_printf("[APP] 4 threads started: mqtt/act/biz/samp\r\n");
    return 0;   /* main 只做启动，之后由内核退出 */
}
