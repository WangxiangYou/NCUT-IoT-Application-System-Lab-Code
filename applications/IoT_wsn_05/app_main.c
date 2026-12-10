/*****************************************************************************
 *  实验五 · ThingsCloud MQTT 上云（应用层）
 *
 *  本文件只做三件事：
 *    1. 按装配清单装配好的能力去采集（sensor）；
 *    2. 把数据按平台约定组装成 JSON（业务）；
 *    3. 驱动 MQTT 会话的生命周期（连接/退避/重连）。
 *
 *  它**不认识**：TCP 报文格式、DHCP、ARP、MQTT 报文结构、WiFi 状态机、
 *  引脚号、ADC 通道、任何 esp_ 类型。这些分别在 mqtt_client / net_sta /
 *  net_port / sensor_* 组件里。
 *
 *  与改造前（mqtt_main.c 1294 行）相比，本文件约 260 行，且不含一行协议代码。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>
#include <msh.h>            /* msh_exec：手册要求 4 的远程终端（经白名单） */

#include "dev.h"            /* 设备类型接口：sensor_* / actuator_* / net_* */
#include "run.h"            /* 运行接口：log_printf / run_ms / run_elapsed / run_delay_ms */
#include "svc_mqtt.h"       /* 服务接口：mqtt_* */
#include "ac_codes.h"       /* 格力空调红外码表（含 static 定义，全固件仅本文件包含） */

/* ====== 本固件的配置（应用级事实，不属于任何组件） ====== */
#define APP_WIFI_SSID       "word_phone"
#define APP_WIFI_PASSWORD   "ygq20050228"

/* ThingsCloud：gz-5-mqtt.iot-api.com -> 106.55.150.237 -> 0x6A3796ED
 * （2026-11-21 nslookup 交叉验证；IP 可能变化，失败 3 次会打印提示） */
#define APP_MQTT_IP         0x6A3796EDu
#define APP_MQTT_PORT       1883u
#define APP_MQTT_CLIENT_ID  "esp32c6"
#define APP_MQTT_USERNAME   "mmwdsosws1jss9vl"   /* AccessToken */
#define APP_MQTT_PASSWORD   "QU2sSlYLhC"         /* ProjectKey（2026-11-21 用户确认：此值正确；一度误记为 ...CA1） */
#define APP_MQTT_KEEPALIVE  60u                  /* ThingsCloud 官方文档要求不低于 60 s（原 30 s 不合规） */

#define APP_ATTR_TOPIC      "attributes"          /* 属性上报 */
#define APP_EVT_TOPIC       "event/report/1000"   /* 事件上报 */
#define APP_EVT_METHOD      "motionDetected"

/* ---- 命令下发（与平台设备类型的命令定义必须逐字一致） ---- */
#define APP_REPLY_PREFIX    "command/reply/"      /* 回复命令；topic 后缀与下发 id 相同 */
#define APP_CMD_SERVO       "control_servo"       /* 参数 angle (Number 0..180) */
#define APP_CMD_RELAY       "control_relay"       /* 参数 target_state (Switch) */
#define APP_CMD_FAN         "control_fan"         /* 参数 speed (Number 0..100) */
#define APP_CMD_AC          "control_ac"          /* 参数 code/mode (Number 0..15，码表索引) */

/* 参数标识符：平台侧可改，改这里即可，不必动逻辑 */
#define APP_P_SERVO_ANGLE   "angle"
#define APP_P_RELAY_STATE   "target_state"
#define APP_P_FAN_SPEED     "speed"
#define APP_P_AC_CODE       "code"                /* 若平台用 "mode"，下面会兜底尝试 */

/* ---- 编程练习 6：温湿度联动空调（替代手册原题的"报警+LED"） ----
 * 阈值触发 + 迟滞带：高于 ON 才开、低于 OFF 才关，避免在阈值附近反复发码。
 * 码表索引见 ac_codes.h：0 = 开(26℃制冷)，1 = 关。 */
#define APP_AC_ON_C         29                    /* ≥ 此温度自动开空调 */
#define APP_AC_OFF_C        24                    /* ≤ 此温度自动关空调 */
#define APP_AC_IDX_ON       0
#define APP_AC_IDX_OFF      1

/* 属性上报周期。原 5 s = 17280 条/天，远超 ThingsCloud 免费版 1000 条/天；
 * 2026-11-21 用户要求降到 1 分钟一次（1440 条/天）。注意：仍高于免费额度，
 * 若发现达上限需再放宽到 90 s（960 条/天）或升级项目版本。 */
#define APP_PUBLISH_PERIOD_MS   60000u
#define APP_NET_WAIT_MS         30000u
#define APP_IP_STALE_AFTER      3u

/* PIR 事件最小上报间隔：边沿抖动/连续走动都压成这个间隔一条。 */
#define APP_EVT_MIN_INTERVAL_MS 60000u

/* ---------------- 断线补传缓存（RAM，掉电丢失） ----------------
 * 属性是"全量状态快照"而非时序数据 ⇒ 只留最新一份，新采样直接覆盖；
 * 事件是"离散动作"（有人/无人）⇒ 环形队列保序保留，满了丢最旧并计数。
 * 上限 24 h：长期断网不把陈年数据一次性灌上平台（既耗额度也无意义）。
 * 补传节流 5 s/条：mqtt_publish 最坏阻塞 3 s×5 次 = 15 s，一次补多条会
 * 把主循环卡死，PIR 采样与保活都会被拖掉。 */
#define APP_EVT_QUEUE_LEN      8u
#define APP_CACHE_MAX_AGE_MS   (24u * 3600u * 1000u)
#define APP_FLUSH_INTERVAL_MS  5000u

/* 补传的单次发送参数：比常规发布短得多。常规发布最坏 5×3 s = 15 s，
 * 断网时若沿用，主循环会被反复占满，PIR 采样和重连都跑不动。 */
#define APP_FLUSH_RETRY        2u
#define APP_FLUSH_ACK_WAIT_MS  1000u

/* 补传失败退避：15→30→60 s 封顶。链路还没好时不要每 5 s 撞一次，
 * 否则断网期间主循环有一半时间耗在必然失败的发送上。 */
#define APP_FLUSH_BACKOFF_MIN_MS 15000u
#define APP_FLUSH_BACKOFF_MAX_MS 60000u

/* 连接退避：1/2/4/8/16/30 s 封顶 */
#define APP_BACKOFF_MAX_MS      30000u

static rt_uint32_t s_last_pub_ms;
static rt_uint32_t s_next_connect_ms;
static rt_uint32_t s_backoff_ms;
static rt_uint32_t s_connect_fails;

/* PIR 边沿基线：启动时记下当前累计边沿数，避免上电就误报一次事件 */
static rt_uint32_t s_pir_baseline;
/* 上一次已上报的电平（-1 = 尚未上报过）与上报时刻，用于事件节流 */
static int         s_pir_last_level = -1;
static rt_uint32_t s_pir_last_evt_ms;

/* 下行命令暂存：回调跑在收帧上下文，只能拷贝+置位；执行放主循环。
 * 尺寸依据：topic "command/send/1000" 最长约 20 B；payload 典型 60 B。 */
static char               s_cmd_topic[48];
static char               s_cmd_payload[192];
static volatile rt_bool_t s_cmd_pending = RT_FALSE;

/* 断线补传缓存。容量依据：属性 payload 最长约 76 B（4 键全有），
 * 事件 payload 约 47 B。合计 128 + 8×64 = 640 B 静态占用。 */
static char        s_pend_attr[128];
static rt_bool_t   s_pend_attr_valid = RT_FALSE;
static rt_uint32_t s_pend_attr_ms;
static char        s_pend_evt[APP_EVT_QUEUE_LEN][64];
static rt_uint8_t  s_evt_head;          /* 下一个写入位 */
static rt_uint8_t  s_evt_tail;          /* 下一个读出位 */
static rt_uint8_t  s_evt_cnt;
static rt_uint32_t s_evt_oldest_ms;     /* 队首入队时刻，用于 24 h 判定 */
static rt_uint32_t s_cache_drop;        /* 队列满丢弃计数（诊断用） */
static rt_uint32_t s_next_flush_ms;     /* 下次允许补传的时刻（0 = 立即） */
static rt_uint32_t s_flush_backoff_ms;  /* 当前退避步长，成功后清零 */

/* ---------------- 工具 ---------------- */
static void log_ip(const char *tag, rt_uint32_t ip)
{
    log_printf("[APP] %s %u.%u.%u.%u\r\n", tag,
               (unsigned)((ip >> 24) & 0xFF), (unsigned)((ip >> 16) & 0xFF),
               (unsigned)((ip >> 8) & 0xFF),  (unsigned)(ip & 0xFF));
}

/* 等链路可用。返回 RT_TRUE 表示已 UP。 */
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

    /* broker IP 是硬编码的，连续失败时最可能的原因就是它变了。
     * 这条提示比"连不上"有用得多，且不影响任何逻辑。 */
    if (s_connect_fails == APP_IP_STALE_AFTER)
    {
        log_printf("[APP] WARNING: %u connect failures - APP_MQTT_IP (0x%08X) "
                   "may be STALE, re-run: nslookup gz-5-mqtt.iot-api.com\r\n",
                   (unsigned)s_connect_fails, (unsigned)APP_MQTT_IP);
    }

    return ret;
}

/* ---------------- 采集与上报 ---------------- */
/* 四舍五入到整数。rt_snprintf 在本固件不支持 %f（未定义 RT_PRINTF_FLOAT），
 * 所以温度/照度统一按整数上报；平台精度 0.1 只是显示位数，不要求小数。 */
static int rnd_i(float v)
{
    return (int)((v >= 0.0f) ? (v + 0.5f) : (v - 0.5f));
}

/* 编程练习 6：按温度驱动空调遥控。只在状态翻转时发一帧红外，
 * 且由 report_attribute() 在 DHT11 采样后调用——DHT11 读取最坏 3 s，
 * 不能放在 20 ms 主循环里轮询。
 * 该变量现已表示"空调是否处于开启状态"（自动联动与手动 control_ac 都写它），
 * 并作为 ac_state 属性回传平台，所以名字保留、语义以本条为准。 */
static rt_bool_t s_ac_auto_on = RT_FALSE;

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
/* 属性入缓存：覆盖式。覆盖时刷新时间戳——属性代表"当前状态"，
 * 时间戳必须跟最新采样走，否则会被 24 h 规则误丢。 */
static void cache_attr(const char *payload)
{
    rt_strncpy(s_pend_attr, payload, sizeof(s_pend_attr) - 1u);
    s_pend_attr[sizeof(s_pend_attr) - 1u] = '\0';
    s_pend_attr_ms    = run_ms();
    s_pend_attr_valid = RT_TRUE;
}

/* 事件入缓存：环形队列保序。满了丢最旧（丢弃计数可诊断）。
 * oldest_ms 只在"空→非空"时记录：丢最旧后不刷新，宁早丢不晚丢。 */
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

/* 清空事件队列（24 h 过期时整体丢弃） */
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

/* 补传：链路 UP 且节流到期时，每轮只补 1 条（属性优先，其次事件）。
 * 单条发送可能阻塞 15 s，所以绝不在一轮里连发多条。 */
/* 补传：链路 UP 且退避到期时，每轮只补 1 条（属性优先，其次事件）。
 * 失败不立即重试，而是按 15→30→60 s 退避——断网时每 5 s 撞一次会让
 * 主循环有一半时间耗在必然失败的发送上。 */
static void flush_pending(void)
{
    rt_bool_t ok = RT_FALSE;

    if ((s_pend_attr_valid != RT_TRUE) && (s_evt_cnt == 0u))
    {
        return;
    }
    if (mqtt_is_up() != RT_TRUE)
    {
        return;                             /* 仍离线：等下次 */
    }
    if ((rt_int32_t)(run_ms() - s_next_flush_ms) < 0)
    {
        return;                             /* 退避未到 */
    }

    /* 24 h 过期清理：先判属性，再判事件（事件整队同批丢弃） */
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

    /* 属性优先：状态快照比历史事件更该先让平台看到 */
    if (s_pend_attr_valid == RT_TRUE)
    {
        if (mqtt_publish_ex(APP_ATTR_TOPIC, s_pend_attr,
                            APP_FLUSH_RETRY, APP_FLUSH_ACK_WAIT_MS) == RT_EOK)
        {
            log_printf("[APP] cache flush attr: %s\r\n", s_pend_attr);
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
        if (mqtt_publish_ex(APP_EVT_TOPIC, s_pend_evt[s_evt_tail],
                            APP_FLUSH_RETRY, APP_FLUSH_ACK_WAIT_MS) == RT_EOK)
        {
            log_printf("[APP] cache flush event (%u left): %s\r\n",
                       (unsigned)(s_evt_cnt - 1u), s_pend_evt[s_evt_tail]);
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

/* 采集 LDR / DHT11 / 芯片温度，合并成一条 attributes 报文。
 * 平台按"消息条数"计额度，不按属性个数——4 个键同报仍是 1 条，这是
 * 把 60 s 周期的额度压力压到最低的关键。任一传感器失败只跳过该键。 */
static void report_attribute(void)
{
    char            body[176];
    char            payload[184];
    rt_size_t       w = 0u;
    sensor_sample_t s;
    rt_bool_t       any = RT_FALSE;
    int             n;

    body[0] = '\0';

    /* 光敏 lux：valid=0 表示极暗/极亮饱和，此时数值不可信，跳过该键 */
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

    /* DHT11：value=温度(℃)，aux=湿度(%) */
    if ((sensor_read(&dev_dht11, &s) == RT_EOK) && (s.valid != 0u))
    {
        n = rt_snprintf(body + w, sizeof(body) - w,
                        "%s\"temperature\":%d,\"humidity\":%d",
                        (any == RT_TRUE) ? "," : "",
                        rnd_i(s.value), rnd_i(s.aux));
        if (n > 0) { w += (rt_size_t)n; any = RT_TRUE; }

        auto_ac_update(rnd_i(s.value));     /* 编程练习 6：温湿度联动空调 */
    }
    else
    {
        log_printf("[APP] dht11 skip (read fail or no ACK)\r\n");
    }

    /* 芯片结温：不等于环境温度，单独一个键，平台已定义 chip_temp */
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

    /* 空调联动状态：这是设备自己做出的动作，不依赖任何传感器本轮是否读成功，
     * 因此无条件上报并置 any=TRUE——否则一旦 DHT11 失败，平台就完全看不到
     * "设备是否已经自动开了空调"，闭环缺了回传这一半。
     * 与平台物模型 ac_state（Switch，1/0）对应：1=开启制冷，0=关闭。 */
    n = rt_snprintf(body + w, sizeof(body) - w,
                    "%s\"ac_state\":%d",
                    (any == RT_TRUE) ? "," : "",
                    (s_ac_auto_on == RT_TRUE) ? 1 : 0);
    if (n > 0) { w += (rt_size_t)n; any = RT_TRUE; }

    if (any != RT_TRUE)
    {
        log_printf("[APP] attr skipped: no valid sensor this round\r\n");
        return;
    }

    rt_snprintf(payload, sizeof(payload), "{%s}", body);

    if ((mqtt_is_up() == RT_TRUE) && (mqtt_publish(APP_ATTR_TOPIC, payload) == RT_EOK))
    {
        log_printf("[APP] attr sent: %s\r\n", payload);
        /* 刚发出去的就是最新状态，先前积压的旧快照已无意义 */
        s_pend_attr_valid = RT_FALSE;
    }
    else
    {
        cache_attr(payload);
        log_printf("[APP] attr cached (link down or publish fail), will flush later\r\n");
    }
}

static void report_motion(int level)
{
    char payload[96];

    rt_snprintf(payload, sizeof(payload),
                "{\"method\":\"%s\",\"params\":{\"pir\":%d}}",
                APP_EVT_METHOD, (level != 0) ? 1 : 0);

    if ((mqtt_is_up() == RT_TRUE) && (mqtt_publish(APP_EVT_TOPIC, payload) == RT_EOK))
    {
        log_printf("[APP] event sent: %s\r\n", payload);
    }
    else
    {
        cache_event(payload);
        log_printf("[APP] event cached (queued=%u)\r\n", (unsigned)s_evt_cnt);
    }
}

/* PIR 边沿检测：边沿计数变化 + 电平真的改变才算一次事件，并受最小上报间隔
 * 限制。只看边沿计数会在传感器抖动时疯狂上报（现场日志里 SOMEONE/CLEAR
 * 秒级交替，单日可耗尽免费额度）；只看电平又会在连续走动时不更新。
 * 返回 RT_TRUE 表示有事件，*level 填 1=有人 / 0=无人。 */
static rt_bool_t poll_motion(int *level)
{
    sensor_sample_t s;
    int lv;

    if (sensor_read(&dev_pir, &s) != RT_EOK)
    {
        return RT_FALSE;
    }
    if (s.raw == s_pir_baseline)
    {
        return RT_FALSE;                /* 没有新边沿 */
    }
    s_pir_baseline = s.raw;

    lv = (s.value != 0.0f) ? 1 : 0;
    if (lv == s_pir_last_level)
    {
        return RT_FALSE;                /* 边沿抖动，电平没变 */
    }
    if ((s_pir_last_evt_ms != 0u) &&
        (run_elapsed(s_pir_last_evt_ms, APP_EVT_MIN_INTERVAL_MS) != RT_TRUE))
    {
        return RT_FALSE;                /* 节流窗口内，丢弃 */
    }

    s_pir_last_level  = lv;
    s_pir_last_evt_ms = run_ms();
    *level = lv;
    return RT_TRUE;
}

/* ================== 下行命令（command/send/+） ==================
 *
 * 本工程没有 JSON 库，下面三函数只处理平台固定的扁平结构：
 *   {"method":"control_servo","params":{"angle":90},"id":1000}
 * 取值用"带引号的完整 key"做模式匹配（`"angle"`），因此不会把
 * `"current_angle"` 误命中——这是手写 JSON 最常见的坑。
 */
static const char *json_value(const char *js, const char *key)
{
    char        pat[40];
    const char *p;
    rt_size_t   kl;

    if ((js == RT_NULL) || (key == RT_NULL))
    {
        return RT_NULL;
    }
    kl = rt_strlen(key);
    if ((kl == 0u) || ((kl + 3u) > sizeof(pat)))
    {
        return RT_NULL;
    }

    pat[0] = '"';
    rt_memcpy(pat + 1u, key, kl);
    pat[kl + 1u] = '"';
    pat[kl + 2u] = '\0';

    p = strstr(js, pat);
    if (p == RT_NULL)
    {
        return RT_NULL;
    }
    p += kl + 2u;                       /* 跳过 "key" */
    while ((*p == ' ') || (*p == '\t')) { p++; }
    if (*p != ':')
    {
        return RT_NULL;                 /* 不是键值对（可能是同名前缀） */
    }
    p++;
    while ((*p == ' ') || (*p == '\t')) { p++; }
    return p;
}

static rt_bool_t json_int(const char *js, const char *key, rt_int32_t *out)
{
    const char *p = json_value(js, key);
    rt_bool_t   neg = RT_FALSE;
    rt_int32_t  v = 0;

    if ((p == RT_NULL) || (out == RT_NULL))
    {
        return RT_FALSE;
    }
    if (*p == '-')
    {
        neg = RT_TRUE;
        p++;
    }
    if ((*p < '0') || (*p > '9'))
    {
        return RT_FALSE;
    }
    while ((*p >= '0') && (*p <= '9'))
    {
        v = (v * 10) + (rt_int32_t)(*p - '0');
        p++;
    }
    *out = (neg == RT_TRUE) ? -v : v;
    return RT_TRUE;
}

/* Switch 类型平台发 true/false；也接受 0/1，便于手工调试。 */
static rt_bool_t json_bool(const char *js, const char *key, rt_int32_t *out)
{
    const char *p = json_value(js, key);

    if (p == RT_NULL)
    {
        return RT_FALSE;
    }
    if (rt_strncmp(p, "true", 4u) == 0)
    {
        *out = 1;
        return RT_TRUE;
    }
    if (rt_strncmp(p, "false", 5u) == 0)
    {
        *out = 0;
        return RT_TRUE;
    }
    return json_int(js, key, out);
}

static rt_bool_t json_str(const char *js, const char *key, char *out, rt_size_t cap)
{
    const char *p = json_value(js, key);
    rt_size_t   n = 0u;

    if ((p == RT_NULL) || (out == RT_NULL) || (cap == 0u) || (*p != '"'))
    {
        return RT_FALSE;
    }
    p++;
    while ((*p != '"') && (*p != '\0') && ((n + 1u) < cap))
    {
        out[n++] = *p++;
    }
    out[n] = '\0';
    return RT_TRUE;
}

static void cmd_reply(const char *id, const char *method, rt_int32_t result)
{
    char topic[48];
    char payload[128];

    rt_snprintf(topic, sizeof(topic), "%s%s", APP_REPLY_PREFIX, id);
    rt_snprintf(payload, sizeof(payload),
                "{\"method\":\"%s\",\"params\":{\"result\":%d}}",
                method, (int)result);

    if (mqtt_publish(topic, payload) == RT_EOK)
    {
        log_printf("[CMD] reply OK: %s %s\r\n", topic, payload);
    }
    else
    {
        log_printf("[CMD] reply FAIL: %s\r\n", topic);
    }
}

/* 执行一条下发命令。所有分支都打印"收到→执行→回读→回复"，便于现场核对。 */
/* 手册要求 4 / 编程练习 7：远程终端白名单。
 * 只放行下面这几条，其余一律拒绝——平台下发的字符串绝不能直接丢给 shell，
 * 否则等于把设备终端暴露到公网。 */
static const char *const s_cmd_whitelist[] = { "ps", "free", "version", "help" };

static rt_bool_t cmd_is_allowed(const char *cmd)
{
    rt_size_t i;

    for (i = 0u; i < (sizeof(s_cmd_whitelist) / sizeof(s_cmd_whitelist[0])); i++)
    {
        if (rt_strcmp(cmd, s_cmd_whitelist[i]) == 0)
        {
            return RT_TRUE;
        }
    }
    return RT_FALSE;
}

static void handle_command(void)
{
    char        idbuf[16];
    char        method[24];
    char        cmdbuf[32];
    const char *slash;
    rt_int32_t  val = 0;
    rt_int32_t  cur = 0;
    rt_err_t    ret = -RT_EINVAL;

    /* topic 形如 command/send/1000，最后一段就是回复要用的 id */
    slash = strrchr(s_cmd_topic, '/');
    rt_strncpy(idbuf, (slash != RT_NULL) ? (slash + 1) : "0", sizeof(idbuf) - 1u);
    idbuf[sizeof(idbuf) - 1u] = '\0';

    log_printf("[CMD] rx id=%s raw=%s\r\n", idbuf, s_cmd_payload);

    if (json_str(s_cmd_payload, "method", method, sizeof(method)) != RT_TRUE)
    {
        /* 手册要求 4 的远程终端格式：{"cmd":"ps"}，没有 method 字段 */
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
            cmd_reply(idbuf, "cmd", (ret == RT_EOK) ? 1 : 0);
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
        /* 平台参数名可能是 code 或 mode，两者都试（见 APP_P_AC_CODE 注释） */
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
            /* 手动下发开/关码时同步状态，让平台 ac_state 与实际一致。
             * 其它模式码不动状态——码表里只有 0/1 能明确判断开关。 */
            if (ret == RT_EOK)
            {
                if (val == APP_AC_IDX_ON)
                {
                    s_ac_auto_on = RT_TRUE;
                }
                else if (val == APP_AC_IDX_OFF)
                {
                    s_ac_auto_on = RT_FALSE;
                }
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

    cmd_reply(idbuf, method, (ret == RT_EOK) ? 1 : 0);
}

/* 收帧上下文回调：只做拷贝+置位。禁止在此打印/执行器操作——那会重入
 * 固件 TX 链（svc_mqtt.h 对此有明确约束）。 */
static void on_downlink(const char *topic, const char *payload)
{
    rt_size_t n;

    if ((topic == RT_NULL) || (payload == RT_NULL))
    {
        return;
    }
    if (s_cmd_pending == RT_TRUE)
    {
        return;                         /* 上一条还没处理，丢弃以免覆盖半条 */
    }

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

    log_printf("\r\n[APP] IoT_wsn_05: LDR visible_light + PIR motionDetected\r\n");

    /* 1. 网络：装配了 net_sta 才有 dev_sta 这个符号 */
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

    /* 2. 传感器 + 执行器（全部来自 components.list 的装配） */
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
            s_pir_baseline   = s.raw;   /* 基线：启动时已有电平不算事件 */
            s_pir_last_level = (s.value != 0.0f) ? 1 : 0;
        }
    }

    /* 3. MQTT */
    if (mqtt_init(&s_cfg) != RT_EOK)
    {
        log_printf("[APP] mqtt_init FAILED\r\n");
        return -1;
    }
    /* 必须在 connect 之前注册：mqtt_connect() 只有在回调非空时才订阅
     * command/send/+，否则平台下发无人接收。 */
    (void)mqtt_set_downlink_cb(on_downlink);
    (void)app_mqtt_connect();

    /* 4. 主循环 */
    s_last_pub_ms = run_ms();

    for (;;)
    {
        rt_bool_t need_connect;

        /* 网络层掉线时立即失效 MQTT 会话。不做这一步，s_link 会一直停在 UP：
         * 下面的 need_connect 永远为 FALSE（MQTT 永不重连），补传还会在已经
         * 死掉的 TCP 上反复发送，直到 keepalive 2×60 s 超时才恢复。
         * 现场实测：热点关掉再打开后，7 分钟内一直 "cache flush attr FAIL"。 */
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

            /* 网络断了先修网络，不要在没 IP 的情况下反复试 MQTT ——
             * 那样只会把 broker 的失败计数打满。
             *
             * 但这里**绝不能 continue**：continue 会跳过下面的属性采集、事件
             * 处理与 cache_flush，于是断网期间一条数据都进不了缓存。现场实测：
             * 断网 2~3 分钟串口没有任何 "attr cached"，网络恢复后也就无从补发
             * （用户看到的现象是"断网好几分钟，重启后数据直接没了"）。
             * 正确做法是只跳过"连接尝试"这一件事。 */
            net_ok = ((net_status(&dev_sta, &st) == RT_EOK) && (st.state == NET_UP))
                     ? RT_TRUE : RT_FALSE;

            if ((net_ok == RT_TRUE) &&
                ((rt_int32_t)(run_ms() - s_next_connect_ms) >= 0))
            {
                (void)app_mqtt_connect();
            }
        }

        /* 属性：固定周期。断线也照常采集——发不出去由 report_attribute
         * 内部转存缓存，恢复后由 flush_pending() 补传（练习 8）。 */
        if (run_elapsed(s_last_pub_ms, APP_PUBLISH_PERIOD_MS) == RT_TRUE)
        {
            s_last_pub_ms = run_ms();
            report_attribute();
        }

        /* 事件：边沿触发，不占用固定周期。同样不再用 mqtt_is_up() 挡在
         * 采集之前，否则断线期间的事件连缓存都进不了。 */
        {
            int level = 0;
            if (poll_motion(&level) == RT_TRUE)
            {
                log_printf("[APP] PIR edge -> %s\r\n", (level != 0) ? "SOMEONE" : "CLEAR");
                report_motion(level);
            }
        }

        /* 断线补传：链路恢复后把缓存逐条送出去（5 s/条节流） */
        flush_pending();

        /* 会话维护：回 ACK、下行回调、保活判定。
         * on_downlink 由 mqtt_poll() 内部触发，所以命令处理必须放在它后面。 */
        (void)mqtt_poll();

        /* 下行：回调只置位，执行落在主循环（避免重入固件 TX 链）。
         * 两条通道按 topic 分流：命令要执行，属性下发只打印（手册要求 3）。 */
        if (s_cmd_pending == RT_TRUE)
        {
            s_cmd_pending = RT_FALSE;
            if (mqtt_is_up() == RT_TRUE)
            {
                if (rt_strncmp(s_cmd_topic, "command/send/", 13u) == 0)
                {
                    handle_command();
                }
                else
                {
                    log_printf("[DOWN] %s payload=%s\r\n", s_cmd_topic, s_cmd_payload);
                }
            }
        }

        run_delay_ms(20u);
    }

    return 0;
}
