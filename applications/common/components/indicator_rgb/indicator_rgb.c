/*****************************************************************************
 *  indicator_rgb —— 板载 WS2812B 指示设备组件
 *
 *  这一层的意义在于把"显示约定"收进组件内部：
 *  改造前 wifi_app.c 直接调 rgb_show_client_count() / rgb_show_rssi()，
 *  于是 WiFi 模块依赖 RGB 驱动；不要灯的固件必须链接一个空实现骗过链接器
 *  （wifi_if_rgb_stub.c 就是这么来的）。
 *
 *  现在调用方只说"显示客户端数 = 3"或"显示信号质量 = -67"，
 *  具体是红/绿/蓝、什么亮度，由本组件决定。不装本组件就没有该符号，
 *  wifi 组件也不必知道灯的存在。
 *
 *  level 的含义随 code 变化，这是刻意的：一个 LED 承载多种语义，
 *  用 code 区分比给每种语义开一个函数更容易扩展。
 *****************************************************************************/
#include <rtthread.h>

#include "dev_indicator.h"
#include "drv_rgb.h"

static rt_err_t rgb_op_init(dev_handle_t *d)
{
    (void)d;
    return rgb_init();
}

static rt_err_t rgb_op_show(dev_handle_t *d, rt_uint8_t code, rt_int32_t level)
{
    (void)d;

    switch (code)
    {
    case (rt_uint8_t)IND_IDLE:
        rgb_off();
        break;

    case (rt_uint8_t)IND_CLIENT_COUNT:
        rgb_show_client_count((int)level);
        break;

    case (rt_uint8_t)IND_LINK_QUALITY:
        rgb_show_rssi((int)level);
        break;

    default:
        /* 未知显示语义直接拒绝，避免"传了个没实现的值但灯亮了"这种假成功。 */
        return -RT_EINVAL;
    }

    return RT_EOK;
}

static const indicator_ops_t s_rgb_ops =
{
    rgb_op_init,
    rgb_op_show,
};

const dev_handle_t dev_rgb = { "rgb", &s_rgb_ops, RT_NULL };
