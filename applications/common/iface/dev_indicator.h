/*****************************************************************************
 *  设备类型接口 —— 指示设备（只写）
 *
 *  为什么单独成类而不是并进执行器：
 *  指示设备的输出是"给人看的状态"，不是"对环境的动作"。它的取值语义
 *  （客户端数 0/1/>=2 → 红/绿/蓝；RSSI → 亮度）属于显示约定，
 *  与执行器的物理动作无关。混在一起会让执行器的 set() 语义被污染。
 *
 *  为什么用 code + level 而不是一个 int：
 *  同一个 LED 承载多种语义（AP 客户端数、STA 信号强度）。用 code 区分语义、
 *  level 传数值，调用方不必知道"哪种模式下这个数代表什么"——
 *  那是组件内部的事。
 *
 *  这条接口的存在直接删掉了 wifi_if_rgb_stub.c：
 *  不需要指示的固件不装配 indicator_rgb 组件即可，wifi 组件不再直接调用
 *  rgb_* 符号，也就不需要空实现骗过链接。
 *****************************************************************************/
#ifndef __DEV_INDICATOR_H__
#define __DEV_INDICATOR_H__

#include "dev.h"

typedef enum
{
    IND_IDLE = 0,       /* 关闭 */
    IND_CLIENT_COUNT,   /* level = 接入客户端数：0 红 / 1 绿 / >=2 蓝 */
    IND_LINK_QUALITY,   /* level = RSSI(dBm)，映射为亮度 */
} ind_code_t;

typedef struct
{
    rt_err_t (*init)(dev_handle_t *d);

    /* code 见 ind_code_t；level 的含义由 code 决定。
     * 组件内部负责把 level 翻译成具体颜色/亮度，调用方不参与。 */
    rt_err_t (*show)(dev_handle_t *d, rt_uint8_t code, rt_int32_t level);
} indicator_ops_t;

extern const dev_handle_t dev_rgb;   /* 板载 WS2812B，GPIO8 */

/* 统一入口。纯转发，static inline（理由同 dev_sensor.h）。 */
static inline rt_err_t indicator_init(const dev_handle_t *d)
{
    const indicator_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const indicator_ops_t *)d->ops;
    if (ops->init == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->init((dev_handle_t *)d);
}

static inline rt_err_t indicator_show(const dev_handle_t *d,
                                      rt_uint8_t code, rt_int32_t level)
{
    const indicator_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const indicator_ops_t *)d->ops;
    if (ops->show == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->show((dev_handle_t *)d, code, level);
}

#endif /* __DEV_INDICATOR_H__ */
