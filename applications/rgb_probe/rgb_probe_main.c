/*****************************************************************************
 *  RGB 驱动层探针固件（2026-11-16）—— 单文件、双实现对比
 *
 *  目的：实验四里 RGB 恒为白色、切 STA 不灭灯。白色 = WS2812B 把 24 bit
 *  全解成 1，代码里从未发过 R=G=B 的帧，故怀疑"帧从未被正确锁存"。
 *  但实验四有 WiFi / 事件重复 / 6 线程干扰，无法隔离。本固件借用实验一
 *  的干净环境（只有本 main + 系统线程），把两套驱动放在同一固件里对比：
 *
 *    A 版 RAW  = 逐字照抄 applications/01_blink_LED/blink.TXT
 *                （用户亲手烧录、确认能显示红蓝的唯一基线）
 *    B 版 CUR  = 逐字照抄 applications/common/drv_rgb.c
 *                （实验四当前在用的实现，现场报白色）
 *
 *  上电自动循环：A 红→绿→蓝→灭，B 红→绿→蓝→灭，每档 2 s，循环。
 *  每档切换前串口打印 "[RAW] red" / "[CUR] red"，用灯色对着日志看。
 *
 *  判别表（一次烧录即可定性）：
 *    A 正常 / B 白  -> drv_rgb.c 三处改动之一引入，回归 blink.TXT 基线
 *    A 白   / B 白  -> 与代码无关，查硬件：GPIO8 接线 / 灯珠型号 / 供电
 *    A 正常 / B 正常 -> 驱动层无罪，问题在实验四应用层（事件计数/调用时机）
 *
 *  msh 命令（可选，手动定点验证）：
 *    rgb <raw|cur> <off|red|green|blue|white>
 *    rgb cycle    重启自动循环
 *    rgb stop     熄灭并停止自动循环
 *
 *  注意：本固件只用于诊断，诊断完把 applications/SConscript 的开关切回
 *        using_app_IoT_wsn_04_WiFi=1 / using_app_rgb_probe=0 重新编译。
 *****************************************************************************/
#include <rtthread.h>
#include <rthw.h>
#include <rtdevice.h>
#include <stdint.h>
#include <string.h>

#include "driver/gpio.h"
#include "led_strip.h"       /* 社区 + 工程 TPSN 例程验证过的 RMT 驱动 */

#define PROBE_RGB_PIN        8
#define PROBE_BRIGHTNESS    30       /* 与 drv_rgb.c 相同，低亮度 */
#define PROBE_HOLD_MS       2000

/* ===========================================================================
 * A 版 RAW —— 逐字照抄 01_blink_LED/blink.TXT，不关中断、pull_down=1、RES=253
 * =========================================================================== */
static inline void raw_delay_25ns(void)
{
    __asm__ volatile ("nop");
    __asm__ volatile ("nop");
    __asm__ volatile ("nop");
    __asm__ volatile ("nop");
}

static void raw_delay_400ns(void)
{
    uint8_t i;
    for (i = 10; i > 0; i--)
    {
        raw_delay_25ns();
    }
}

static void raw_delay_800ns(void)
{
    uint8_t i;
    for (i = 25; i > 0; i--)
    {
        raw_delay_25ns();
    }
}

static void raw_send_bit(int one)
{
    gpio_set_level(PROBE_RGB_PIN, 1);
    if (one)
    {
        raw_delay_800ns();
        gpio_set_level(PROBE_RGB_PIN, 0);
        raw_delay_400ns();
    }
    else
    {
        raw_delay_400ns();
        gpio_set_level(PROBE_RGB_PIN, 0);
        raw_delay_800ns();
    }
}

static void raw_send_byte(uint8_t data)
{
    uint8_t i;
    for (i = 8; i > 0; i--)
    {
        raw_send_bit((data & 0x80) ? 1 : 0);
        data <<= 1;
    }
}

/* blink.TXT 的 RGB_Reset：253 x delay_800ns ≈ 276 us */
static void raw_reset(void)
{
    uint8_t i;
    gpio_set_level(PROBE_RGB_PIN, 0);
    for (i = 253; i > 0; i--)
    {
        raw_delay_800ns();
    }
}

static void raw_show(uint8_t g, uint8_t r, uint8_t b)
{
    raw_send_byte(g);
    raw_send_byte(r);
    raw_send_byte(b);
    raw_reset();
}

static void raw_gpio_init(void)
{
    gpio_config_t io_conf;

    rt_memset(&io_conf, 0, sizeof(io_conf));
    io_conf.intr_type     = GPIO_INTR_DISABLE;
    io_conf.mode          = GPIO_MODE_OUTPUT;
    io_conf.pin_bit_mask  = (1ULL << PROBE_RGB_PIN);
    io_conf.pull_down_en  = 1;      /* blink.TXT 原版 = 1 */
    io_conf.pull_up_en    = 0;
    gpio_config(&io_conf);
    gpio_set_level(PROBE_RGB_PIN, 0);
}

/* ===========================================================================
 * B 版 RMT —— 社区 h4fide 仓库 + 工程 wsn_04_TPSN 验证过的硬件 RMT 方案
 *   用 led_strip 组件（底层 rmt_tx），波形由硬件产生，不受 OS 调度/主频影响。
 *   led_strip_rmt_refresh() 内部有 rmt_tx_wait_all_done(-1)，同步阻塞安全。
 * =========================================================================== */
static led_strip_handle_t s_rmt_strip = RT_NULL;
static rt_bool_t          s_rmt_ready = RT_FALSE;

/* 配置照抄工程内已验证的 wsn_04_TPSN/TimeSyncProvider_main.c:158-169 */
static void cur_gpio_init(void)
{
    led_strip_config_t strip_config = {
        .strip_gpio_num = PROBE_RGB_PIN,
        .max_leds       = 1,
    };
    led_strip_rmt_config_t rmt_config = {
        .resolution_hz      = 10 * 1000 * 1000,
        .flags.with_dma     = false,
    };
    esp_err_t err = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_rmt_strip);
    if (err != ESP_OK)
    {
        rt_kprintf("[RMT] led_strip_new_rmt_device failed: 0x%x\r\n", (unsigned)err);
        s_rmt_ready = RT_FALSE;
        return;
    }
    led_strip_clear(s_rmt_strip);
    s_rmt_ready = RT_TRUE;
    rt_kprintf("[RMT] init OK, GPIO=%d, 10MHz, WS2812/GRB\r\n", PROBE_RGB_PIN);
}

/* 参数 (g,r,b) 与 A 版保持一致；set_pixel 的顺序是 (red,green,blue) */
static void cur_show(uint8_t g, uint8_t r, uint8_t b)
{
    if (!s_rmt_ready)
    {
        return;
    }
    led_strip_set_pixel(s_rmt_strip, 0, r, g, b);
    led_strip_refresh(s_rmt_strip);
}

/* ===========================================================================
 * 统一调色与调度
 * =========================================================================== */
enum { PROBE_OFF = 0, PROBE_RED, PROBE_GREEN, PROBE_BLUE, PROBE_WHITE };

static const char *impl_name(int cur)
{
    return cur ? "CUR" : "RAW";
}

static const char *color_name(int color)
{
    switch (color)
    {
    case PROBE_RED:   return "red";
    case PROBE_GREEN: return "green";
    case PROBE_BLUE:  return "blue";
    case PROBE_WHITE: return "white";
    default:          return "off";
    }
}

/* 一次发一帧。
 * 自动循环只跑 RMT（B 版），strip 句柄创建一次后用 s_rmt_ready 守卫复用。
 * 裸 nop（A 版）已在上一轮日志中确认恒白，本轮不再自动交替，避免 RMT channel
 * 与裸 GPIO 反复争抢 GPIO8。A 版保留为手动命令 rgb raw <color>，供回看对照。 */
static void probe_emit(int cur, int color)
{
    uint8_t g = 0, r = 0, b = 0;

    switch (color)
    {
    case PROBE_RED:   r = PROBE_BRIGHTNESS;                       break;
    case PROBE_GREEN: g = PROBE_BRIGHTNESS;                       break;
    case PROBE_BLUE:  b = PROBE_BRIGHTNESS;                       break;
    case PROBE_WHITE: g = r = b = PROBE_BRIGHTNESS;                break;
    default:          g = r = b = 0;                              break;
    }

    if (cur)
    {
        if (!s_rmt_ready)
        {
            cur_gpio_init();
        }
        cur_show(g, r, b);
    }
    else
    {
        /* 手动切到裸 GPIO：先释放 RMT 通道，避免资源占用 */
        if (s_rmt_ready)
        {
            led_strip_del(s_rmt_strip);
            s_rmt_strip = RT_NULL;
            s_rmt_ready = RT_FALSE;
        }
        raw_gpio_init();
        raw_show(g, r, b);
    }
}

static volatile rt_bool_t s_auto = RT_TRUE;

static void probe_thread_entry(void *param)
{
    int impl, color;

    (void)param;

    rt_thread_mdelay(1000);   /* 等串口稳定，避免 banner 被启动日志淹没 */
    rt_kprintf("\n========== RGB PROBE (RMT verification) ==========\n");
    rt_kprintf("AUTO loop = RMT driver (led_strip, same as h4fide / TPSN):\n");
    rt_kprintf("  red -> green -> blue -> white -> off, 2s each\n");
    rt_kprintf("Expect: correct colors. If still one color -> hardware/wiring.\n");
    rt_kprintf("Manual A(blink.TXT bit-bang) for comparison: rgb raw <color>\n");
    rt_kprintf("Manual B(RMT): rgb cur <color>   stop: rgb stop\n");
    rt_kprintf("===================================================\n\n");

    while (1)
    {
        /* 自动循环只跑 RMT（cur=1），句柄只建一次、循环内复用 */
        for (color = PROBE_RED; color <= PROBE_WHITE && s_auto; color++)
        {
            rt_kprintf("[RMT] %s\n", color_name(color));
            probe_emit(1, color);
            rt_thread_mdelay(PROBE_HOLD_MS);
        }
        if (!s_auto) continue;
        rt_kprintf("[RMT] off\n");
        probe_emit(1, PROBE_OFF);
        rt_thread_mdelay(500);
    }
}

static void rgb(int argc, char **argv)
{
    int cur = 0;
    int color = PROBE_RED;

    if (argc < 3)
    {
        rt_kprintf("usage: rgb <raw|cur> <off|red|green|blue|white>\n");
        rt_kprintf("       rgb cycle  - resume auto loop\n");
        rt_kprintf("       rgb stop   - turn off and stop auto loop\n");
        return;
    }

    if (rt_strcmp(argv[1], "cycle") == 0)
    {
        s_auto = RT_TRUE;
        rt_kprintf("[PROBE] auto loop resumed\n");
        return;
    }
    if (rt_strcmp(argv[1], "stop") == 0)
    {
        s_auto = RT_FALSE;
        probe_emit(0, PROBE_OFF);
        rt_kprintf("[PROBE] stopped, LED off\n");
        return;
    }

    cur = (rt_strcmp(argv[1], "cur") == 0) ? 1 : 0;

    if      (rt_strcmp(argv[2], "off")   == 0) color = PROBE_OFF;
    else if (rt_strcmp(argv[2], "red")   == 0) color = PROBE_RED;
    else if (rt_strcmp(argv[2], "green") == 0) color = PROBE_GREEN;
    else if (rt_strcmp(argv[2], "blue")  == 0) color = PROBE_BLUE;
    else if (rt_strcmp(argv[2], "white") == 0) color = PROBE_WHITE;
    else
    {
        rt_kprintf("unknown color: %s\n", argv[2]);
        return;
    }

    s_auto = RT_FALSE;   /* 手动定点验证时暂停自动循环 */
    rt_kprintf("[%s] %s (manual)\n", impl_name(cur), color_name(color));
    probe_emit(cur, color);
}
MSH_CMD_EXPORT(rgb, RGB driver probe: rgb <raw|cur> <off|red|green|blue|white>);

/* RT-Thread 的 main_thread_entry 需要一个 main() 作为入口（见 src/components.c）。
 * 本固件只有一个 main：直接在这里跑自动循环；msh 命令仍由 rgb() 提供。 */
void main(void)
{
    probe_thread_entry(RT_NULL);
    /* 正常不会返回：probe_thread_entry 内部是 while(1) */
}
