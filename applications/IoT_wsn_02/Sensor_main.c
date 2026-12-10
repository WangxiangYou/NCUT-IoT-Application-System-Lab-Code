/*****************************************************************************
 *  IoT_wsn_02 —— 传感器综合实验:PC 串口获取传感器信息 / 下发命令控制
 *
 *  硬件接线(ESP32-C6, 均为 3.3V 逻辑):
 *    HC-SR501 人体红外  : VCC->3.3V  GND->GND  OUT->GPIO21  (双边沿外部中断)
 *    光敏电阻模块(5516): VCC->3.3V  GND->GND  AO->GPIO5     (ADC1 通道5, DO 悬空)
 *    SG90 舵机          : 信号->GPIO15 (50Hz PWM; 电源建议外部 5V, 必须共地)
 *    PC 通信            : 板载 USB 串口 = UART0(TX=GPIO16, RX=GPIO17, 115200-8N1)
 *
 *  通信方式:
 *    UART0 即 FinSH 控制台(RT_CONSOLE_DEVICE_NAME="uart0"), PC 用串口助手
 *    连上后直接输入 msh 命令即可(自动回显, 支持 Tab 补全, help 可查看全部命令)。
 *
 *  命令一览:
 *    sensor              打印全部传感器状态(PIR / 光照 / 舵机 / 上报配置)
 *    pir                 打印人体红外详细状态(电平/边沿计数/最近触发时刻)
 *    lux                 打印光照详细状态(ADC原始值/电压/阻值/Lux)
 *    servo <0-180>       舵机转到指定整数角度, 如: servo 90
 *    rpt <on|off> [ms]   自动上报开关与周期(默认 on, 2000ms)
 *
 *  输出格式(单行, 便于上位机解析):
 *    [RPT] pir=1 lux=123 adc=2048 mv=1556 servo=90    —— 周期自动上报
 *    [PIE] pir=1 @123456ms edges=7                    —— 人体事件(中断即时上报)
 *    [SNR]/[CMD]/[INIT]                                —— 查询应答/命令应答/初始化
 *
 *  架构说明(解耦):
 *    本文件只负责: 初始化编排 + 两条后台线程 + msh 命令解析。
 *    三个驱动模块完全独立, 仅依赖 RT-Thread 官方接口, 互相不感知:
 *      drv_hcsr501 : 官方 pin 接口(输入 + 外部中断)
 *      drv_ldr     : 官方 adc 接口(采集 + Lux 换算)
 *      drv_servo   : 官方 pwm 设备接口(rt_device_pwm_register + rt_pwm_*)
 *    人体事件链路: GPIO 中断(记录时间戳) -> 信号量 -> 事件线程打印,
 *    中断只做最小工作, 实时性与输出解耦。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <stdlib.h>                          /* atoi/atol */
#include <string.h>                          /* strcmp */
#include "drv_hcsr501.h"
#include "drv_ldr.h"
#include "drv_servo.h"

/* ---------------- 自动上报线程配置 ---------------- */
#define RPT_DEFAULT_MS     2000u              /* 默认自动上报周期 */
#define RPT_MIN_MS         100u                /* 周期下限(防刷屏) */
#define RPT_MAX_MS         60000u              /* 周期上限 */
#define RPT_THREAD_STACK   2048
#define RPT_THREAD_PRIO    20                  /* 周期上报: 低优先级后台任务 */
#define PIE_THREAD_STACK   1024
#define PIE_THREAD_PRIO    10                  /* 人体事件: 较高优先级即时响应 */

static volatile rt_bool_t   s_rpt_on = RT_TRUE;   /* 自动上报开关 */
static volatile rt_uint32_t s_rpt_ms = RPT_DEFAULT_MS;

/*****************************************************************************
 *                          查询打印(命令与上报线程共用)
 *****************************************************************************/

/* 光照详细行: [SNR] LDR: adc=.. mv=.. r=..ohm lux=.. (valid) */
static void ldr_print(void)
{
    ldr_data_t d;

    if (ldr_read(&d) != RT_EOK)
    {
        rt_kprintf("[SNR] LDR: read fail (adc not ready?)\r\n");
        return;
    }
    if (d.valid)
    {
        rt_kprintf("[SNR] LDR: adc=%u mv=%u r=%uohm lux=%u (valid)\r\n",
                   (unsigned)d.raw, (unsigned)d.mv,
                   (unsigned)d.r_ohm, (unsigned)d.lux);
    }
    else
    {
        rt_kprintf("[SNR] LDR: adc=%u mv=%u lux=-- (out of range)\r\n",
                   (unsigned)d.raw, (unsigned)d.mv);
    }
}

/* 人体红外详细行 */
static void pir_print(void)
{
    int lvl = hcsr501_get_level();

    rt_kprintf("[SNR] PIR: level=%d (%s) edges=%u last_rise=%ums last_fall=%ums\r\n",
               lvl, lvl ? "MOTION" : "idle",
               (unsigned)hcsr501_edge_count(),
               (unsigned)hcsr501_last_rise_ms(),
               (unsigned)hcsr501_last_fall_ms());
}

/* 全部状态一次打印(sensor 命令) */
static void sensor_print_all(void)
{
    pir_print();
    ldr_print();
    rt_kprintf("[SNR] SERVO: angle=%ddeg pulse=%uns pin=GPIO%d\r\n",
               servo_get_angle(), (unsigned)servo_get_pulse(), SERVO_PIN);
    rt_kprintf("[SNR] RPT: auto report %s, period=%ums\r\n",
               s_rpt_on ? "ON" : "OFF", (unsigned)s_rpt_ms);
}

/* 周期上报单行(格式固定, 便于上位机按 ' ' 与 '=' 解析) */
static void report_line(void)
{
    ldr_data_t d;

    rt_memset(&d, 0, sizeof(d));
    (void)ldr_read(&d);                       /* ADC 未就绪时 d 保持全 0 */

    rt_kprintf("[RPT] pir=%d lux=%u adc=%u mv=%u servo=%d\r\n",
               hcsr501_get_level(),
               d.valid ? (unsigned)d.lux : 0u,
               (unsigned)d.raw, (unsigned)d.mv, servo_get_angle());
}

/*****************************************************************************
 *                          后台线程
 *****************************************************************************/

/* 人体事件线程: 由 PIR 中断经信号量唤醒, 中断后即时打印(不在中断里打印) */
static void pir_event_thread(void *param)
{
    (void)param;
    for (;;)
    {
        if (hcsr501_wait_event(RT_WAITING_FOREVER) == RT_EOK)
        {
            rt_kprintf("[PIE] pir=%d @%ums edges=%u\r\n",
                       hcsr501_get_level(),
                       (unsigned)hcsr501_last_edge_ms(),
                       (unsigned)hcsr501_edge_count());
        }
    }
}

/* 周期自动上报线程 */
static void report_thread(void *param)
{
    (void)param;
    for (;;)
    {
        rt_thread_mdelay(s_rpt_ms);
        if (s_rpt_on)
        {
            report_line();
        }
    }
}

/*****************************************************************************
 *                          msh 命令(PC 串口助手直接输入)
 *****************************************************************************/

static void sensor(int argc, char **argv)
{
    (void)argc; (void)argv;
    sensor_print_all();
}
MSH_CMD_EXPORT(sensor, print all sensors status);

static void pir(int argc, char **argv)
{
    (void)argc; (void)argv;
    pir_print();
}
MSH_CMD_EXPORT(pir, print PIR motion status);

static void lux(int argc, char **argv)
{
    (void)argc; (void)argv;
    ldr_print();
}
MSH_CMD_EXPORT(lux, print light sensor status (ADC/mV/Lux));

static void servo(int argc, char **argv)
{
    int angle;

    if (argc < 2)
    {
        rt_kprintf("[SNR] SERVO: angle=%ddeg (usage: servo <0-180>)\r\n",
                   servo_get_angle());
        return;
    }

    angle = atoi(argv[1]);
    if (angle < SERVO_ANGLE_MIN || angle > SERVO_ANGLE_MAX)
    {
        rt_kprintf("[CMD] ERR: angle %d out of range %d..%d\r\n",
                   angle, SERVO_ANGLE_MIN, SERVO_ANGLE_MAX);
        return;
    }

    if (servo_set_angle(angle) == RT_EOK)
    {
        rt_kprintf("[CMD] servo -> %ddeg (pulse=%uns)\r\n",
                   angle, (unsigned)servo_get_pulse());
    }
    else
    {
        rt_kprintf("[CMD] ERR: servo set failed (not init?)\r\n");
    }
}
MSH_CMD_EXPORT(servo, set servo angle: servo <0-180>);

static void rpt(int argc, char **argv)
{
    long ms;

    if (argc < 2)
    {
        rt_kprintf("[SNR] RPT: auto report %s, period=%ums (usage: rpt <on|off> [ms])\r\n",
                   s_rpt_on ? "ON" : "OFF", (unsigned)s_rpt_ms);
        return;
    }

    if (strcmp(argv[1], "on") == 0)
    {
        if (argc >= 3)
        {
            ms = atol(argv[2]);
            if (ms < (long)RPT_MIN_MS) ms = RPT_MIN_MS;
            if (ms > (long)RPT_MAX_MS) ms = RPT_MAX_MS;
            s_rpt_ms = (rt_uint32_t)ms;
        }
        s_rpt_on = RT_TRUE;
        rt_kprintf("[CMD] auto report ON, period=%ums\r\n", (unsigned)s_rpt_ms);
    }
    else if (strcmp(argv[1], "off") == 0)
    {
        s_rpt_on = RT_FALSE;
        rt_kprintf("[CMD] auto report OFF\r\n");
    }
    else
    {
        rt_kprintf("[CMD] ERR: usage: rpt <on|off> [ms]\r\n");
    }
}
MSH_CMD_EXPORT(rpt, auto report control: rpt <on|off> [ms]);

/*****************************************************************************
 *  入口: 初始化编排 + 启动后台线程
 *  各驱动独立初始化: 任一失败只影响对应传感器, 不阻塞其他功能
 *****************************************************************************/
int main(void)
{
    rt_thread_t tid;
    rt_err_t    err;

    rt_kprintf("\r\n");
    rt_kprintf("=== IoT_wsn_02 sensor experiment: PIR + LDR + Servo ===\r\n");
    rt_kprintf("pins: PIR=GPIO%d  LDR-AO=GPIO%d  SERVO=GPIO%d  console=uart0\r\n",
               HCSR501_PIN, LDR_PIN, SERVO_PIN);
    rt_kprintf("commands: sensor | pir | lux | servo <0-180> | rpt <on|off> [ms]\r\n");

    /* 舵机: 注册官方 PWM 设备 "servo" 并定位到 90° */
    err = servo_init();
    rt_kprintf("[INIT] servo %s: pwm device \"%s\" on GPIO%d\r\n",
               (err == RT_EOK) ? "ok" : "FAIL", SERVO_DEV_NAME, SERVO_PIN);

    /* 光敏: 官方 ADC 设备 "adc", 通道 5(GPIO5) */
    err = ldr_init();
    rt_kprintf("[INIT] ldr %s: adc ch%d on GPIO%d\r\n",
               (err == RT_EOK) ? "ok" : "FAIL", LDR_ADC_CHANNEL, LDR_PIN);

    /* 人体红外: GPIO4 双边沿中断 */
    err = hcsr501_init();
    rt_kprintf("[INIT] pir %s: GPIO%d both-edge irq\r\n",
               (err == RT_EOK) ? "ok" : "FAIL", HCSR501_PIN);

    /* 事件线程仅在 PIR 就绪时启动(避免初始化失败时空转) */
    if (err == RT_EOK)
    {
        tid = rt_thread_create("pirevt", pir_event_thread, RT_NULL,
                               PIE_THREAD_STACK, PIE_THREAD_PRIO, 10);
        if (tid != RT_NULL)
        {
            rt_thread_startup(tid);
        }
    }

    /* 周期自动上报线程 */
    tid = rt_thread_create("snr_rpt", report_thread, RT_NULL,
                           RPT_THREAD_STACK, RPT_THREAD_PRIO, 10);
    if (tid != RT_NULL)
    {
        rt_thread_startup(tid);
    }

    return 0;   /* 主线程结束: 业务逻辑运行于后台线程与 msh 命令 */
}
