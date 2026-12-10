/*****************************************************************************
 *  设备类型接口 —— 网络设备
 *
 *  一、为什么 AP 与 STA 共用一个 ops 类型
 *  它们在"对外能做什么"上是同一类：开关一个链路、报告链路状态。差异在于
 *  实现内部（一个是 join 别人的热点，一个是自己当热点）。如果拆成两个类型，
 *  app 就必须知道自己拿的是哪一种，等于把"用哪个模式"重新泄露回调用方，
 *  这正是要消灭的耦合。
 *
 *  二、为什么凭证是 open() 的参数，不是"设备配置"
 *  改造前三处凭证来源（wifi_cfg.h 宏 / NVS / wifi_if_sta_connect 参数）并存，
 *  优先级由代码隐式决定，改宏不生效必须先 wmode clear。现在凭证只有一条路径：
 *  调用 open() 时传入。谁想用什么凭证，看调用点就知道。
 *
 *  三、为什么没有"set_mode"
 *  模式不是运行期可切换的状态，而是编译期选择装配哪个组件：
 *  装配了 net_sta 就有 STA，装配了 net_ap 就只有 AP。
 *  这样"STA 模式下被 wmode ap 切走"这类问题在固件里不存在路径，
 *  而不是靠运行时加锁拦。
 *****************************************************************************/
#ifndef __DEV_NET_H__
#define __DEV_NET_H__

#include "dev.h"

typedef enum
{
    NET_DOWN = 0,
    NET_CONNECTING,
    NET_UP,
} net_state_t;

typedef struct
{
    net_state_t state;
    rt_int32_t  rssi;   /* dBm；不适用时为 0 */
    rt_uint32_t ip;     /* 网络字节序；NET_DOWN 时为 0 */
} net_status_t;

typedef struct
{
    /* 初始化底层端口与线程。与 sensor/actuator/indicator 保持一致的调用顺序：
     * init 只做一次，open 可多次（每次换凭证或重连都调 open）。
     * 缺了 init 会逼迫实现在 open 里做懒初始化，那样"设备有没有准备好"
     * 就变成一个隐式状态，调用方无法判断。 */
    rt_err_t (*init)(dev_handle_t *d);

    /* 打开链路。STA 语义为"连接指定热点"，AP 语义为"以指定参数起热点"，
     * 两者都用 ssid/pwd，差异在实现内部。 */
    rt_err_t (*open)(dev_handle_t *d, const char *ssid, const char *pwd);

    /* 关闭链路。幂等：未打开时返回 RT_EOK。 */
    rt_err_t (*close)(dev_handle_t *d);

    /* 查询链路状态，非阻塞。 */
    rt_err_t (*status)(dev_handle_t *d, net_status_t *out);

    /* 主动重连。仅 STA 有意义，AP 填 RT_NULL。 */
    rt_err_t (*reconnect)(dev_handle_t *d);
} netdev_ops_t;

/* 由 net_sta / net_ap 组件各自提供，二者不会同时存在于同一固件。 */
extern const dev_handle_t dev_sta;
extern const dev_handle_t dev_ap;

/* 统一入口。纯转发，static inline（理由同 dev_sensor.h）。 */
static inline rt_err_t net_init(const dev_handle_t *d)
{
    const netdev_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const netdev_ops_t *)d->ops;
    if (ops->init == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->init((dev_handle_t *)d);
}

static inline rt_err_t net_open(const dev_handle_t *d,
                                const char *ssid, const char *pwd)
{
    const netdev_ops_t *ops;

    if ((dev_valid(d) != RT_TRUE) || (ssid == RT_NULL))
    {
        return -RT_EINVAL;
    }
    ops = (const netdev_ops_t *)d->ops;
    if (ops->open == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->open((dev_handle_t *)d, ssid, pwd);
}

/* 未打开时返回 RT_EOK，保证 close 可以无脑调用（去初始化路径不必判状态）。 */
static inline rt_err_t net_close(const dev_handle_t *d)
{
    const netdev_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const netdev_ops_t *)d->ops;
    if (ops->close == RT_NULL)
    {
        return RT_EOK;
    }
    return ops->close((dev_handle_t *)d);
}

static inline rt_err_t net_status(const dev_handle_t *d, net_status_t *out)
{
    const netdev_ops_t *ops;

    if ((dev_valid(d) != RT_TRUE) || (out == RT_NULL))
    {
        return -RT_EINVAL;
    }
    ops = (const netdev_ops_t *)d->ops;
    if (ops->status == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->status((dev_handle_t *)d, out);
}

/* 仅 STA 实现；AP 上调用返回 -RT_ENOSYS 而不是成功，
 * 免得调用方以为"重连了"其实什么都没发生。 */
static inline rt_err_t net_reconnect(const dev_handle_t *d)
{
    const netdev_ops_t *ops;

    if (dev_valid(d) != RT_TRUE)
    {
        return -RT_EINVAL;
    }
    ops = (const netdev_ops_t *)d->ops;
    if (ops->reconnect == RT_NULL)
    {
        return -RT_ENOSYS;
    }
    return ops->reconnect((dev_handle_t *)d);
}

/* ==========================================================================
 *  配网服务（可选能力）
 *
 *  为什么放在 net 接口里而不是新建一族接口：
 *  配网的本质是"给一台正在当热点的设备加一个 HTTP 表单"，它依附于 AP，
 *  离开 AP 就没有意义。单独立一族会让"设备类型接口/运行接口"两分法变成三分，
 *  而这一族永远只有一个成员。
 *
 *  实现由 net_prov 组件提供。没装配该组件的固件调用本函数会链接失败——
 *  这是刻意的：配网不是可有可无的开关，而是一个需要显式装配的能力。
 * ========================================================================== */
typedef void (*net_prov_cb_t)(const char *ssid, const char *pwd);

/* 启动配网页面。cb 在收到表单提交时被调用（在 WiFi 帧回调上下文，
 * 因此 cb 内不得打印/阻塞/写 NVS 以外做慢操作——写 NVS 本身是允许的，
 * 但建议只投递到自己的线程）。 */
rt_err_t net_prov_start(net_prov_cb_t cb);

#endif /* __DEV_NET_H__ */
