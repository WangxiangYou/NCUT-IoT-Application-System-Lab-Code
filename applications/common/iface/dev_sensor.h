/*****************************************************************************
 *  设备类型接口 —— 传感器（只读）
 *
 *  约束：本类接口只表达"采一次样"，不含线程、定时、阈值判定、上报。
 *  阈值与上报策略属于业务，放在 app；线程属于运行接口。
 *
 *  为什么统一成 sensor_sample_t 而不是每个器件一套结构：
 *  改造前 ldr_data_t / dht11_data_t / int / float 四种返回形态并存，
 *  app 每接一个传感器就要写一段专门的取值代码，业务层无法复用。
 *  统一成"主值 + 伴生值 + 原始值 + 量纲"后，业务层只按 unit 分支，
 *  接新传感器不需要改业务代码。
 *
 *  代价（已知并接受）：ldr_data_t 的 mv 与 r_ohm 不再对外暴露。
 *  经核查，这两个字段只有实验二的诊断打印在用，业务全部只用 lux。
 *  需要原始值的场合用 raw 自行换算。
 *****************************************************************************/
#ifndef __DEV_SENSOR_H__
#define __DEV_SENSOR_H__

#include "dev.h"

/* 量纲：跨器件唯一统一的东西。业务层只看它决定怎么解释 value。 */
typedef enum
{
    SENSOR_UNIT_NONE = 0,
    SENSOR_UNIT_LUX,        /* 照度 */
    SENSOR_UNIT_CELSIUS,    /* 温度 */
    SENSOR_UNIT_PERCENT,    /* 相对湿度 / 占空比 */
    SENSOR_UNIT_BOOL,       /* 有人/无人、开/关 */
} sensor_unit_t;

/* 所有传感器的统一采样结果，16 B，由调用方在栈上分配。
 * aux 只在 aux_valid 为真时有意义——不能用"aux==0"表示无伴生量，
 * 因为 0 本身是合法读数（如 0% 湿度）。 */
typedef struct
{
    float       value;      /* 主物理量，量纲见 unit */
    float       aux;        /* 伴生量（如 DHT11 的湿度） */
    rt_uint32_t raw;        /* 原始采样值，诊断用 */
    rt_uint8_t  unit;       /* sensor_unit_t */
    rt_uint8_t  aux_valid;
    rt_uint8_t  valid;      /* 本次读取是否可信；0 时 value/aux 均无意义 */
} sensor_sample_t;

typedef struct
{
    rt_err_t (*init)(dev_handle_t *d);
    rt_err_t (*read)(dev_handle_t *d, sensor_sample_t *out);

    /* 外部环境剧变后重新下发硬件配置（典型场景：WiFi 射频启停后 ADC 需重配，
     * 见 kb/decisions/DECISIONS.md D-024 的现场现象与防御措施）。无此需求的
     * 器件填 RT_NULL，由 sensor_reconfig() 统一判空。 */
    rt_err_t (*reconfig)(dev_handle_t *d);
} sensor_ops_t;

/* 具体实现只提供这些只读实例中的一个或多个。
 * 未装配的组件不提供符号，调用方也就无法引用——这是"即插即用"的物理保证。 */
extern const dev_handle_t dev_ldr;          /* 光敏，GPIO5 / ADC1_CH5 */
extern const dev_handle_t dev_dht11;        /* 温湿度，GPIO2 */
extern const dev_handle_t dev_pir;          /* 人体红外，GPIO21 */
extern const dev_handle_t dev_chip_temp;    /* 片内结温 */

/* 统一入口。d 必须是上面某个实例的地址。
 *
 * 为什么是 static inline 而不是 .c 里的外部函数：
 * 这三个入口是纯转发，不持有任何状态。若做成外部函数，任何用到传感器的
 * 固件都必须额外装配一个"dev 核心"组件——那等于凭空多一条隐式依赖，
 * 与"装配清单即真相"直接冲突。内联的代价是每个调用点多几十字节 flash，
 * 换来的是组件之间完全独立。
 *
 * 参数是 const 指针，因为实例本身放在 .rodata；ops 实现内部可能通过
 * priv 维护自己的状态，所以转发时给出非 const 视图。name 与 ops 指针
 * 本身不会被实现改写。 */
static inline rt_err_t sensor_init(const dev_handle_t *d)
{
    const sensor_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const sensor_ops_t *)d->ops;
    if (ops->init == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->init((dev_handle_t *)d);
}

static inline rt_err_t sensor_read(const dev_handle_t *d, sensor_sample_t *out)
{
    const sensor_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    if (out == RT_NULL)
    {
        return -RT_EINVAL;
    }
    ops = (const sensor_ops_t *)d->ops;
    if (ops->read == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->read((dev_handle_t *)d, out);
}

/* 器件不支持重配时返回 RT_EOK 而不是 -RT_ENOSYS：
 * 调用方（如 WiFi 模式切换后的统一通知）不该因为某个传感器没这个能力
 * 而把整体判为失败。 */
static inline rt_err_t sensor_reconfig(const dev_handle_t *d)
{
    const sensor_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const sensor_ops_t *)d->ops;
    if (ops->reconfig == RT_NULL)
    {
        return RT_EOK;
    }
    return ops->reconfig((dev_handle_t *)d);
}

#endif /* __DEV_SENSOR_H__ */
