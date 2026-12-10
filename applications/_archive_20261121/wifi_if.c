/*****************************************************************************
 *  WiFi 统一接口实现（实验四封装）
 *
 *  复用 common/thread 下的 wifi_mgr 线程 / 独立邮箱 / 状态机。
 *  与 exp3_core.c 的关系：exp4 分支由 exp3_core 提供 s_print_mtx；
 *  MQTT 分支用 wifi_if_print_stub.c 提供并初始化它。
 *
 *  RGB：exp4 分支编译真实 drv_rgb.c；MQTT 分支用 wifi_if_rgb_stub.c。
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>

#include "wifi_if.h"
#include "wifi_app.h"
#include "wifi_mgr.h"
#include "wifi_drv.h"

/* MQTT 分支由 stub 提供实现；exp4 分支保留弱空实现，锁已由 exp3_core 初始化。 */
void wifi_if_print_lock_init(void) __attribute__((weak));
void wifi_if_print_lock_init(void) { }

static rt_bool_t s_wifi_if_inited = RT_FALSE;

/* 2026-11-20：不再缓存模式。wifi_app 内部 5 次退避会自动回 AP，若接口层留
 * 本地快照就会陈旧、误导 MQTT；改为每次 status 实时查 wifi_app_get_mode()。 */
static wifi_if_mode_t mode_from_app(wifi_mode_t m)
{
    switch (m)
    {
    case WIFI_MODE_STA:        return WIFI_IF_MODE_STA;
    case WIFI_MODE_AP:         /* fall-through: NEXT 对外也是热点 */
    case WIFI_MODE_NEXT:       return WIFI_IF_MODE_AP;
    default:                   return WIFI_IF_MODE_NONE;
    }
}

rt_err_t wifi_if_init(void)
{
    if (s_wifi_if_inited == RT_TRUE)
    {
        return RT_EOK;
    }

    wifi_if_print_lock_init();

    /* 2026-11-21：本接口对外的承诺就是"只暴露 STA 入口"（见 wifi_if.h 顶部约定），
     * 但实现一直照抄实验四的默认值传 WIFI_MODE_AP，造成三个后果：
     *   1) 日志打出 "start wifi_mgr (default AP)" 和实验四配网横幅，误导排查；
     *   2) NVS 无凭证时真的 ap_start + ap_dhcpd_init() 起热点和 DHCP 服务器，
     *      对 MQTT 实验毫无用处，还白占 RAM/线程；
     *   3) STA 退避到顶后 wifi_app 会自动回 AP，而本接口没有"回 STA"的入口，
     *      一旦掉到 AP 就永久连不上 broker。
     * 现在起就是 STA-only：init 即 STA、拒绝切 AP/NEXT、退避到顶不回 AP。
     * 需要 AP/NEXT 三模式的实验四不再走本函数（见 IoT_wsn_04/app_wifi_main.c）。 */
    wifi_app_set_sta_only(RT_TRUE);
    rt_kprintf("[WIFI][STEP] init: start wifi_mgr (STA-only, no AP)\r\n");
    rt_err_t ret = wifi_mgr_start(WIFI_MODE_STA);
    if (ret != RT_EOK)
    {
        rt_kprintf("[WIFI][STEP] init: failed (%d)\r\n", (int)ret);
        return ret;
    }

    s_wifi_if_inited = RT_TRUE;
    rt_kprintf("[WIFI][STEP] init: done\r\n");
    return RT_EOK;
}

rt_err_t wifi_if_sta_connect(const char *ssid, const char *pwd)
{
    if (s_wifi_if_inited != RT_TRUE)
    {
        return -RT_ERROR;
    }
    if (ssid == RT_NULL || pwd == RT_NULL)
    {
        return -RT_EINVAL;
    }

    /* 异步：先投递凭证，再请求切 STA；消息由 wifi_mgr 线程按 FIFO 处理 */
    rt_kprintf("[WIFI][STEP] sta_connect: post cred + request STA\r\n");
    wifi_mgr_post_cred(ssid, pwd);
    wifi_mgr_post_cmd(WM_CMD_STA);
    return RT_EOK;
}

rt_err_t wifi_if_stop(void)
{
    if (s_wifi_if_inited != RT_TRUE)
    {
        return RT_EOK;
    }

    rt_kprintf("[WIFI][STEP] stop: disconnect STA\r\n");
    wifi_drv_sta_disconnect();
    return RT_EOK;
}

rt_err_t wifi_if_status(wifi_if_status_t *out)
{
    if (out == RT_NULL)
    {
        return -RT_EINVAL;
    }

    out->mode      = mode_from_app(wifi_app_get_mode());
    out->connected = wifi_drv_sta_is_connected();
    out->rssi      = 0;
    if (out->connected == RT_TRUE)
    {
        int rssi = 0;
        /* 封装层允许直接调用 IDF 查询；不进入公共头文件 */
        if (wifi_drv_sta_get_rssi(&rssi) == 0)
        {
            out->rssi = rssi;
        }
    }
    return RT_EOK;
}

rt_err_t wifi_if_set_cred(const char *ssid, const char *pwd)
{
    if (ssid == RT_NULL || pwd == RT_NULL)
    {
        return -RT_EINVAL;
    }
    wifi_mgr_post_cred(ssid, pwd);
    return RT_EOK;
}

rt_err_t wifi_if_clear_cred(void)
{
    wifi_mgr_post_cmd(WM_CMD_CLEAR);
    return RT_EOK;
}
