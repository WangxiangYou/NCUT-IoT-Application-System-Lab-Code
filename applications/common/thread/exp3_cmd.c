/*****************************************************************************
 * 实验三 · 演示版 msh 命令（2026-11-09 重构）
 *
 * 控制类命令（servo / fan / ir）只把 4 字节命令字投进邮箱，由 ctrl 线程串行执行；
 * 查询类命令（sensor / flow / bench / pins）直接读共享快照，不打扰任何线程。
 *
 * ac_codes.h 含 static 帧定义，全固件只在本文包含一次。
 *****************************************************************************/
#include <stdlib.h>
#include <string.h>
#include "wsn_drivers.h"
#include "exp3_cfg.h"
#include "ac_codes.h"

/* 供 exp3_main.c 按索引取帧与别名，避免其它文件重复包含 static 码表 */
const rt_uint8_t *exp3_cmd_frame(int idx)
{
    if ((idx < 0) || (idx >= AC_CODE_COUNT))
    {
        return RT_NULL;
    }
    return s_ac_codes[idx].data;
}

const char *exp3_cmd_alias(int idx)
{
    if ((idx < 0) || (idx >= AC_CODE_COUNT))
    {
        return "?";
    }
    return s_ac_codes[idx].alias;
}

static void post_cmd(rt_uint8_t type, rt_uint32_t val)
{
    if (rt_mb_send(&s_mb, CMD_PACK(type, val)) != RT_EOK)
    {
        EXP3_PRINT("[CMD] mailbox full, try again\r\n");
    }
}

/* ---------------- 红外 ---------------- */
static int frame_index(const char *key)
{
    int   i;
    char *end = RT_NULL;
    long  n;

    for (i = 0; i < AC_CODE_COUNT; i++)
    {
        if (strcmp(s_ac_codes[i].alias, key) == 0)
        {
            return i;
        }
    }
    n = strtol(key, &end, 10);
    if ((end != key) && (n >= 1) && (n <= AC_CODE_COUNT))
    {
        return (int)(n - 1);
    }
    return -1;
}

static void ir(int argc, char **argv)
{
    int idx;

    if (argc < 2)
    {
        EXP3_PRINT("usage: ir list | ir 1-%d | ir <alias>\r\n", AC_CODE_COUNT);
        return;
    }
    if (strcmp(argv[1], "list") == 0)
    {
        int i;
        for (i = 0; i < AC_CODE_COUNT; i++)
        {
            EXP3_PRINT("  %2d  %-10s %s\r\n", i + 1,
                       s_ac_codes[i].alias, s_ac_codes[i].name);
        }
        return;
    }
    idx = frame_index(argv[1]);
    if (idx < 0)
    {
        EXP3_PRINT("unknown frame: %s\r\n", argv[1]);
        return;
    }
    post_cmd(CMD_IR, (rt_uint32_t)idx);
}
MSH_CMD_EXPORT(ir, send IR frame by index or alias);

/* ---------------- 执行器手动控制（走邮箱） ---------------- */
static void servo(int argc, char **argv)
{
    long a;

    if (argc < 2)
    {
        EXP3_PRINT("servo: %u deg (usage: servo 0-180)\r\n",
                   (unsigned)servo_get_angle());
        return;
    }
    a = strtol(argv[1], RT_NULL, 10);
    if ((a < 0) || (a > 180))
    {
        EXP3_PRINT("angle out of range\r\n");
        return;
    }
    post_cmd(CMD_SERVO, (rt_uint32_t)a);
}
MSH_CMD_EXPORT(servo, set servo angle 0 to 180 via mailbox);

static void fan(int argc, char **argv)
{
    long d;

    if (argc < 2)
    {
        EXP3_PRINT("fan: %u%% (usage: fan 0-100)\r\n", (unsigned)fan_get_duty());
        return;
    }
    d = strtol(argv[1], RT_NULL, 10);
    if ((d < 0) || (d > 100))
    {
        EXP3_PRINT("duty out of range\r\n");
        return;
    }
    post_cmd(CMD_FAN, (rt_uint32_t)d);
}
MSH_CMD_EXPORT(fan, set fan duty 0 to 100 via mailbox);

/* 自检命令：不是日常控制，只用来验证继电器接线与触发电平。
 * 执行期间 relay_evt 暂停自动控制，避免 200ms 周期覆盖测试状态。 */
static void relay(int argc, char **argv)
{
    if ((argc >= 2) && (strcmp(argv[1], "test") == 0))
    {
        post_cmd(CMD_RELAY_TEST, 0);
        EXP3_PRINT("[CMD] relay test queued: 3 x (ON 500ms / OFF 500ms)\r\n");
        return;
    }
    EXP3_PRINT("usage: relay test  (toggle 3 times to verify wiring and polarity)\r\n");
}
MSH_CMD_EXPORT(relay, relay self-test: toggle 3 times);

/* ---------------- 查询类（直接读快照，不打扰线程） ---------------- */
static void snapshot(exp3_state_t *s)
{
    rt_mutex_take(&s_state_mtx, RT_WAITING_FOREVER);
    *s = g_state;
    rt_mutex_release(&s_state_mtx);
}

static void sensor(int argc, char **argv)
{
    exp3_state_t s;
    (void)argc; (void)argv;

    snapshot(&s);
    EXP3_PRINT("[SENSOR] lux=%u relay=%s T=%d.%dC RH=%u%% CHIP=%d.%dC "
               "servo=%u fan=%u%% pir_level=%u pir_edges=%u\r\n",
               (unsigned)s.lux, s.relay_on ? "ON" : "OFF",
               (int)(s.temp_x10 / 10), (int)(s.temp_x10 % 10),
               (unsigned)s.humi,
               (int)(s.chip_x10 / 10), (int)(s.chip_x10 % 10),
               (unsigned)s.servo_angle, (unsigned)s.fan_duty,
               (unsigned)s.pir_level, (unsigned)s.pir_edges);
}
MSH_CMD_EXPORT(sensor, print sensor snapshot);

static void flow(int argc, char **argv)
{
    exp3_state_t s;
    (void)argc; (void)argv;

    snapshot(&s);
    EXP3_PRINT("[FLOW] threads: pir_evt(8)=sem  ctrl(12)=mailbox  "
               "relay_evt(20)=mdelay(%ums)  env_smp(22)=mdelay(%ums)  display(25)=event(%ums)\r\n",
               (unsigned)EXP3_LDR_PERIOD_MS, (unsigned)EXP3_ENV_PERIOD_MS,
               (unsigned)g_report_period_ms);
    EXP3_PRINT("[FLOW] IPC: mq=%u/%u max-batch=%u  mb=%u max-batch=%u  "
               "evt=0x%x  ir-mtx=%s  state-mtx=%s\r\n",
               (unsigned)s.pir_msg_cnt, (unsigned)s.env_msg_cnt,
               (unsigned)s.mq_batch_max, (unsigned)s.cmd_cnt,
               (unsigned)s.mb_batch_max, (unsigned)s.evt_bits,
               "held-on-demand", "held-on-demand");
    EXP3_PRINT("[FLOW] relay: lux=%u thresholds=%u/%u state=%s\r\n",
               (unsigned)s.lux, (unsigned)EXP3_RELAY_ON_LUX,
               (unsigned)EXP3_RELAY_OFF_LUX, s.relay_on ? "ON" : "OFF");
}
MSH_CMD_EXPORT(flow, print thread blocking points and IPC usage);

static void bench(int argc, char **argv)
{
    exp3_state_t s;
    rt_uint32_t  avg;
    (void)argc; (void)argv;

    snapshot(&s);
    avg = s.lat_cnt ? (s.lat_sum / s.lat_cnt) : 0u;

    EXP3_PRINT("[BENCH] wake: pir=%u ctrl=%u relay=%u env=%u display=%u\r\n",
               (unsigned)s.wake_pir, (unsigned)s.wake_ctrl,
               (unsigned)s.wake_relay, (unsigned)s.wake_env,
               (unsigned)s.wake_display);
    EXP3_PRINT("[BENCH] msg latency ms: min=%u max=%u avg=%u samples=%u\r\n",
               (unsigned)(s.lat_cnt ? s.lat_min : 0u),
               (unsigned)s.lat_max, (unsigned)avg, (unsigned)s.lat_cnt);
    EXP3_PRINT("[BENCH] queue max-batch=%u  mailbox max-batch=%u  "
               "pir=%u env=%u  cmd=%u  ir-frames=%u\r\n",
               (unsigned)s.mq_batch_max, (unsigned)s.mb_batch_max,
               (unsigned)s.pir_msg_cnt, (unsigned)s.env_msg_cnt,
               (unsigned)s.cmd_cnt, (unsigned)s.ac_cnt);
}
MSH_CMD_EXPORT(bench, print scheduling and IPC statistics);

static void pins(int argc, char **argv)
{
    (void)argc; (void)argv;
    EXP3_PRINT("[PINS] PIR=%d DHT11=%d LDR=%d(ADC1_CH%d) RELAY=%d SERVO=%d FAN=%d\r\n",
               (int)HCSR501_PIN, (int)DHT11_PIN, (int)LDR_PIN, (int)LDR_ADC_CHANNEL,
               (int)RELAY_PIN, (int)SERVO_PIN, (int)FAN_PWM_PIN);
    EXP3_PRINT("[PINS] IR05T device=%s @%d-8N1 (TX/RX from rtconfig.h: 18/19)\r\n",
               IRTRANS_DEV_NAME, (int)IRTRANS_BAUDRATE);
    EXP3_PRINT("[PINS] LEDC: pwm=T0/GPIO22  servo=T1/GPIO15  fan=T2/GPIO20\r\n");
}
MSH_CMD_EXPORT(pins, print compiled-in GPIO assignment);

static void report(int argc, char **argv)
{
    long sec;

    if (argc < 2)
    {
        EXP3_PRINT("report period: %u ms (usage: report <seconds 1-60>)\r\n",
                   (unsigned)g_report_period_ms);
        return;
    }
    sec = strtol(argv[1], RT_NULL, 10);
    if ((sec < 1) || (sec > 60))
    {
        EXP3_PRINT("seconds out of range (1-60)\r\n");
        return;
    }
    g_report_period_ms = (rt_uint32_t)sec * 1000u;
    EXP3_PRINT("[CMD] report period = %u s (effective on next display wake)\r\n",
               (unsigned)sec);
}
MSH_CMD_EXPORT(report, set display refresh period in seconds);
