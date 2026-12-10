/*****************************************************************************
 *  实验五 · ThingsPanel MQTT 上云（应用层）
 *
 *  与 IoT_wsn_05（ThingsCloud）共用同一套公共组件，仅应用层按 ThingsPanel
 *  的主题规范组织报文：
 *    上行属性 → devices/telemetry 与 devices/attributes/{message_id}（双发）
 *    上行事件 → devices/event/{message_id}
 *    命令订阅 → devices/command/<device_number>/+
 *    命令回执 → devices/command/response/{message_id}
 *
 *  message_id 取 run_ms() 后 7 位（官方文档建议：毫秒时间戳后七位，短期唯一）。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>
#include <msh.h>

#include "dev.h"
#include "run.h"
#include "svc_mqtt.h"
#include "ac_codes.h"

/* ====== 本固件的配置（应用级事实，不属于任何组件） ====== */
#define APP_WIFI_SSID       "word_phone"
#define APP_WIFI_PASSWORD   "ygq20050228"

/* ThingsPanel：mqtt://<电脑地址>:1883（电脑连手机热点后的地址，与板子同网段）
 * 当前值 0x0AD0A851 = 10.208.168.81（大端：10<<24 | 208<<16 | 168<<8 | 81）
 * 私网地址由热点 DHCP 分配，电脑重连后可能变化，改这一行即可。 */
#define APP_MQTT_IP         0x0AD0A851
#define APP_MQTT_PORT       1883u
#define APP_MQTT_CLIENT_ID  "esp32c6_tp"
#define APP_MQTT_USERNAME   "tp-31e4d886-145e-438e-b142-82f9262b5fe7"
#define APP_MQTT_PASSWORD   "_6gQKsZUPb7ucz1FrLvFCqMVWk71rFH6buq8-iIng0A"
#define APP_MQTT_KEEPALIVE  60u

/* 设备编号（ThingsPanel 订阅主题的一部分）。
 * 必须与平台「设备详情 → 设备编号」逐字一致：平台 ACL 按凭证所属设备授权，
 * 主题里的编号不是自己那台，broker 对订阅直接回 SUBACK rc=0x80。
 * 2026-11-24 重新创建设备后更新为新编号；旧值 7e184d88-... 属旧设备，
 * 换凭证但没换这个值时表现为"能上报、订阅全被拒"。 */
#define APP_DEVICE_NUMBER   "3cc98fba-c3ee-4f67-814b-0e93a875a39a"

/* 上行主题前缀（message_id 在运行时拼接） */
#define APP_TELEMETRY_TOPIC "devices/telemetry"
#define APP_ATTR_PREFIX     "devices/attributes/"
#define APP_EVT_PREFIX      "devices/event/"

/* 下行订阅与回执主题 */
#define APP_CMD_SUB_TOPIC   "devices/command/" APP_DEVICE_NUMBER "/+"
#define APP_ATTR_SUB_TOPIC  "devices/attributes/set/" APP_DEVICE_NUMBER "/+"
#define APP_REPLY_PREFIX    "devices/command/response/"
#define APP_ATTR_REPLY_PREFIX "devices/attributes/set/response/"

#define APP_EVT_METHOD      "motionDetected"

/* ---- 命令下发（与平台设备类型的命令定义逐字一致，英文 key） ---- */
#define APP_CMD_SERVO       "control_servo"
#define APP_CMD_RELAY       "control_relay"
#define APP_CMD_FAN         "control_fan"
#define APP_CMD_AC          "control_ac"

#define APP_P_SERVO_ANGLE   "angle"
#define APP_P_RELAY_STATE   "target_state"
#define APP_P_FAN_SPEED     "speed"
#define APP_P_AC_CODE       "code"

/* ---- 温湿度联动空调（阈值 + 迟滞） ---- */
#define APP_AC_ON_C         29
#define APP_AC_OFF_C        24
#define APP_AC_IDX_ON       0
#define APP_AC_IDX_OFF      1

/* 上报周期：本地平台不限量，保持 60 s 与 ThingsCloud 版一致便于对照 */
#define APP_PUBLISH_PERIOD_MS   60000u
#define APP_NET_WAIT_MS         30000u
#define APP_IP_STALE_AFTER      3u
#define APP_EVT_MIN_INTERVAL_MS 60000u
#define APP_BACKOFF_MAX_MS      30000u

/* ---- 断线补传缓存（与 ThingsCloud 版一致） ---- */
#define APP_EVT_QUEUE_LEN      8u
#define APP_CACHE_MAX_AGE_MS   (24u * 3600u * 1000u)
#define APP_FLUSH_INTERVAL_MS  5000u
#define APP_FLUSH_RETRY        2u
#define APP_FLUSH_ACK_WAIT_MS  1000u
#define APP_FLUSH_BACKOFF_MIN_MS 15000u
#define APP_FLUSH_BACKOFF_MAX_MS 60000u

static rt_uint32_t s_last_pub_ms;
static rt_uint32_t s_next_connect_ms;
static rt_uint32_t s_backoff_ms;
static rt_uint32_t s_connect_fails;
static rt_uint32_t s_pir_baseline;
static int         s_pir_last_level = -1;
static rt_uint32_t s_pir_last_evt_ms;

/* ThingsPanel 主题最长 66 B（订阅），命令 topic 缓存给 96 B */
static char               s_cmd_topic[96];
static char               s_cmd_payload[192];
static volatile rt_bool_t s_cmd_pending = RT_FALSE;

static char        s_pend_attr[128];
static rt_bool_t   s_pend_attr_valid = RT_FALSE;
static rt_uint32_t s_pend_attr_ms;
static char        s_pend_evt[APP_EVT_QUEUE_LEN][64];
static rt_uint8_t  s_evt_head;
static rt_uint8_t  s_evt_tail;
static rt_uint8_t  s_evt_cnt;
static rt_uint32_t s_evt_oldest_ms;
static rt_uint32_t s_cache_drop;
static rt_uint32_t s_next_flush_ms;
static rt_uint32_t s_flush_backoff_ms;

static rt_bool_t s_ac_auto_on = RT_FALSE;

/* ---------------- 工具 ---------------- */
static void log_ip(const char *tag, rt_uint32_t ip)
{
    log_printf("[APP] %s %u.%u.%u.%u\r\n", tag,
               (unsigned)((ip >> 24) & 0xFF), (unsigned)((ip >> 16) & 0xFF),
               (unsigned)((ip >> 8) & 0xFF),  (unsigned)(ip & 0xFF));
}

/* 生成含 message_id 的上行主题：prefix + run_ms() 后 7 位 */
static void make_topic(char *buf, rt_size_t cap, const char *prefix)
{
    rt_snprintf(buf, cap, "%s%u", prefix, (unsigned)(run_ms() % 10000000u));
}

/* 从收到的 topic 提取最后一段作为 message_id（命令回执要用） */
static void topic_msgid(const char *topic, char *out, rt_size_t cap)
{
    const char *slash = strrchr(topic, '/');

    rt_strncpy(out, (slash != RT_NULL) ? (slash + 1) : "0", cap - 1u);
    out[cap - 1u] = '\0';
}

static rt_bool_t wait_link(rt_uint32_t timeout_ms)
{
    rt_uint32_t t0 = run_ms();

    while (run_elapsed(t0, timeout_ms) != RT_TRUE)
    {
        net_status_t st;

        if ((net_status(&dev_sta, &st) == RT_EOK) && (st.state == NET_UP))
        {
            log_ip("STA up, ip", st.ip);
            return RT_TRUE;
        }
        run_delay_ms(500u);
    }

    log_printf("[APP] WARNING: link not up within %u ms\r\n", (unsigned)timeout_ms);
    return RT_FALSE;
}

/* ---------------- MQTT 会话 ---------------- */
static rt_err_t app_mqtt_connect(void)
{
    rt_err_t ret = mqtt_connect();

    if (ret == RT_EOK)
    {
        s_backoff_ms    = 0u;
        s_connect_fails = 0u;
        return RT_EOK;
    }

    s_connect_fails++;
    s_backoff_ms = (s_backoff_ms == 0u) ? 1000u
                 : ((s_backoff_ms >= APP_BACKOFF_MAX_MS) ? APP_BACKOFF_MAX_MS
                                                         : s_backoff_ms * 2u);
    s_next_connect_ms = run_ms() + s_backoff_ms;

    {
        mqtt_diag_t dg;
        mqtt_get_diag(&dg);
        log_printf("[APP] mqtt connect fail, backoff %u ms "
                   "(rx_tcp=%u mism=%u fails=%u)\r\n",
                   (unsigned)s_backoff_ms, (unsigned)dg.rx_tcp,
                   (unsigned)dg.rx_mismatch, (unsigned)s_connect_fails);
    }

    if (s_connect_fails == APP_IP_STALE_AFTER)
    {
        /* 地址直接由宏现算，别在这里写死点分字符串——换 IP 时会忘改，
         * 结果告警打印的"期望地址"和实际连接地址对不上。 */
        log_printf("[APP] WARNING: %u connect failures - broker 0x%08X (%u.%u.%u.%u) "
                   "unreachable? check the PC address and firewall\r\n",
                   (unsigned)s_connect_fails, (unsigned)APP_MQTT_IP,
                   (unsigned)((APP_MQTT_IP >> 24) & 0xFFu),
                   (unsigned)((APP_MQTT_IP >> 16) & 0xFFu),
                   (unsigned)((APP_MQTT_IP >> 8) & 0xFFu),
                   (unsigned)(APP_MQTT_IP & 0xFFu));
    }

    return ret;
}

/* ---------------- 采集与上报 ---------------- */
static int rnd_i(float v)
{
    return (int)((v >= 0.0f) ? (v + 0.5f) : (v - 0.5f));
}

static void auto_ac_update(int temp_c)
{
    rt_err_t ret;

    if ((s_ac_auto_on == RT_FALSE) && (temp_c >= APP_AC_ON_C))
    {
        ret = actuator_write(&dev_ir, s_ac_codes[APP_AC_IDX_ON].data, AC_CODE_LEN);
        s_ac_auto_on = RT_TRUE;
        log_printf("[AUTO] %dC >= %dC -> AC ON (%s) %s\r\n",
                   temp_c, APP_AC_ON_C, s_ac_codes[APP_AC_IDX_ON].alias,
                   (ret == RT_EOK) ? "sent" : "FAIL");
    }
    else if ((s_ac_auto_on == RT_TRUE) && (temp_c <= APP_AC_OFF_C))
    {
        ret = actuator_write(&dev_ir, s_ac_codes[APP_AC_IDX_OFF].data, AC_CODE_LEN);
        s_ac_auto_on = RT_FALSE;
        log_printf("[AUTO] %dC <= %dC -> AC OFF (%s) %s\r\n",
                   temp_c, APP_AC_OFF_C, s_ac_codes[APP_AC_IDX_OFF].alias,
                   (ret == RT_EOK) ? "sent" : "FAIL");
    }
}

/* ---------------- 断线补传 ---------------- */
static void cache_attr(const char *payload)
{
    rt_strncpy(s_pend_attr, payload, sizeof(s_pend_attr) - 1u);
    s_pend_attr[sizeof(s_pend_attr) - 1u] = '\0';
    s_pend_attr_ms    = run_ms();
    s_pend_attr_valid = RT_TRUE;
}

static void cache_event(const char *payload)
{
    if (s_evt_cnt >= (rt_uint8_t)APP_EVT_QUEUE_LEN)
    {
        s_evt_tail = (rt_uint8_t)((s_evt_tail + 1u) % APP_EVT_QUEUE_LEN);
        s_evt_cnt--;
        s_cache_drop++;
        log_printf("[APP] cache full, drop oldest event (total drop=%u)\r\n",
                   (unsigned)s_cache_drop);
    }

    rt_strncpy(s_pend_evt[s_evt_head], payload, sizeof(s_pend_evt[0]) - 1u);
    s_pend_evt[s_evt_head][sizeof(s_pend_evt[0]) - 1u] = '\0';
    s_evt_head = (rt_uint8_t)((s_evt_head + 1u) % APP_EVT_QUEUE_LEN);
    s_evt_cnt++;
    if (s_evt_cnt == 1u)
    {
        s_evt_oldest_ms = run_ms();
    }
}

static void drop_all_events(const char *why)
{
    if (s_evt_cnt > 0u)
    {
        log_printf("[APP] cache: %u event(s) discarded (%s)\r\n",
                   (unsigned)s_evt_cnt, why);
    }
    s_evt_cnt   = 0u;
    s_evt_head  = 0u;
    s_evt_tail  = 0u;
}

/* 补传时重新生成 message_id：缓存的是 payload，主题每次现拼 */
static void flush_pending(void)
{
    rt_bool_t ok = RT_FALSE;
    char      topic[48];

    if ((s_pend_attr_valid != RT_TRUE) && (s_evt_cnt == 0u)) return;
    if (mqtt_is_up() != RT_TRUE) return;
    if ((rt_int32_t)(run_ms() - s_next_flush_ms) < 0) return;

    if ((s_pend_attr_valid == RT_TRUE) &&
        (run_elapsed(s_pend_attr_ms, APP_CACHE_MAX_AGE_MS) == RT_TRUE))
    {
        s_pend_attr_valid = RT_FALSE;
        log_printf("[APP] cache: attribute older than 24h, discarded\r\n");
    }
    if ((s_evt_cnt > 0u) &&
        (run_elapsed(s_evt_oldest_ms, APP_CACHE_MAX_AGE_MS) == RT_TRUE))
    {
        drop_all_events("older than 24h");
    }

    if (s_pend_attr_valid == RT_TRUE)
    {
        make_topic(topic, sizeof(topic), APP_ATTR_PREFIX);
        if (mqtt_publish_ex(topic, s_pend_attr,
                            APP_FLUSH_RETRY, APP_FLUSH_ACK_WAIT_MS) == RT_EOK)
        {
            log_printf("[APP] cache flush attr via %s: %s\r\n", topic, s_pend_attr);
            s_pend_attr_valid = RT_FALSE;
            ok = RT_TRUE;
        }
        else
        {
            log_printf("[APP] cache flush attr FAIL, keep queued\r\n");
        }
    }
    else if (s_evt_cnt > 0u)
    {
        make_topic(topic, sizeof(topic), APP_EVT_PREFIX);
        if (mqtt_publish_ex(topic, s_pend_evt[s_evt_tail],
                            APP_FLUSH_RETRY, APP_FLUSH_ACK_WAIT_MS) == RT_EOK)
        {
            log_printf("[APP] cache flush event via %s (%u left): %s\r\n",
                       topic, (unsigned)(s_evt_cnt - 1u), s_pend_evt[s_evt_tail]);
            s_evt_tail = (rt_uint8_t)((s_evt_tail + 1u) % APP_EVT_QUEUE_LEN);
            s_evt_cnt--;
            ok = RT_TRUE;
        }
        else
        {
            log_printf("[APP] cache flush event FAIL, keep queued\r\n");
        }
    }

    if (ok == RT_TRUE)
    {
        s_flush_backoff_ms = 0u;
        s_next_flush_ms    = run_ms() + APP_FLUSH_INTERVAL_MS;
    }
    else
    {
        s_flush_backoff_ms = (s_flush_backoff_ms == 0u)
                             ? APP_FLUSH_BACKOFF_MIN_MS
                             : (s_flush_backoff_ms * 2u);
        if (s_flush_backoff_ms > APP_FLUSH_BACKOFF_MAX_MS)
        {
            s_flush_backoff_ms = APP_FLUSH_BACKOFF_MAX_MS;
        }
        s_next_flush_ms = run_ms() + s_flush_backoff_ms;
        log_printf("[APP] cache retry in %u s\r\n",
                   (unsigned)(s_flush_backoff_ms / 1000u));
    }
}

/* 上行数据：按用户决定"两边都发"——同一份 JSON 先发遥测主题，再发属性主题。
 *
 * 载荷键集合必须与平台物模型的标识符逐字一致，目前正好四个：
 *     tempertue（平台拼写如此） / humidity / visible_light / chip_temp
 * 传感器缺一个就少一个键，不补 0、不造值——平台侧对应曲线断点比假数据好排查。
 * ac_state 不再上报：平台物模型没有这一项，空调联动状态只留串口日志。 */
static void report_attribute(void)
{
    char            body[176];
    char            payload[184];
    char            topic[48];
    rt_size_t       w = 0u;
    sensor_sample_t s;
    rt_bool_t       any = RT_FALSE;
    int             n;

    body[0] = '\0';

    if ((sensor_read(&dev_ldr, &s) == RT_EOK) && (s.valid != 0u))
    {
        n = rt_snprintf(body + w, sizeof(body) - w,
                        "\"visible_light\":%d", rnd_i(s.value));
        if (n > 0) { w += (rt_size_t)n; any = RT_TRUE; }
    }
    else
    {
        log_printf("[APP] ldr skip (read fail or saturated)\r\n");
    }

    if ((sensor_read(&dev_dht11, &s) == RT_EOK) && (s.valid != 0u))
    {
        /* 键名 "tempertue" 是照抄平台物模型的标识符（平台少打了一个 a）。
         * 这里不是拼写错误，是必须逐字对齐——键名对不上平台就收不到这条数据。
         * 若日后在平台上把标识符改成 "temperature"，这里同步改即可。 */
        n = rt_snprintf(body + w, sizeof(body) - w,
                        "%s\"tempertue\":%d,\"humidity\":%d",
                        (any == RT_TRUE) ? "," : "",
                        rnd_i(s.value), rnd_i(s.aux));
        if (n > 0) { w += (rt_size_t)n; any = RT_TRUE; }

        auto_ac_update(rnd_i(s.value));
    }
    else
    {
        log_printf("[APP] dht11 skip (read fail or no ACK)\r\n");
    }

    if ((sensor_read(&dev_chip_temp, &s) == RT_EOK) && (s.valid != 0u))
    {
        n = rt_snprintf(body + w, sizeof(body) - w,
                        "%s\"chip_temp\":%d",
                        (any == RT_TRUE) ? "," : "", rnd_i(s.value));
        if (n > 0) { w += (rt_size_t)n; any = RT_TRUE; }
    }
    else
    {
        log_printf("[APP] chip_temp skip\r\n");
    }

    if (any != RT_TRUE)
    {
        log_printf("[APP] attr skipped: no valid sensor this round\r\n");
        return;
    }

    rt_snprintf(payload, sizeof(payload), "{%s}", body);

    if (mqtt_is_up() != RT_TRUE)
    {
        cache_attr(payload);
        log_printf("[APP] attr cached (link down), will flush later\r\n");
        return;
    }

    /* ① 遥测：固定主题，平台曲线用 */
    if (mqtt_publish(APP_TELEMETRY_TOPIC, payload) == RT_EOK)
    {
        log_printf("[APP] telemetry sent: %s\r\n", payload);
    }
    else
    {
        log_printf("[APP] telemetry publish FAIL\r\n");
    }

    /* ② 属性：带 message_id，平台属性页用 */
    make_topic(topic, sizeof(topic), APP_ATTR_PREFIX);
    if (mqtt_publish(topic, payload) == RT_EOK)
    {
        log_printf("[APP] attr sent via %s: %s\r\n", topic, payload);
        s_pend_attr_valid = RT_FALSE;
    }
    else
    {
        cache_attr(payload);
        log_printf("[APP] attr cached (publish fail), will flush later\r\n");
    }
}

static void report_motion(int level)
{
    char payload[96];
    char topic[48];

    rt_snprintf(payload, sizeof(payload),
                "{\"method\":\"%s\",\"params\":{\"pir\":%d}}",
                APP_EVT_METHOD, (level != 0) ? 1 : 0);

    if (mqtt_is_up() != RT_TRUE)
    {
        cache_event(payload);
        log_printf("[APP] event cached (queued=%u)\r\n", (unsigned)s_evt_cnt);
        return;
    }

    make_topic(topic, sizeof(topic), APP_EVT_PREFIX);
    if (mqtt_publish(topic, payload) == RT_EOK)
    {
        log_printf("[APP] event sent via %s: %s\r\n", topic, payload);
    }
    else
    {
        cache_event(payload);
        log_printf("[APP] event cached (queued=%u)\r\n", (unsigned)s_evt_cnt);
    }
}

/* PIR 边沿检测（与 ThingsCloud 版一致） */
static rt_bool_t poll_motion(int *level)
{
    sensor_sample_t s;
    int lv;

    if (sensor_read(&dev_pir, &s) != RT_EOK) return RT_FALSE;
    if (s.raw == s_pir_baseline) return RT_FALSE;
    s_pir_baseline = s.raw;

    lv = (s.value != 0.0f) ? 1 : 0;
    if (lv == s_pir_last_level) return RT_FALSE;
    if ((s_pir_last_evt_ms != 0u) &&
        (run_elapsed(s_pir_last_evt_ms, APP_EVT_MIN_INTERVAL_MS) != RT_TRUE))
    {
        return RT_FALSE;
    }

    s_pir_last_level  = lv;
    s_pir_last_evt_ms = run_ms();
    *level = lv;
    return RT_TRUE;
}

/* ================== 下行命令 ================== */
static const char *json_value(const char *js, const char *key)
{
    char        pat[40];
    const char *p;
    rt_size_t   kl;

    if ((js == RT_NULL) || (key == RT_NULL)) return RT_NULL;
    kl = rt_strlen(key);
    if ((kl == 0u) || ((kl + 3u) > sizeof(pat))) return RT_NULL;

    pat[0] = '"';
    rt_memcpy(pat + 1u, key, kl);
    pat[kl + 1u] = '"';
    pat[kl + 2u] = '\0';

    p = strstr(js, pat);
    if (p == RT_NULL) return RT_NULL;
    p += kl + 2u;
    while ((*p == ' ') || (*p == '\t')) { p++; }
    if (*p != ':') return RT_NULL;
    p++;
    while ((*p == ' ') || (*p == '\t')) { p++; }
    return p;
}

static rt_bool_t json_int(const char *js, const char *key, rt_int32_t *out)
{
    const char *p = json_value(js, key);
    rt_bool_t   neg = RT_FALSE;
    rt_int32_t  v = 0;

    if ((p == RT_NULL) || (out == RT_NULL)) return RT_FALSE;
    if (*p == '-') { neg = RT_TRUE; p++; }
    if ((*p < '0') || (*p > '9')) return RT_FALSE;
    while ((*p >= '0') && (*p <= '9'))
    {
        v = (v * 10) + (rt_int32_t)(*p - '0');
        p++;
    }
    *out = (neg == RT_TRUE) ? -v : v;
    return RT_TRUE;
}

static rt_bool_t json_bool(const char *js, const char *key, rt_int32_t *out)
{
    const char *p = json_value(js, key);

    if (p == RT_NULL) return RT_FALSE;
    if (rt_strncmp(p, "true", 4u) == 0)  { *out = 1; return RT_TRUE; }
    if (rt_strncmp(p, "false", 5u) == 0) { *out = 0; return RT_TRUE; }
    return json_int(js, key, out);
}

static rt_bool_t json_str(const char *js, const char *key, char *out, rt_size_t cap)
{
    const char *p = json_value(js, key);
    rt_size_t   n = 0u;

    if ((p == RT_NULL) || (out == RT_NULL) || (cap == 0u) || (*p != '"')) return RT_FALSE;
    p++;
    while ((*p != '"') && (*p != '\0') && ((n + 1u) < cap)) { out[n++] = *p++; }
    out[n] = '\0';
    return RT_TRUE;
}

/* 命令回执：主题 devices/command/response/<message_id>。
 * 按 ThingsPanel 响应规范：result 放根级、0=成功/1=失败、message 必填、
 * method 可选。ts 为可选且本板无 RTC，省略。 */
static void cmd_reply(const char *msgid, const char *method, rt_int32_t ok)
{
    char topic[80];
    char payload[128];
    int  r = (ok != 0) ? 0 : 1;          /* 调用点约定：非 0=成功 → 规范 0 */

    rt_snprintf(topic, sizeof(topic), "%s%s", APP_REPLY_PREFIX, msgid);
    rt_snprintf(payload, sizeof(payload),
                "{\"result\":%d,\"message\":\"%s\",\"method\":\"%s\"}",
                r, (r == 0) ? "success" : "fail", method);

    if (mqtt_publish(topic, payload) == RT_EOK)
    {
        log_printf("[CMD] reply OK: %s %s\r\n", topic, payload);
    }
    else
    {
        log_printf("[CMD] reply FAIL: %s\r\n", topic);
    }
}

/* 属性设置回执：主题 devices/attributes/set/response/<message_id>。
 * ThingsPanel 规范响应：result 根级 0=成功、message 必填。
 * 本固件对属性下发只记录不落盘（无持久化），回 success 表示已收到并处理。 */
static void attr_set_reply(const char *msgid)
{
    char topic[96];
    char payload[64];

    rt_snprintf(topic, sizeof(topic), "%s%s", APP_ATTR_REPLY_PREFIX, msgid);
    rt_snprintf(payload, sizeof(payload), "{\"result\":0,\"message\":\"success\"}");

    if (mqtt_publish(topic, payload) != RT_EOK)
    {
        log_printf("[DOWN] attr reply FAIL: %s\r\n", topic);
    }
}

static const char *const s_cmd_whitelist[] = { "ps", "free", "version", "help" };

static rt_bool_t cmd_is_allowed(const char *cmd)
{
    rt_size_t i;

    for (i = 0u; i < (sizeof(s_cmd_whitelist) / sizeof(s_cmd_whitelist[0])); i++)
    {
        if (rt_strcmp(cmd, s_cmd_whitelist[i]) == 0) return RT_TRUE;
    }
    return RT_FALSE;
}

static void handle_command(void)
{
    char        msgid[16];
    char        method[24];
    char        cmdbuf[32];
    rt_int32_t  val = 0;
    rt_int32_t  cur = 0;
    rt_err_t    ret = -RT_EINVAL;

    topic_msgid(s_cmd_topic, msgid, sizeof(msgid));

    log_printf("[CMD] rx msgid=%s raw=%s\r\n", msgid, s_cmd_payload);

    if (json_str(s_cmd_payload, "method", method, sizeof(method)) != RT_TRUE)
    {
        if (json_str(s_cmd_payload, "cmd", cmdbuf, sizeof(cmdbuf)) == RT_TRUE)
        {
            if (cmd_is_allowed(cmdbuf) == RT_TRUE)
            {
                log_printf("[CMD] exec msh: \"%s\"\r\n", cmdbuf);
                (void)msh_exec(cmdbuf, rt_strlen(cmdbuf));
                ret = RT_EOK;
            }
            else
            {
                log_printf("[CMD] cmd REJECTED (not in whitelist): \"%s\"\r\n", cmdbuf);
            }
            cmd_reply(msgid, "cmd", (ret == RT_EOK) ? 1 : 0);
        }
        else
        {
            log_printf("[CMD] reject: no method/cmd\r\n");
        }
        return;
    }

    if (rt_strcmp(method, APP_CMD_SERVO) == 0)
    {
        if (json_int(s_cmd_payload, APP_P_SERVO_ANGLE, &val) != RT_TRUE)
        {
            log_printf("[CMD] servo: missing %s\r\n", APP_P_SERVO_ANGLE);
        }
        else
        {
            ret = actuator_set(&dev_servo, val);
            (void)actuator_get(&dev_servo, &cur);
            log_printf("[CMD] servo angle=%d -> %s (now=%d)\r\n",
                       (int)val, (ret == RT_EOK) ? "OK" : "FAIL", (int)cur);
        }
    }
    else if (rt_strcmp(method, APP_CMD_RELAY) == 0)
    {
        if (json_bool(s_cmd_payload, APP_P_RELAY_STATE, &val) != RT_TRUE)
        {
            log_printf("[CMD] relay: missing %s\r\n", APP_P_RELAY_STATE);
        }
        else
        {
            ret = actuator_set(&dev_relay, (val != 0) ? 1 : 0);
            (void)actuator_get(&dev_relay, &cur);
            log_printf("[CMD] relay state=%d -> %s (now=%d)\r\n",
                       (int)val, (ret == RT_EOK) ? "OK" : "FAIL", (int)cur);
        }
    }
    else if (rt_strcmp(method, APP_CMD_FAN) == 0)
    {
        if (json_int(s_cmd_payload, APP_P_FAN_SPEED, &val) != RT_TRUE)
        {
            log_printf("[CMD] fan: missing %s\r\n", APP_P_FAN_SPEED);
        }
        else
        {
            ret = actuator_set(&dev_fan, val);
            (void)actuator_get(&dev_fan, &cur);
            log_printf("[CMD] fan speed=%d -> %s (now=%d)\r\n",
                       (int)val, (ret == RT_EOK) ? "OK" : "FAIL", (int)cur);
        }
    }
    else if (rt_strcmp(method, APP_CMD_AC) == 0)
    {
        if ((json_int(s_cmd_payload, APP_P_AC_CODE, &val) != RT_TRUE) &&
            (json_int(s_cmd_payload, "mode", &val) != RT_TRUE))
        {
            log_printf("[CMD] ac: missing %s/mode\r\n", APP_P_AC_CODE);
        }
        else if ((val < 0) || (val >= AC_CODE_COUNT))
        {
            log_printf("[CMD] ac: code %d out of range 0..%d\r\n",
                       (int)val, AC_CODE_COUNT - 1);
        }
        else
        {
            ret = actuator_write(&dev_ir, s_ac_codes[val].data, AC_CODE_LEN);
            if (ret == RT_EOK)
            {
                if (val == APP_AC_IDX_ON)  s_ac_auto_on = RT_TRUE;
                if (val == APP_AC_IDX_OFF) s_ac_auto_on = RT_FALSE;
            }
            log_printf("[CMD] ac code=%d (%s / %s) -> %s (ac_state=%d)\r\n",
                       (int)val, s_ac_codes[val].alias, s_ac_codes[val].name,
                       (ret == RT_EOK) ? "sent" : "FAIL",
                       (s_ac_auto_on == RT_TRUE) ? 1 : 0);
        }
    }
    else
    {
        log_printf("[CMD] unknown method: %s\r\n", method);
    }

    cmd_reply(msgid, method, (ret == RT_EOK) ? 1 : 0);
}

/* 收帧上下文：只拷贝 + 置位 */
static void on_downlink(const char *topic, const char *payload)
{
    rt_size_t n;

    if ((topic == RT_NULL) || (payload == RT_NULL)) return;
    if (s_cmd_pending == RT_TRUE) return;

    n = rt_strlen(topic);
    if (n >= sizeof(s_cmd_topic)) { n = sizeof(s_cmd_topic) - 1u; }
    rt_memcpy(s_cmd_topic, topic, n);
    s_cmd_topic[n] = '\0';

    n = rt_strlen(payload);
    if (n >= sizeof(s_cmd_payload)) { n = sizeof(s_cmd_payload) - 1u; }
    rt_memcpy(s_cmd_payload, payload, n);
    s_cmd_payload[n] = '\0';

    s_cmd_pending = RT_TRUE;
}

/* ---------------- 入口 ---------------- */
int main(void)
{
    static const mqtt_cfg_t s_cfg =
    {
        APP_MQTT_IP, APP_MQTT_PORT, APP_MQTT_CLIENT_ID,
        APP_MQTT_USERNAME, APP_MQTT_PASSWORD, APP_MQTT_KEEPALIVE
    };
    sensor_sample_t s;

    log_printf("\r\n[APP] IoT_wsn_05_TP: ThingsPanel MQTT (telemetry+attributes)\r\n");
    /* 开机就把自己声称的设备编号打出来：订阅被 ACL 拒时，
     * 看一眼这行和平台上的编号是否一致，比猜快得多。 */
    log_printf("[APP] device_number=%s\r\n", APP_DEVICE_NUMBER);

    if (net_init(&dev_sta) != RT_EOK)
    {
        log_printf("[APP] net_init FAILED\r\n");
        return -1;
    }
    if (net_open(&dev_sta, APP_WIFI_SSID, APP_WIFI_PASSWORD) != RT_EOK)
    {
        log_printf("[APP] net_open FAILED\r\n");
        return -1;
    }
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

        log_printf("[APP] sensors: ldr=%s pir=%s dht11=%s chip_temp=%s\r\n",
                   (le == RT_EOK) ? "OK" : "FAIL",
                   (pe == RT_EOK) ? "OK" : "FAIL",
                   (de == RT_EOK) ? "OK" : "FAIL",
                   (ce == RT_EOK) ? "OK" : "FAIL");
        log_printf("[APP] actuators: servo=%s relay=%s fan=%s ir=%s\r\n",
                   (se == RT_EOK) ? "OK" : "FAIL",
                   (re == RT_EOK) ? "OK" : "FAIL",
                   (fe == RT_EOK) ? "OK" : "FAIL",
                   (ie == RT_EOK) ? "OK" : "FAIL");

        if (sensor_read(&dev_pir, &s) == RT_EOK)
        {
            s_pir_baseline   = s.raw;
            s_pir_last_level = (s.value != 0.0f) ? 1 : 0;
        }
    }

    if (mqtt_init(&s_cfg) != RT_EOK)
    {
        log_printf("[APP] mqtt_init FAILED\r\n");
        return -1;
    }

    /* 覆盖为 ThingsPanel 的下行订阅主题 */
    if (mqtt_set_subscribe_topics(APP_CMD_SUB_TOPIC, APP_ATTR_SUB_TOPIC) != RT_EOK)
    {
        log_printf("[APP] WARNING: subscribe topics too long, using defaults\r\n");
    }

    (void)mqtt_set_downlink_cb(on_downlink);
    (void)app_mqtt_connect();

    s_last_pub_ms = run_ms();

    for (;;)
    {
        rt_bool_t need_connect;

        if (mqtt_is_up() == RT_TRUE)
        {
            net_status_t st_net;

            if ((net_status(&dev_sta, &st_net) != RT_EOK) || (st_net.state != NET_UP))
            {
                mqtt_mark_down();
            }
        }

        need_connect = (mqtt_is_up() == RT_TRUE) ? RT_FALSE : RT_TRUE;

        if (need_connect == RT_TRUE)
        {
            net_status_t st;
            rt_bool_t    net_ok;

            net_ok = ((net_status(&dev_sta, &st) == RT_EOK) && (st.state == NET_UP))
                     ? RT_TRUE : RT_FALSE;

            if ((net_ok == RT_TRUE) &&
                ((rt_int32_t)(run_ms() - s_next_connect_ms) >= 0))
            {
                (void)app_mqtt_connect();
            }
        }

        if (run_elapsed(s_last_pub_ms, APP_PUBLISH_PERIOD_MS) == RT_TRUE)
        {
            s_last_pub_ms = run_ms();
            report_attribute();
        }

        {
            int level = 0;
            if (poll_motion(&level) == RT_TRUE)
            {
                log_printf("[APP] PIR edge -> %s\r\n", (level != 0) ? "SOMEONE" : "CLEAR");
                report_motion(level);
            }
        }

        flush_pending();

        (void)mqtt_poll();

        if (s_cmd_pending == RT_TRUE)
        {
            s_cmd_pending = RT_FALSE;
            if (mqtt_is_up() == RT_TRUE)
            {
                if (rt_strncmp(s_cmd_topic, "devices/command/", 16u) == 0)
                {
                    handle_command();
                }
                else
                {
                    char amsgid[16];
                    log_printf("[DOWN] %s payload=%s\r\n", s_cmd_topic, s_cmd_payload);
                    /* 属性下发走规范回执：topic 最后一段即 message_id */
                    topic_msgid(s_cmd_topic, amsgid, sizeof(amsgid));
                    attr_set_reply(amsgid);
                }
            }
        }

        run_delay_ms(20u);
    }

    return 0;
}
