/*****************************************************************************
 * 板载 RGB LED（WS2812B, GPIO8）—— RMT 硬件驱动实现
 *
 * 历史：初版用裸 GPIO + nop 忙等产生 WS2812B 的单线时序（照抄 blink.TXT），
 *   2026-11-16 探针实测该方案在本 RT-Thread 固件下恒亮一个颜色、无法熄灭。
 *   根因：单线协议靠脉宽区分 0/1（±150 ns 精度），rt_thread 调度 + gpio_set_level
 *   函数调用开销 + Flash 等待周期叠加，使软件波形偏移，24 bit 全被解成 1（白色）。
 *   裸机例程 blink.TXT 当年能过，是因为没有 OS 调度与额外调用层。
 *
 * 现方案：改用 ESP-IDF 的 led_strip（底层 rmt_tx 硬件产生波形），与社区
 *   h4fide/ESP32-C6-RGB-LED-Control（Adafruit_NeoPixel）及工程内已验证的
 *   wsn_04_TPSN/13_RGB_LED 例程同源。波形由 RMT 外设产生，不受调度/主频影响。
 *   led_strip_rmt_refresh() 内部 rmt_tx_wait_all_done(-1) 同步等待完成。
 *
 * 对外 API 保持不变（drv_rgb.h 不含 ESP-IDF 类型）。
 *****************************************************************************/
#include <rtthread.h>
#include "led_strip.h"
#include "drv_rgb.h"

static led_strip_handle_t s_strip   = RT_NULL;
static rt_bool_t          s_ready   = RT_FALSE;
static int                s_last_shown = -1;   /* 上次档位 0/1/2，-1=未初始化 */
static int                s_last_rssi  = -1;   /* 上次 RSSI 亮度，-1=未显示 */

rt_err_t rgb_init(void)
{
    led_strip_config_t strip_config = {
        .strip_gpio_num = RGB_LED_PIN,
        .max_leds       = 1,
    };
    led_strip_rmt_config_t rmt_config = {
        .resolution_hz  = 10 * 1000 * 1000,
        .flags.with_dma = false,
    };
    esp_err_t err;

    err = led_strip_new_rmt_device(&strip_config, &rmt_config, &s_strip);
    if (err != ESP_OK)
    {
        rt_kprintf("[RGB] led_strip init failed: 0x%x\r\n", (unsigned)err);
        s_ready = RT_FALSE;
        return -RT_ERROR;
    }
    led_strip_clear(s_strip);
    s_ready = RT_TRUE;
    s_last_shown = -1;
    return RT_EOK;
}

/* grb 三元组按 RMT 的 (red, green, blue) 顺序写入 */
static void rgb_write(uint8_t r, uint8_t g, uint8_t b)
{
    if (!s_ready)
    {
        return;
    }
    led_strip_set_pixel(s_strip, 0, r, g, b);
    led_strip_refresh(s_strip);
}

void rgb_off(void)
{
    s_last_shown = -1;
    s_last_rssi  = -1;
    if (s_ready)
    {
        led_strip_clear(s_strip);
    }
}

void rgb_show_client_count(int clients)
{
    int level = (clients <= 0) ? 0 : ((clients == 1) ? 1 : 2);

    if (!s_ready || level == s_last_shown)
    {
        return;                 /* 未就绪或颜色未变，不重复刷新 */
    }
    s_last_shown = level;
    s_last_rssi  = -1;      /* 灯已改为表示客户端数，RSSI 缓存作废 */

    if (level == 0)
    {
        rgb_write(RGB_LED_BRIGHTNESS, 0, 0);              /* 红：0 个客户端 */
    }
    else if (level == 1)
    {
        rgb_write(0, RGB_LED_BRIGHTNESS, 0);              /* 绿：1 个 */
    }
    else
    {
        rgb_write(0, 0, RGB_LED_BRIGHTNESS);              /* 蓝：>=2 个 */
    }
}

/* STA 模式：亮度 = 信号强度。颜色固定绿色，避免"颜色+亮度"双编码说不清。 */
void rgb_show_rssi(int rssi)
{
    int level;

    if (rssi >= -50)
    {
        level = RGB_LED_BRIGHTNESS;                       /* 强信号：满亮 */
    }
    else if (rssi <= -90)
    {
        level = RGB_RSSI_MIN_BRIGHT;                      /* 极弱：下限亮度 */
    }
    else
    {
        /* -90..-50 线性映射到 MIN..MAX；整数运算，避免浮点 */
        level = RGB_RSSI_MIN_BRIGHT +
                (rssi + 90) * (RGB_LED_BRIGHTNESS - RGB_RSSI_MIN_BRIGHT) / 40;
    }

    if (!s_ready || (level - s_last_rssi <= 1 && s_last_rssi - level <= 1))
    {
        return;                 /* 未就绪，或亮度变化不足 2 级：不刷新防闪烁 */
    }
    s_last_rssi  = level;
    s_last_shown = -1;          /* 灯已改为表示 RSSI，客户端数缓存作废 */
    rgb_write(0, (uint8_t)level, 0);
}
