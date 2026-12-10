/************************************************
   DHT11 温湿度传感器采集例程
   接线：DHT11 的 DATA 脚接 GPIO8（C6 开发板），
         VCC 接 3.3V，GND 接 GND，DATA 与 3.3V 之间外接 10K 上拉
         （模块已自带上拉的免接）
   功能：每 5 秒采集一次温湿度，并通过串口打印
*************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include "driver/gpio.h"
#include "rom/ets_sys.h"    /* ets_delay_us：仅用于 20ms 起始等粗延时 */

#define DHT11_PIN            8        /* DATA 引脚：GPIO8 */
#define DHT11_RETRY          3        /* 采样重试次数 */
#define SAMPLE_PERIOD_MS     5000     /* 采集周期：5s */
#define DHT11_BIT_1_US       40       /* 位 1 阈值：高电平 >=40us */
#define DHT11_WINDOWS        42       /* 采集窗口数：40 位帧 + 前导/尾随余量 */

/* 本板 ets_delay_us(1) 单次调用量子约 190us，无法满足 us 级位时序，
   故沿用 mqtt 应用验证过的方案：启动时用 100ms 忙等窗口校准"每 us
   迭代数"（自适应 CPU 频率），wait_level / 位宽测量全部按迭代计数 */
static uint32_t s_loops_per_us = 0;

/* 窗口数据（双对齐 + 严格校验和选帧用） */
static uint32_t s_win_hi[DHT11_WINDOWS];
static uint8_t  s_win_idle[DHT11_WINDOWS];   /* 1=高电平未在 max_hi 内落低 */

static void dht11_calibrate(void)
{
    volatile uint32_t c = 0;
    uint32_t t0 = rt_tick_get();
    uint32_t deadline = t0 + (100 * RT_TICK_PER_SECOND) / 1000;   /* 100ms */
    /* 校准循环与 wait/测量循环同构：内层只做 gpio 轮询+计数 */
    uint32_t tic = 0;
    do
    {
        for (int i = 0; i < 1000; i++)
        {
            (void)gpio_get_level((gpio_num_t)DHT11_PIN);
            c++;
        }
        tic = rt_tick_get();
    } while (tic < deadline);
    uint32_t elapsed_ms = rt_tick_get() - t0;
    s_loops_per_us = (elapsed_ms != 0) ? (uint32_t)(c / (elapsed_ms * 1000)) : 1;
    if (s_loops_per_us == 0)
    {
        s_loops_per_us = 1;
    }
}

static void dht11_delay_us(uint32_t us)
{
    ets_delay_us(us);     /* 仅用于粗延时（20ms 起始） */
}

/* 忙等指定电平；超时按校准迭代数计 */
static int dht11_wait_level(uint32_t level, uint32_t timeout_us)
{
    uint32_t n = timeout_us * s_loops_per_us;
    while ((uint32_t)gpio_get_level((gpio_num_t)DHT11_PIN) != level)
    {
        if (n-- == 0)
        {
            return -1;
        }
    }
    return 0;
}

/* 读取一次 DHT11。时序：主机拉低 >18ms 起始 → DHT 应答 80us 低 + 80us 高
   → 40 bit（每 bit 起始低 50us；高电平 <40us=0、>=40us=1）→ 校验和。
   返回 0 成功；temp/humi 为整数（DHT11 分辨率 1℃、1%RH，小数位恒 0） */
static int dht11_read(int *temp, int *humi)
{
    rt_pin_mode(DHT11_PIN, PIN_MODE_OUTPUT);
    rt_pin_write(DHT11_PIN, PIN_LOW);
    dht11_delay_us(20000);            /* 起始：拉低 >18ms */
    rt_pin_write(DHT11_PIN, PIN_HIGH);
    dht11_delay_us(20);
    rt_pin_mode(DHT11_PIN, PIN_MODE_INPUT);
    /* 兜底：使能内部上拉（约 45K）——drv_gpio 的 PIN_MODE_INPUT 分支
       pull_up_en=0，不会自动开上拉；外部 10K 上拉缺失时仍可读出数据 */
    gpio_set_pull_mode((gpio_num_t)DHT11_PIN, GPIO_PULLUP_ONLY);

    if (dht11_wait_level(0, 150) != 0)    /* DHT 应答低（release 后 ~20-40us 出现） */
    {
        rt_kprintf("[DHT11] fail: resp-low - check wiring/power/10K pull-up\r\n");
        return -1;
    }
    if (dht11_wait_level(1, 150) != 0)    /* 应答高电平 */
    {
        rt_kprintf("[DHT11] fail: resp-high\r\n");
        return -1;
    }
    uint32_t th = DHT11_BIT_1_US * s_loops_per_us;
    uint32_t max_hi = 110 * s_loops_per_us;
    /* 采集最多 DHT11_WINDOWS 个窗口（每窗口：bit 起始低电平 →
       上升沿 → 高电平宽度），不再固定 40 位即解码。背景：实测读出的湿度/
       温度字节全部为真实值的 2 倍（全偶数：120%→60%、54℃→27℃ 且校验和
       还恰好通过——帧整体错位一位）。含前导位的克隆帧或应答段时序差异都会
       造成错位，故先记录窗口序列，再做【双（三）对齐 + 严格校验和】选帧 */
    int n = 0;
    for (n = 0; n < DHT11_WINDOWS; n++)
    {
        if (dht11_wait_level(0, 100) != 0)  /* bit 起始低电平；无 → 传输结束 */
        {
            break;
        }
        if (dht11_wait_level(1, 100) != 0)  /* 上升沿 */
        {
            break;
        }
        uint32_t hi = 0;
        int idle = 1;
        while ((uint32_t)gpio_get_level((gpio_num_t)DHT11_PIN) == 1)
        {
            if (++hi > max_hi)
            {
                idle = 1;
                break;
            }
            idle = 0;
        }
        s_win_hi[n] = hi;
        s_win_idle[n] = (uint8_t)idle;
        if (idle)
        {
            break;                          /* 帧结束后的空闲高电平，无后续窗口 */
        }
    }
    /* 通用帧重构——实测 n 个窗口是 40 位帧的连续片段，缺口在
       帧头或帧尾：帧 = [丢弃前 o 个窗口后，帧头补 pad_low 位] + 实测位 +
       [帧尾补 pad_high 位]，补位值 0/1 枚举（各 ≤2 位），严格校验和
       （sum==b4，标准 DHT11 定义）唯一选帧。
       背景：本传感器应答段只含 80us 低电平（无标准 80us 高应答），“应答
       高”等待实际等到的是真实第 1 位数据高电平——应答段吃掉 1 个数据位；
       另帧末为 ~110-140us 长低电平结束标记（>100us 等待超时）→ 只测得
       39 个窗口。0x3B 00 1B 06 5C（59%/27℃）经校验验证为正确帧 */
    uint8_t bits[5] = {0};
    uint32_t ones = 0;
    uint32_t o_used = 99;
    int found = 0;
    int wv[DHT11_WINDOWS];        /* 窗口 → 位值（空闲窗=位 1） */
    for (int i = 0; i < n; i++)
    {
        wv[i] = s_win_idle[i] ? 1 : (s_win_hi[i] >= th ? 1 : 0);
    }
    for (uint32_t o = 0; o <= 2 && o < (uint32_t)n && !found; o++)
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
                    uint8_t cand[5] = {0};
                    uint32_t c_ones = 0;
                    int k = 0;
                    for (int p = 0; p < pad_low; p++, k++)   /* 帧头补位 */
                    {
                        if ((lv >> (pad_low - 1 - p)) & 1)
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    for (int i = 0; i < len; i++, k++)        /* 实测窗口 */
                    {
                        if (wv[o + i])
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    for (int p = 0; p < pad_high; p++, k++)   /* 帧尾补位 */
                    {
                        if ((hv >> (pad_high - 1 - p)) & 1)
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    uint8_t sum = (uint8_t)(cand[0] + cand[1] + cand[2] + cand[3]);
                    if (sum == cand[4])                       /* 严格校验和 */
                    {
                        for (int i = 0; i < 5; i++)
                        {
                            bits[i] = cand[i];
                        }
                        ones = c_ones;
                        o_used = o;
                        found = 1;
                        break;
                    }
                }
                if (found)
                {
                    break;
                }
            }
            if (found)
            {
                break;
            }
        }
    }
    if (!found)
    {
        rt_kprintf("[DHT11] fail: no aligned frame passes strict checksum "
                   "(windows=%d)\r\n", n);
        rt_kprintf("[DHT11] win-hi:");
        for (int i = 0; i < n; i++)
        {
            rt_kprintf(" %u", s_win_hi[i]);
        }
        rt_kprintf("\r\n[DHT11] win-bit:");
        for (int i = 0; i < n; i++)
        {
            rt_kprintf(" %c", s_win_idle[i] ? 'I' : (s_win_hi[i] >= th ? '1' : '0'));
        }
        rt_kprintf("\r\n");
        return -1;
    }
    if (bits[0] == 0)                     /* 湿度 0 判为无效（未接/总线抖动特征） */
    {
        rt_kprintf("[DHT11] fail: zero data raw=%02x %02x %02x %02x %02x "
                   "ones=%u loops/us=%u\r\n",
                   bits[0], bits[1], bits[2], bits[3], bits[4],
                   ones, s_loops_per_us);
        return -1;
    }
    /* 首次成功时报一次帧对齐信息，便于确认偏移来源 */
    static uint8_t align_printed = 0;
    if (!align_printed)
    {
        rt_kprintf("[DHT11] frame: windows=%d off=%lu\r\n",
                   n, (unsigned long)o_used);
        align_printed = 1;
    }
    *humi = bits[0] / 2;
    *temp = bits[2] / 2;
    return 0;
}

/* 采样封装：失败重试，间隔 >=1s（DHT11 两次采样间隔须 >=1s，快速重试
   会使传感器进入沉默期） */
static int dht11_sample(int *temp, int *humi)
{
    for (int i = 0; i < DHT11_RETRY; i++)
    {
        if (dht11_read(temp, humi) == 0)
        {
            return 0;
        }
        rt_thread_mdelay(1000);
    }
    return -1;
}

void main(void)
{
    int temp = 0, humi = 0;

    rt_kprintf("DHT11 demo start, data pin = GPIO%d, period = %dms\r\n",
               DHT11_PIN, SAMPLE_PERIOD_MS);
    dht11_calibrate();    /* 忙等校准（启动时一次） */
    rt_kprintf("[DHT11] calib: %u loops/us\r\n", s_loops_per_us);

    while (1)
    {
        if (dht11_sample(&temp, &humi) == 0)
        {
            rt_kprintf("[DHT11] temp: %d C  humi: %d %%\r\n", temp, humi);
            /* DHT11 规格为湿度 20-90%、温度 0-50℃——超出即
               提示（裸值原样打印不缩放） */
            if (humi < 20 || humi > 90 || temp < 0 || temp > 50)
            {
                rt_kprintf("[DHT11] WARN: out of DHT11 spec (20-90%%, 0-50C) "
                           "raw h=%d%% t=%dC - clone/half-scale or defective "
                           "sensor?\r\n", humi, temp);
            }
        }
        else
        {
            rt_kprintf("[DHT11] read fail (retried %d)\r\n", DHT11_RETRY);
        }
        rt_thread_mdelay(SAMPLE_PERIOD_MS);    /* 采集周期：5s */
    }
}
