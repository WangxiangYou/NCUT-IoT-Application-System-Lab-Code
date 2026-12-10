/*****************************************************************************
 *  光敏电阻(GL5516 / LM393 模块)驱动 —— 实现文件
 *
 *  接线: VCC -> 3.3V, GND -> GND, AO -> GPIO5(LDR_ADC_CHANNEL=5)
 *  原理: 模块 AO 输出 LDR 与固定电阻的分压电压。光照越强, LDR 阻值越小。
 *        按参考接法(10K 固定电阻接电源、LDR 接地):
 *            R_ldr = V / (Vcc - V) * R_fixed
 *            Lux  ≈ 40000 * R_ldr ^ -0.6021      (GL5516 特性经验公式)
 *        若你的模块接线相反, 将 drv_ldr.h 中 LDR_LDR_TO_GND 置 0 即可。
 *
 *  官方接口: rt_device_find / rt_adc_enable / rt_adc_read
 *           (ADC 设备 "adc" 由 BSP 的 drv_adc.c 注册, 通道号==GPIO 号)
 *
 *  线程安全: 内部用互斥锁保护采样过程(msh 命令与上报线程可能并发读取)。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <math.h>
#include "drv_ldr.h"

/* ---------------- 模块内部状态 ---------------- */
static rt_adc_device_t   s_adc    = RT_NULL;   /* 官方 ADC 设备句柄 */
static struct rt_mutex   s_mtx;                 /* 采样互斥锁 */
static rt_bool_t         s_inited = RT_FALSE;

/*****************************************************************************
 * 初始化: 查找官方 ADC 设备并使能 GPIO5 对应通道
 *****************************************************************************/
rt_err_t ldr_init(void)
{
    if (s_inited)
    {
        return RT_EOK;
    }

    rt_mutex_init(&s_mtx, "ldr_mtx", RT_IPC_FLAG_PRIO);

    s_adc = (rt_adc_device_t)rt_device_find(LDR_DEV_NAME);
    if (s_adc == RT_NULL)
    {
        return -RT_ERROR;                      /* ADC 设备未注册(检查 RT_USING_ADC) */
    }

    if (rt_adc_enable(s_adc, LDR_ADC_CHANNEL) != RT_EOK)
    {
        return -RT_ERROR;
    }

    s_inited = RT_TRUE;
    return RT_EOK;
}

/*****************************************************************************
 * 重新下发 ADC 通道配置（WiFi 模式切换后由 relay_evt 调用）
 *
 * 背景：WiFi 在 STA<->AP 切换时会执行 esp_wifi_stop()/start()，触发 PHY 校准，
 *       同一 ADC1 单元上的模拟前端/衰减配置可能被重写。现场现象是切模式后
 *       raw 从 ~0x0E80 跳到 0x0FF1 并保持。虽然底层机理尚未证实，但"切模式后
 *       重新 init 一次通道"是无害且符合 IDF 官方建议（AP_START/STA_START 之后
 *       再 config_channel）的保护动作。
 *
 * 做法：再次调用 rt_adc_enable() —— 本 BSP 的 mcu_adc_enabled(RT_TRUE) 每次都
 *       重写 adc_oneshot_config_channel(衰减 DB_11 / bitwidth) 与 GPIO 下拉，
 *       不是"已使能就跳过"的空操作；无需先 disable（其 RT_FALSE 分支不改寄存器）。
 *       与 ldr_read() 共用 s_mtx，避免与采样并发。
 *****************************************************************************/
rt_err_t ldr_reconfigure(void)
{
    rt_err_t ret;

    if (!s_inited || s_adc == RT_NULL)
    {
        return -RT_ERROR;
    }

    rt_mutex_take(&s_mtx, RT_WAITING_FOREVER);
    ret = rt_adc_enable(s_adc, LDR_ADC_CHANNEL);
    rt_mutex_release(&s_mtx);

    return ret;
}

/*****************************************************************************
 * 采集一次: 多次采样取平均 -> 电压(mV) -> LDR 阻值 -> Lux
 * 返回: RT_EOK(注意 valid 字段); 失败返回错误码
 *****************************************************************************/
rt_err_t ldr_read(ldr_data_t *out)
{
    rt_uint64_t sum = 0;
    rt_uint32_t raw, mv, r_ohm;
    float       luxf;
    rt_uint32_t i;

    if (!s_inited || out == RT_NULL)
    {
        return -RT_ERROR;
    }

    /* 采样临界区: 防止 msh 命令与上报线程同时操作 ADC */
    rt_mutex_take(&s_mtx, RT_WAITING_FOREVER);
    for (i = 0; i < LDR_SAMPLE_TIMES; i++)
    {
        sum += rt_adc_read(s_adc, LDR_ADC_CHANNEL);
        if (i + 1 < LDR_SAMPLE_TIMES)
        {
            rt_thread_mdelay(LDR_SAMPLE_GAP_MS);
        }
    }
    rt_mutex_release(&s_mtx);

    raw = (rt_uint32_t)(sum / LDR_SAMPLE_TIMES);
    mv  = raw * LDR_ADC_FULL_MV / LDR_ADC_MAX_RAW;   /* DB_11 满量程约 3.1V */

    out->raw    = raw;
    out->mv     = mv;
    out->r_ohm  = 0;
    out->lux    = 0;
    out->valid  = RT_FALSE;

    /* 满量程/悬空判定: 读到 0 或 4095 说明超出 ADC 量程, 阻值与 Lux 无意义 */
    if (raw == 0 || raw >= LDR_ADC_MAX_RAW)
    {
        return RT_EOK;
    }

#if LDR_LDR_TO_GND
    /* 参考接法: AO = Vcc * R_ldr / (R_ldr + R_fixed) */
    if (mv == 0 || mv >= LDR_VCC_MV)
    {
        return RT_EOK;
    }
    r_ohm = (rt_uint32_t)((rt_uint64_t)mv * LDR_FIXED_R_OHM / (LDR_VCC_MV - mv));
#else
    /* 相反接法: AO = Vcc * R_fixed / (R_ldr + R_fixed) */
    if (mv == 0)
    {
        return RT_EOK;
    }
    r_ohm = (rt_uint32_t)((rt_uint64_t)(LDR_VCC_MV - mv) * LDR_FIXED_R_OHM / mv);
#endif

    if (r_ohm == 0)
    {
        return RT_EOK;
    }
    out->r_ohm = r_ohm;

    /* GL5516 经验公式: Lux ≈ 40000 * R^(-0.6021) */
    luxf = 40000.0f * powf((float)r_ohm, -0.6021f);
    if (luxf < 0.0f)
    {
        luxf = 0.0f;
    }
    if (luxf > (float)LDR_LUX_MAX)
    {
        luxf = (float)LDR_LUX_MAX;
    }
    out->lux   = (rt_uint32_t)luxf;
    out->valid = RT_TRUE;

    return RT_EOK;
}
