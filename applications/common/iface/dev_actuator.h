/*****************************************************************************
 *  设备类型接口 —— 执行器（可控）
 *
 *  约束：本类接口只表达"设成什么"。不做限位校验以外的业务判断，
 *  不记录历史，不触发上报。
 *
 *  为什么 set 用 rt_int32_t 而不是各器件自己的类型：
 *  舵机是角度 0..180、风扇是占空比 0..100、继电器是 0/1，取值域不同但
 *  形态相同（一个整数）。统一成 int 后业务层可以直接把"目标值"传递下来，
 *  不用为每个执行器写一个分支。取值域由各组件自己校验并返回 -RT_EINVAL。
 *
 *  为什么另开 write()：
 *  红外发射是变长字节流（236 B 帧），塞不进"一个整数"。如果强行塞，
 *  只能传指针，反而把类型约束丢掉。分开后两类语义各自清晰。
 *****************************************************************************/
#ifndef __DEV_ACTUATOR_H__
#define __DEV_ACTUATOR_H__

#include "dev.h"

typedef struct
{
    rt_err_t (*init)(dev_handle_t *d);

    /* 设定目标值，语义由器件决定（角度 / 占空比 / 0-1 开关）。
     * 超出取值域返回 -RT_EINVAL，不静默截断——静默截断会让调用方
     * 以为设置成功，而失败分支无法区分（见 EXPERIMENT_NOTES.md 编码习惯：
     * 每个失败分支必须给不同的错误码）。 */
    rt_err_t (*set)(dev_handle_t *d, rt_int32_t value);

    /* 回读当前值。只写器件（红外）填 RT_NULL。 */
    rt_err_t (*get)(dev_handle_t *d, rt_int32_t *value);

    /* 变长输出（红外帧等）。无此能力的器件填 RT_NULL。 */
    rt_err_t (*write)(dev_handle_t *d, const void *buf, rt_size_t len);
} actuator_ops_t;

extern const dev_handle_t dev_servo;    /* SG90，GPIO15，50 Hz */
extern const dev_handle_t dev_relay;    /* 继电器，GPIO10，低电平吸合 */
extern const dev_handle_t dev_fan;      /* 风扇，GPIO20，25 kHz PWM */
extern const dev_handle_t dev_ir;       /* 红外发射，UART1，只写 */

/* 统一入口。纯转发，用 static inline 保持组件间零隐式依赖
 * （理由同 dev_sensor.h 末尾的说明）。 */
static inline rt_err_t actuator_init(const dev_handle_t *d)
{
    const actuator_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const actuator_ops_t *)d->ops;
    if (ops->init == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->init((dev_handle_t *)d);
}

static inline rt_err_t actuator_set(const dev_handle_t *d, rt_int32_t value)
{
    const actuator_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const actuator_ops_t *)d->ops;
    if (ops->set == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->set((dev_handle_t *)d, value);
}

static inline rt_err_t actuator_get(const dev_handle_t *d, rt_int32_t *value)
{
    const actuator_ops_t *ops;

    if ((dev_valid(d) != RT_TRUE) || (value == RT_NULL))
    {
        return -RT_EINVAL;
    }
    ops = (const actuator_ops_t *)d->ops;
    if (ops->get == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->get((dev_handle_t *)d, value);
}

static inline rt_err_t actuator_write(const dev_handle_t *d,
                                      const void *buf, rt_size_t len)
{
    const actuator_ops_t *ops;

    if ((dev_valid(d) != RT_TRUE) || (buf == RT_NULL) || (len == 0u))
    {
        return -RT_EINVAL;
    }
    ops = (const actuator_ops_t *)d->ops;
    if (ops->write == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->write((dev_handle_t *)d, buf, len);
}

#endif /* __DEV_ACTUATOR_H__ */
