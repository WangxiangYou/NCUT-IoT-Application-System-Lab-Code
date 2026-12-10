/*****************************************************************************
 *  DHT11 温湿度传感器驱动 —— 头文件
 *
 *  实现文件: drv_dht11.c
 *  依赖: RT-Thread 官方 rt_pin_* / rt_tick_get / rt_thread_mdelay
 *
 *  接线: VCC->3.3V, GND->GND, DATA->DHT11_PIN, DATA 与 3.3V 之间需 10K 上拉
 *        (模块自带上拉则免接; 驱动会额外使能芯片内部上拉兜底)
 *  上电后需约 1s 越过不稳定状态; 两次采样间隔不得小于 1s(DHT11 规格)。
 *
 *  本头文件只声明对外 API 与引脚/参数, 不含任何底层实现细节, 上层与硬件解耦。
 *****************************************************************************/
#ifndef __DRV_DHT11_H__
#define __DRV_DHT11_H__

#include <rtthread.h>

/* ---------------- 引脚与参数配置 ---------------- */
#ifndef DHT11_PIN
#define DHT11_PIN            2     /* DATA -> GPIO2(用户 2026-11-09 定稿; 与 SPI2 MISO 复用, 见 .c 说明) */
#endif
#ifndef DHT11_RETRY
#define DHT11_RETRY          3       /* 单次读取失败重试次数 */
#endif
#ifndef DHT11_SAMPLE_GAP_MS
#define DHT11_SAMPLE_GAP_MS  1000    /* 两次采样最小间隔: DHT11 规格要求 >=1s */
#endif
#ifndef DHT11_HALF_SCALE
#define DHT11_HALF_SCALE     1       /* 1=沿用本板已验证的 /2 缩放; 标准件读数偏小时改 0 */
#endif
#ifndef DHT11_DEBUG
#define DHT11_DEBUG          0       /* 1=打印失败定位信息(会干扰 msh, 仅调试时开) */
#endif

/* ---------------- 一次采集的结果 ---------------- */
typedef struct
{
    rt_int32_t temp;        /* 温度(摄氏度, 整数) */
    rt_int32_t humi;        /* 相对湿度(%RH, 整数) */
    rt_uint8_t raw[5];      /* 原始 40bit 帧(5 字节), 便于上层自行解析/录制 */
    rt_bool_t  valid;       /* RT_TRUE=通过严格校验和 */
} dht11_data_t;

/* ---------------- 对外接口 ---------------- */
rt_err_t dht11_init(void);                 /* 上电稳定等待 + 忙等系数校准 + IO 初始化 */
rt_err_t dht11_read(dht11_data_t *out);    /* 采集一次(内部重试), 成功返回 RT_EOK */

#endif /* __DRV_DHT11_H__ */
