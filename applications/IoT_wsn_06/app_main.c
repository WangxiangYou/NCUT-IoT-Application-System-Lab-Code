/*****************************************************************************
 *  实验六 · 智能教室节能 + 图书馆座位管理（ThingsPanel 演示固件）
 *
 *  设计基线：`最终设计文档.md`（本工作区根目录）；接口基线：
 *    `D:/ThingsPanel/ThingsPanel接口对齐回复.md`（D1-D9 全部答复）。
 *
 *  与 IoT_wsn_05_TP 的差异（只改这几处，其余逐行保留）：
 *    E1  上报键名 tempertue -> temperature（物模型 v9，两个主题都改）
 *    E2  移除设备侧本地 auto-AC（温度决策全归用户层规则 35/16℃）
 *    E3  PIR 最小间隔 60s -> 120s（用户拍板 2 分钟一次，保持边沿触发）
 *    E4  keepalive 60s -> 30s（PINGREQ 由 mqtt_client 组件按此周期自动发）
 *    E5  新增芯片结温自保护：>=80℃ 风扇 70%，<=70℃ 恢复（唯一本地决策例外）
 *
 *  上行主题（每周期双发同一 payload）：
 *    devices/telemetry                 曲线
 *    devices/attributes/<message_id>   属性页
 *  上行事件：devices/event/<message_id>
 *  命令回执：devices/command/response/<message_id>
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>
#include <msh.h>

#include "dev.h"
#include "run.h"
#include "svc_mqtt.h"
#include "ac_codes.h"
#include "indicator_status.h"

/* ====== 应用配置 ====== */
#define APP_WIFI_SSID       "word_phone"
#define APP_WIFI_PASSWORD   "ygq20050228"

/* ThingsPanel 本地 broker（电脑连手机热点后的地址，与板子同网段）。
 * 私网地址由 DHCP 分配，电脑重连后可能变化，改这一行即可。 */
#define APP_MQTT_IP         0x0AD0A846u   /* 10.208.168.70 */
#define APP_MQTT_PORT       1883u
#define APP_MQTT_CLIENT_ID  "esp32c6_tp"
#define APP_MQTT_USERNAME   "tp-31e4d886-145e-438e-b142-82f9262b5fe7"
#define APP_MQTT_PASSWORD   "_6gQKsZUPb7ucz1FrLvFCqMVWk71rFH6buq8-iIng0A"
#define APP_MQTT_KEEPALIVE  30u            /* E4：PINGREQ 周期 <=30s */

/* 设备编号必须与平台「设备详情 → 设备编号」逐字一致（ACL key，坑 64）。 */
#define APP_DEVICE_NUMBER   "3cc98fba-c3ee-4f67-814b-0e93a875a39a"

/* 上行主题前缀 */
#define APP_TELEMETRY_TOPIC "devices/telemetry"
#define APP_ATTR_PREFIX     "devices/attributes/"
#define APP_EVT_PREFIX      "devices/event/"

/* 下行订阅与回执主题 */
#define APP_CMD_SUB_TOPIC   "devices/command/" APP_DEVICE_NUMBER "/+"
#define APP_ATTR_SUB_TOPIC  "devices/attributes/set/" APP_DEVICE_NUMBER "/+"
#define APP_REPLY_PREFIX    "devices/command/response/"
#define APP_ATTR_REPLY_PREFIX "devices/attributes/set/response/"

#define APP_EVT_METHOD      "motionDetected"

/* 命令名与参数键（与物模型逐字一致） */
#define APP_CMD_SERVO       "control_servo"
#define APP_CMD_RELAY       "control_relay"
#define APP_CMD_FAN         "control_fan"
#define APP_CMD_AC          "control_ac"
#define APP_P_SERVO_ANGLE   "angle"
#define APP_P_RELAY_STATE   "target_state"
#define APP_P_FAN_SPEED     "speed"
#define APP_P_AC_CODE       "code"

/* 空调码表索引（开 0/15、关 1；命令由用户层下发，设备不自行决策） */
#define APP_AC_IDX_ON       0
#define APP_AC_IDX_OFF      1

/* E5 芯片结温自保护阈值（本项目结温量程 -10~80℃±1，超 80℃ 驱动返回 ESP_FAIL） */
#define APP_CHIP_TEMP_HOT_C 80
#define APP_CHIP_TEMP_COOL_C 70
#define APP_PROTECT_FAN_SPEED 70

/* 周期与窗口 */
#define APP_PUBLISH_PERIOD_MS   30000u   /* 30s（原 60s，用户 2026-11-28 调整） */
#define APP_NET_WAIT_MS         30000u
#define APP_IP_STALE_AFTER      3u
#define APP_EVT_MIN_INTERVAL_MS 60000u      /* 60s（原 120s，用户 2026-11-28 调整） */
#define APP_BACKOFF_MAX_MS      30000u

/* 断线补传缓存 */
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

/* E5：自保护状态。RT_TRUE = 风扇当前由自保护占用（70%）。 */
static rt_bool_t s_protect_on = RT_FALSE;

/* MQTT 会话状态镜像，用于通知 RGB 线程（状态翻转才发事件） */
static rt_bool_t s_mqtt_up_prev = RT_FALSE;

/* ---------------- 工具 ---------------- */
static void log_ip(const char *tag, rt_uint32_t ip)
{
    log_printf("[APP] %s %u.%u.%u.%u\r\n", tag,
               (unsigned)((ip >> 24) & 0xFF), (unsigned)((ip >> 16) & 0xFF),
               (unsigned)((ip >> 8) & 0xFF),  (unsigned)(ip & 0xFF));
}

static void make_topic(char *buf, rt_size_t cap, const char *prefix)
{
    rt_snprintf(buf, cap, "%s%u", prefix, (unsigned)(run_ms() % 10000000u));
}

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

/* E5 芯片结温自保护：唯一保留的设备侧本地决策（硬件保护不能等网络）。
 * 结温 >=80℃ -> 风扇 70%；<=70℃ -> 恢复（关风扇，交由用户层命令控制）。
 * 10℃ 回差防抖；只在跨越阈值时动作，不重复下发。 */
static void chip_protect_update(int temp_c)
{
    if ((s_protect_on == RT_FALSE) && (temp_c >= APP_CHIP_TEMP_HOT_C))
    {
        rt_err_t ret = actuator_set(&dev_fan, APP_PROTECT_FAN_SPEED);
        if (ret == RT_EOK)
        {
            s_protect_on = RT_TRUE;
        }
        log_printf("[PROTECT] chip %dC >= %dC -> fan %d%% %s\r\n",
                   temp_c, APP_CHIP_TEMP_HOT_C, APP_PROTECT_FAN_SPEED,
                   (ret == RT_EOK) ? "OK" : "FAIL");
    }
    else if ((s_protect_on == RT_TRUE) && (temp_c <= APP_CHIP_TEMP_COOL_C))
    {
        rt_err_t ret = actuator_set(&dev_fan, 0);
        if (ret == RT_EOK)
        {
            s_protect_on = RT_FALSE;
        }
        log_printf("[PROTECT] chip %dC <= %dC -> fan off %s\r\n",
                   temp_c, APP_CHIP_TEMP_COOL_C,
                   (ret == RT_EOK) ? "OK" : "FAIL");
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

/* 上行数据：双发遥测 + 属性。
 * E1：物模型 v9 起温度键为 temperature（正确拼写），tempertue 已删除。
 * 传感器缺一个就少一个键，不补 0、不造值。ac_state 不上报（以平台期望状态为准）。 */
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
        n = rt_snprintf(body + w, sizeof(body) - w,
                        "%s\"temperature\":%d,\"humidity\":%d",
                        (any == RT_TRUE) ? "," : "",
                        rnd_i(s.value), rnd_i(s.aux));
        if (n > 0) { w += (rt_size_t)n; any = RT_TRUE; }
        /* E2：不再调用本地 auto_ac_update —— 温度决策归用户层规则 */
    }
    else
    {
        log_printf("[APP] dht11 skip (read fail or no ACK)\r\n");
    }

    if ((sensor_read(&dev_chip_temp, &s) == RT_EOK) && (s.valid != 0u))
    {
        int chip_c = rnd_i(s.value);
        n = rt_snprintf(body + w, sizeof(body) - w,
                        "%s\"chip_temp\":%d",
                        (any == RT_TRUE) ? "," : "", chip_c);
        if (n > 0) { w += (rt_size_t)n; any = RT_TRUE; }

        chip_protect_update(chip_c);   /* E5：结温自保护 */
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

/* PIR 边沿检测：E3 最小间隔改为 120s，触发模型不变（双边沿 + 去重）。 */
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

/* 命令回执：devices/command/response/<message_id> */
static void cmd_reply(const char *msgid, const char *method, rt_int32_t ok)
{
    char topic[80];
    char payload[128];
    int  r = (ok != 0) ? 0 : 1;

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
        else if (s_protect_on == RT_TRUE)
        {
            /* E5：自保护生效期间，用户层风扇命令让位（硬件保护优先）。 */
            log_printf("[CMD] fan speed=%d REJECTED (thermal protect active)\r\n",
                       (int)val);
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
            log_printf("[CMD] ac code=%d (%s / %s) -> %s\r\n",
                       (int)val, s_ac_codes[val].alias, s_ac_codes[val].name,
                       (ret == RT_EOK) ? "sent" : "FAIL");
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

    log_printf("\r\n[APP] IoT_wsn_06: smart classroom + library seat (ThingsPanel)\r\n");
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

    if (mqtt_set_subscribe_topics(APP_CMD_SUB_TOPIC, APP_ATTR_SUB_TOPIC) != RT_EOK)
    {
        log_printf("[APP] WARNING: subscribe topics too long, using defaults\r\n");
    }

    (void)mqtt_set_downlink_cb(on_downlink);
    (void)app_mqtt_connect();

    /* 启动 RGB 状态灯线程（断连闪红 / 在线暗绿）。
     * 放在 mqtt_init 之后：线程一启动就读 mqtt_is_up() 显示当前状态。 */
    {
        rt_err_t ie = indicator_status_start();
        log_printf("[APP] indicator status: %s\r\n", (ie == RT_EOK) ? "OK" : "FAIL");
    }

    s_mqtt_up_prev = (mqtt_is_up() == RT_TRUE) ? RT_TRUE : RT_FALSE;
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

        (void)mqtt_poll();   /* E4：PINGREQ 保活由组件按 keepalive=30s 自动执行 */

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
                    topic_msgid(s_cmd_topic, amsgid, sizeof(amsgid));
                    attr_set_reply(amsgid);
                }
            }
        }

        /* MQTT 状态翻转检测：放在循环末尾，此时 mqtt_mark_down() 与
         * app_mqtt_connect() 都已执行，读到的是本轮最终状态。
         * 只在翻转时 post 事件，避免每 20ms 刷一次事件集。 */
        {
            rt_bool_t up_now = (mqtt_is_up() == RT_TRUE) ? RT_TRUE : RT_FALSE;
            if (up_now != s_mqtt_up_prev)
            {
                s_mqtt_up_prev = up_now;
                indicator_status_notify();
                log_printf("[APP] MQTT link -> %s\r\n", (up_now == RT_TRUE) ? "UP" : "DOWN");
            }
        }

        run_delay_ms(20u);
    }

    return 0;
}
