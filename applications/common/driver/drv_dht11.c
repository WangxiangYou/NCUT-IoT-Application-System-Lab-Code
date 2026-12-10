/*****************************************************************************
 *  DHT11 温湿度传感器驱动 —— 实现文件
 *
 *  === 为什么不用官方 us 级延时接口 ===
 *  本 BSP 的 rt_hw_us_delay() 只是 src/kservice.c 里的 weak 空实现(仅打警告, 不延时);
 *  ets_delay_us(1) 单次调用量子实测约 190us, 而 DHT11 数据位只有 26~28us / 70us;
 *  ESP32-C6 无 cycle CSR(csrr 0xc00 非法指令 panic), esp_timer 未链接。
 *  故沿用工程已验证的做法: 启动时用 100ms 忙等窗口校准"每微秒迭代数",
 *  之后电平等待与位宽测量全部按迭代计数(粒度约 100ns), 粗延时才用 ets_delay_us。
 *
 *  === 为什么不是固定读 40 位 ===
 *  本板实测该 DHT11 应答段只含 80us 低电平(缺标准 80us 高应答), 等待"应答高"
 *  实际等到的是第 1 位数据高电平 -> 帧头缺 1 位; 帧末还有 110~140us 长低电平
 *  结束标记(>100us 等待超时) -> 只测得 39 个窗口。固定 40 位解码会整体错位,
 *  读出的湿度/温度恰为真实值 2 倍。故先记录窗口序列, 再做"帧头/帧尾补位枚举
 *  + 严格校验和(sum==b4)"唯一选帧。
 *
 *  === 关于破例 ===
 *  位采样需要接近硬件的读取速度, 此处内部使用 ESP-IDF 的 gpio_get_level /
 *  gpio_set_pull_mode; 起始信号仍用官方 rt_pin_mode / rt_pin_write。
 *  该破例仅存在于本 .c 内, 头文件不含任何 ESP-IDF 依赖, 上层零感知。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include "driver/gpio.h"
#include "rom/ets_sys.h"
#include "drv_dht11.h"

#if DHT11_DEBUG
#define DHT11_LOG(...)  rt_kprintf(__VA_ARGS__)
#else
#define DHT11_LOG(...)
#endif

/* 内部时序参数(不属于对外配置, 改这里等于改协议实现) */
#define DHT11_WINDOWS       42       /* 采集窗口数: 40 位帧 + 前导/尾随余量 */
#define DHT11_BIT1_US       40       /* 高电平 >=40us 判为 1 */
#define DHT11_MAX_HI_US     110      /* 帧末空闲高电平判定阈值 */
#define DHT11_START_LOW_US  20000    /* 起始: 主机拉低 >18ms */
#define DHT11_START_HIGH_US 20       /* 起始: 释放后 20~40us */
#define DHT11_DEBOUNCE_MS   50       /* 相邻有效边沿最小间隔 */

static rt_uint32_t s_loops_per_us = 0;   /* 每微秒对应的忙等迭代数(运行时校准) */
static rt_bool_t   s_inited      = RT_FALSE;
static rt_uint32_t s_win_hi[DHT11_WINDOWS];
static rt_uint8_t  s_win_idle[DHT11_WINDOWS];   /* 1=高电平未在 max_hi 内落低 */

/*****************************************************************************
 * 校准循环与 wait/测量循环同构: 内层只做 GPIO 轮询 + 计数,
 * 用 100ms 窗口反推每微秒迭代数, 这样换主频/换优化等级都不用改常数。
 *****************************************************************************/
static void dht11_calibrate(void)
{
    volatile rt_uint32_t c = 0;
    rt_uint32_t t0 = rt_tick_get();
    rt_uint32_t deadline = t0 + (100 * RT_TICK_PER_SECOND) / 1000;   /* 100ms */
    rt_uint32_t tic = 0;

    do
    {
        for (int i = 0; i < 1000; i++)
        {
            (void)gpio_get_level((gpio_num_t)DHT11_PIN);
            c++;
        }
        tic = rt_tick_get();
    } while (tic < deadline);

    rt_uint32_t elapsed_ms = rt_tick_get() - t0;
    s_loops_per_us = (elapsed_ms != 0) ? (rt_uint32_t)(c / (elapsed_ms * 1000)) : 1;
    if (s_loops_per_us == 0)
    {
        s_loops_per_us = 1;
    }
}

/* 粗延时: 只用于 20ms 起始信号, 不参与 us 级位宽测量 */
static void dht11_delay_us(rt_uint32_t us)
{
    ets_delay_us(us);
}

/*****************************************************************************
 * 切换单总线方向, 并显式关闭本脚中断。
 *
 * 为什么需要: BSP 的 drivers/drv_gpio.c 把 gpio_config_t io_conf 做成文件级全局,
 * mcu_pin_attach_irq() 把 intr_type 设成 GPIO_INTR_ANYEDGE 后不会再复位; 之后任何
 * rt_pin_mode() 都会经 gpio_config() (libraries/driver/gpio/gpio.c:448) 把该脚的
 * 双边沿中断一并打开。DHT11 靠忙等测 26~70us 位宽, 中断抢占会打乱时序,
 * 导致严格校验和失败、读数全 0。官方文件按约定不改, 故在自己的驱动里兜底。
 *****************************************************************************/
static void dht11_pin_mode(rt_base_t mode)
{
    rt_pin_mode(DHT11_PIN, mode);
    rt_pin_irq_enable(DHT11_PIN, PIN_IRQ_DISABLE);
}

/* 忙等指定电平; 超时按校准迭代数计, 返回 0 成功 / -1 超时 */
static int dht11_wait_level(rt_uint32_t level, rt_uint32_t timeout_us)
{
    rt_uint32_t n = timeout_us * s_loops_per_us;

    while ((rt_uint32_t)gpio_get_level((gpio_num_t)DHT11_PIN) != level)
    {
        if (n-- == 0)
        {
            return -1;
        }
    }
    return 0;
}

/*****************************************************************************
 * 读一帧。返回 RT_EOK 表示 out 已填好(temp/humi/raw/valid)。
 * 时序: 主机拉低 >18ms -> DHT 应答 -> 40bit(每 bit 50us 低 + 26~28/70us 高) -> 校验和。
 *****************************************************************************/
static rt_err_t dht11_read_frame(dht11_data_t *out)
{
    rt_uint8_t  bits[5] = {0};
    int         wv[DHT11_WINDOWS];      /* 窗口 -> 位值(空闲窗=位 1) */
    int         n = 0;
    int         found = 0;
    rt_uint32_t th     = DHT11_BIT1_US   * s_loops_per_us;
    rt_uint32_t max_hi = DHT11_MAX_HI_US * s_loops_per_us;

    /* ---- 主机起始信号(官方 pin 接口) ---- */
    dht11_pin_mode(PIN_MODE_OUTPUT);
    rt_pin_write(DHT11_PIN, PIN_LOW);
    dht11_delay_us(DHT11_START_LOW_US);
    rt_pin_write(DHT11_PIN, PIN_HIGH);
    dht11_delay_us(DHT11_START_HIGH_US);
    dht11_pin_mode(PIN_MODE_INPUT);

    /* drv_gpio 的 PIN_MODE_INPUT 分支 pull_up_en=0, 外部 10K 上拉缺失时
       仍要能读出数据, 故额外使能芯片内部上拉(约 45K)兜底。 */
    gpio_set_pull_mode((gpio_num_t)DHT11_PIN, GPIO_PULLUP_ONLY);

    if (dht11_wait_level(0, 150) != 0)
    {
        DHT11_LOG("[DHT11] fail: resp-low - check wiring/power/10K pull-up\r\n");
        return -RT_ERROR;
    }
    if (dht11_wait_level(1, 150) != 0)
    {
        DHT11_LOG("[DHT11] fail: resp-high\r\n");
        return -RT_ERROR;
    }

    /* ---- 记录窗口序列, 不在这一步解码 ---- */
    for (n = 0; n < DHT11_WINDOWS; n++)
    {
        rt_uint32_t hi = 0;
        int idle = 1;

        if (dht11_wait_level(0, 100) != 0)   /* bit 起始低电平; 无 -> 传输结束 */
        {
            break;
        }
        if (dht11_wait_level(1, 100) != 0)   /* 上升沿 */
        {
            break;
        }
        while ((rt_uint32_t)gpio_get_level((gpio_num_t)DHT11_PIN) == 1)
        {
            if (++hi > max_hi)
            {
                idle = 1;
                break;
            }
            idle = 0;
        }
        s_win_hi[n] = hi;
        s_win_idle[n] = (rt_uint8_t)idle;
        if (idle)
        {
            break;                           /* 帧结束后的空闲高电平 */
        }
    }

    /* ---- 通用帧重构: 帧头/帧尾补位枚举, 严格校验和选帧 ---- */
    for (int i = 0; i < n; i++)
    {
        wv[i] = s_win_idle[i] ? 1 : (s_win_hi[i] >= th ? 1 : 0);
    }

    for (rt_uint32_t o = 0; o <= 2 && o < (rt_uint32_t)n && !found; o++)
    {
        int len = n - (int)o;

        for (int pad_low = 0; pad_low <= 2 && pad_low <= 40 - len; pad_low++)
        {
            int pad_high = 40 - len - pad_low;
            if (pad_high > 2)
            {
                continue;
            }
            for (int lv = 0; lv < (1 << pad_low); lv++)
            {
                for (int hv = 0; hv < (1 << pad_high); hv++)
                {
                    rt_uint8_t  cand[5] = {0};
                    int         k = 0;
                    rt_uint8_t  sum;

                    for (int p = 0; p < pad_low; p++, k++)          /* 帧头补位 */
                    {
                        if ((lv >> (pad_low - 1 - p)) & 1)
                        {
                            cand[k / 8] |= (rt_uint8_t)(1 << (7 - (k & 7)));
                        }
                    }
                    for (int i = 0; i < len; i++, k++)               /* 实测窗口 */
                    {
                        if (wv[o + i])
                        {
                            cand[k / 8] |= (rt_uint8_t)(1 << (7 - (k & 7)));
                        }
                    }
                    for (int p = 0; p < pad_high; p++, k++)          /* 帧尾补位 */
                    {
                        if ((hv >> (pad_high - 1 - p)) & 1)
                        {
                            cand[k / 8] |= (rt_uint8_t)(1 << (7 - (k & 7)));
                        }
                    }

                    sum = (rt_uint8_t)(cand[0] + cand[1] + cand[2] + cand[3]);
                    if (sum == cand[4])                              /* 严格校验和 */
                    {
                        rt_memcpy(bits, cand, sizeof(bits));
                        found = 1;
                        break;
                    }
                }
                if (found) break;
            }
            if (found) break;
        }
    }

    if (!found)
    {
        DHT11_LOG("[DHT11] fail: no aligned frame passes strict checksum (windows=%d)\r\n", n);
        return -RT_ERROR;
    }
    if (bits[0] == 0)       /* 湿度 0 是未接/总线抖动的典型特征 */
    {
        DHT11_LOG("[DHT11] fail: zero data\r\n");
        return -RT_ERROR;
    }

    rt_memcpy(out->raw, bits, sizeof(out->raw));
    out->valid = RT_TRUE;

#if DHT11_HALF_SCALE
    /* 本板已验证实现沿用的缩放: 实测该传感器输出为真实值 2 倍(克隆/半量程件)。
       换成标准 DHT11 后若读数偏小, 把 DHT11_HALF_SCALE 改成 0 即可, raw[] 始终原始。 */
    out->humi = (rt_int32_t)bits[0] / 2;
    out->temp = (rt_int32_t)bits[2] / 2;
#else
    out->humi = (rt_int32_t)bits[0];
    out->temp = (rt_int32_t)bits[2];
#endif
    return RT_EOK;
}

/*****************************************************************************
 * 对外: 初始化
 *****************************************************************************/
rt_err_t dht11_init(void)
{
    if (s_inited)
    {
        return RT_EOK;
    }

    dht11_pin_mode(PIN_MODE_INPUT);

    /* DHT11 上电后需约 1s 越过不稳定状态, 此期间不发任何指令。
       放在驱动内部而不是要求上层延时, 是为了让调用方拿起来就能用。 */
    rt_thread_mdelay(1000);

    dht11_calibrate();
    DHT11_LOG("[DHT11] calib: %u loops/us\r\n", s_loops_per_us);

    s_inited = RT_TRUE;
    return RT_EOK;
}

/*****************************************************************************
 * 对外: 采集一次(失败重试, 每次间隔 >=1s)
 *****************************************************************************/
rt_err_t dht11_read(dht11_data_t *out)
{
    if (!s_inited || out == RT_NULL)
    {
        return -RT_ERROR;
    }

    rt_memset(out, 0, sizeof(*out));

    for (int i = 0; i < DHT11_RETRY; i++)
    {
        if (dht11_read_frame(out) == RT_EOK)
        {
            return RT_EOK;
        }
        /* DHT11 两次采样间隔须 >=1s, 快速重试会让传感器进入沉默期 */
        if (i + 1 < DHT11_RETRY)
        {
            rt_thread_mdelay(DHT11_SAMPLE_GAP_MS);
        }
    }
    return -RT_ERROR;
}
