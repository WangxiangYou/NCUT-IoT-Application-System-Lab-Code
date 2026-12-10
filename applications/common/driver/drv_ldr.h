/*****************************************************************************
 *  光敏电阻(GL5516 / LM393 模块)驱动 —— 头文件
 *
 *  实现文件: drv_ldr.c
 *  依赖接口(全部为 RT-Thread 官方设备接口):
 *    rt_device_find("adc") / rt_adc_enable / rt_adc_read / rt_adc_disable
 *
 *  接线: VCC -> 3.3V, GND -> GND, AO -> GPIO5(DO 悬空不用)
 *  说明: ESP32-C6 的 ADC1 通道号与 GPIO 号一致(GPIO5 = ADC1 通道5)。
 *****************************************************************************/
#ifndef __DRV_LDR_H__
#define __DRV_LDR_H__

#include <rtthread.h>

/* ---------------- 引脚与参数配置 ---------------- */
#define LDR_DEV_NAME         "adc"     /* 官方 ADC 设备名(drv_adc.c 注册) */
#ifndef LDR_PIN
#define LDR_PIN              5      /* 模块 AO -> GPIO5 */
#endif
#define LDR_ADC_CHANNEL       5        /* GPIO5 == ADC1 通道 5 */
#define LDR_VCC_MV           3300      /* 分压网络供电(mV) */
#define LDR_ADC_FULL_MV      3100      /* ADC 满量程(drv_adc.c: DB_11, vref=3100mV) */
#define LDR_ADC_MAX_RAW      4095      /* 12bit ADC 满量程 */
#define LDR_FIXED_R_OHM      10000     /* 模块分压固定电阻(参考接法 10K) */
#define LDR_SAMPLE_TIMES     8         /* 单次采集的采样平均次数 */
#define LDR_SAMPLE_GAP_MS    5         /* 平均采样的间隔(ms) */
#define LDR_LUX_MAX          9999      /* Lux 估算上限截断 */

/* 接法选择(用遮光实测判断):
 *   1 = LDR 接地侧(参考接法): 光照越强 -> AO 电压/ADC 越小
 *   0 = LDR 接电源侧(接法相反): 光照越强 -> AO 电压/ADC 越大
 * 判断方法: 遮住光敏电阻, 若 ADC 值变大 -> 用 1; 若变小 -> 改成 0 */
#ifndef LDR_LDR_TO_GND
#define LDR_LDR_TO_GND       1
#endif

/* ---------------- 一次采集的结果 ---------------- */
typedef struct
{
    rt_uint32_t raw;      /* ADC 原始值(多次采样平均, 0~4095) */
    rt_uint32_t mv;       /* AO 电压(mV) */
    rt_uint32_t r_ohm;    /* 光敏电阻阻值(Ohm), 仅 valid==RT_TRUE 时有效 */
    rt_uint32_t lux;      /* 光照度估算值(lux), 仅 valid==RT_TRUE 时有效 */
    rt_bool_t   valid;    /* RT_FALSE = 读数超出量程(极暗/极亮饱和), 此时仅 raw/mv 可信 */
} ldr_data_t;

/* ---------------- 对外接口 ---------------- */
rt_err_t ldr_init(void);                    /* 查找 ADC 设备并使能通道 */
rt_err_t ldr_read(ldr_data_t *out);         /* 采集一次(内部多采样平均 + Lux 换算) */
rt_err_t ldr_reconfigure(void);             /* 重新下发 ADC 通道配置(WiFi 模式切换后调用) */

#endif /* __DRV_LDR_H__ */
