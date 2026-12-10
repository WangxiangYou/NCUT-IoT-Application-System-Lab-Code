/*****************************************************************************
 *  实验四 · WiFi 配网（组件化重建版）
 *
 *  一、与旧版的区别
 *  旧版是"一份固件跑 AP/STA/NEXT 三种模式"，靠 `wmode` 运行时切换。
 *  那种结构必然导致"STA 模式下还能被 wmode 切到 AP"——这正是本次重构
 *  要根治的 P0 问题。本 BSP 是单模式（drv_wlan_mode 无 APSTA），
 *  所以新架构把 AP 与 STA 做成**互斥组件**：这份固件只装配 net_ap，
 *  里面根本不存在 STA 的代码路径。
 *
 *  二、这份固件的职责
 *  起热点 → 提供 http://10.10.0.1/ 配网表单 → 收到 SSID/密码后打印出来。
 *
 *  三、为什么不能像旧版那样"配完就切 STA"
 *  单模式 BSP 无法在 AP 运行时切到 STA。要联网必须换一份装配了 net_sta 的
 *  固件（实验五）。所以这里的正确用法是：
 *      烧本固件 → 浏览器填表 → 从串口日志抄下 SSID/密码
 *      → 填入实验五 app_main.c 的 APP_WIFI_SSID / APP_WIFI_PASSWORD → 重烧
 *  这不是偷懒，是"能力编译期互斥"的必然结果。
 *****************************************************************************/
#include <rtthread.h>
#include <string.h>

#include "dev.h"
#include "run.h"

/* 本固件的热点参数（应用级事实） */
#define AP_SSID         "word_esp32"
#define AP_PASSWORD     "10244096"      /* >= 8 位，WPA2-PSK */

/* 配网表单提交后的回调。
 * 在 WiFi 帧回调上下文执行：只打印，不做慢操作。
 * 不做 NVS 保存是有意的——保存了这份固件也用不上（它不会去连 STA），
 * 反而会让"为什么重启还是热点"变成一个需要排查的谜。 */
static void on_credential(const char *ssid, const char *pwd)
{
    log_printf("\r\n[PROV] ===== 收到配网信息 =====\r\n");
    log_printf("[PROV] SSID     : %s\r\n", (ssid != RT_NULL) ? ssid : "(空)");
    log_printf("[PROV] PASSWORD : %s\r\n", (pwd != RT_NULL) ? pwd : "(空)");
    log_printf("[PROV] 请填入实验五 app_main.c:\r\n");
    log_printf("[PROV]   #define APP_WIFI_SSID     \"%s\"\r\n",
               (ssid != RT_NULL) ? ssid : "");
    log_printf("[PROV]   #define APP_WIFI_PASSWORD \"%s\"\r\n",
               (pwd != RT_NULL) ? pwd : "");
    log_printf("[PROV] 然后烧录实验五固件（装配 net_sta）。\r\n");
    log_printf("[PROV] ============================\r\n\r\n");
}

int main(void)
{
    net_status_t st;

    log_printf("\r\n[APP] IoT_wsn_04: AP provisioning (single-mode build)\r\n");

    if (net_init(&dev_ap) != RT_EOK)
    {
        log_printf("[APP] net_init FAILED\r\n");
        return -1;
    }

    if (net_open(&dev_ap, AP_SSID, AP_PASSWORD) != RT_EOK)
    {
        log_printf("[APP] net_open FAILED (hotspot not started)\r\n");
        return -1;
    }

    if (net_status(&dev_ap, &st) == RT_EOK)
    {
        log_printf("[APP] hotspot \"%s\" up, gateway 10.10.0.1\r\n", AP_SSID);
    }

    if (net_prov_start(on_credential) != RT_EOK)
    {
        log_printf("[APP] net_prov_start FAILED\r\n");
        return -1;
    }

    log_printf("[APP] 手机连 \"%s\" 后打开 http://10.10.0.1/\r\n", AP_SSID);

    /* AP 模式下没有需要主循环推进的会话：DHCP/ARP/HTTP 全部由
     * net_ap / net_prov 在收帧回调里处理，发送走各自的 TX 线程。
     * 这里只保持存活并周期报告状态，便于现场确认没掉。 */
    for (;;)
    {
        run_delay_ms(5000u);
        if ((net_status(&dev_ap, &st) == RT_EOK) && (st.state == NET_UP))
        {
            log_printf("[APP] ap alive\r\n");
        }
        else
        {
            log_printf("[APP] WARNING: hotspot down, reopening\r\n");
            (void)net_open(&dev_ap, AP_SSID, AP_PASSWORD);
        }
    }

    return 0;
}
