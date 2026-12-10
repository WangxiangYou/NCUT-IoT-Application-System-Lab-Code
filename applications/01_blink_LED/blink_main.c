/*****************************************************************************
 *  IR05T / YS-IR05F 红外码表手动测试台 —— 借用 01_blink_LED 应用位
 *
 *  用途: 上位机通过 msh 逐条发送 编码.txt 里录到的 15 帧格力空调红外码,
 *        人工观察空调反应, 验证每一帧是否正确、模块是否能正常发射。
 *
 *  为什么放在 01_blink_LED: 该文件原本的 WS2812B 闪烁功能已不再使用,
 *  而 applications/SConscript 的这一分支是现成的单 main 入口, 借用它可以
 *  完全不触碰实验二 / 实验三 / 实验四的任何代码。
 *
 *  链路: msh 命令 -> irtrans_send_frame() -> ESP-IDF 原生 UART1(9600-8N1)
 *        -> IR05T 模块 -> 模块自带发射管 -> 空调
 *  红外波形由模块自己还原并加 38kHz 载波, 不涉及 RMT / 外接发射管。
 *
 *  === 重要: 没有自动反馈 ===
 *  模块收到合法帧会回 F1, 但 drv_irtrans.c 目前只写不读, 收不到该字节。
 *  因此 "sent OK" 只代表 236 字节已写入 UART1, **不代表模块真的发射成功**。
 *  验证手段是人工: 手机摄像头看发射管紫光 / 观察空调是否响应。
 *
 *  命令:
 *    ir list              列出 15 帧编号、别名、中文名
 *    ir <1~15>            发指定编号
 *    ir <别名>             发指定帧, 如 ir on / ir off / ir up / ir fan_low
 *    ir all               依次轮发 15 帧(每帧间隔 IR_ALL_GAP_MS)
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include <stdlib.h>
#include <string.h>

#include "wsn_drivers.h"      /* 公共驱动接口总表, 位于 applications/common/ */
#include "ac_codes.h"         /* 16 帧实测码表, 位于 applications/common/ */

#define IR_ALL_GAP_MS   1000   /* ir all 的帧间隔, 方便人工观察 */

/* ---------------- 单帧发送 ---------------- */
static void ir_send_one(int idx)
{
    rt_err_t err = irtrans_send_frame(s_ac_codes[idx].data);

    rt_kprintf("[IR] #%02d  %-12s %-24s %s (%d bytes)\r\n",
               idx + 1,
               s_ac_codes[idx].alias,
               s_ac_codes[idx].name,
               (err == RT_EOK) ? "sent OK" : "SEND FAIL",
               AC_CODE_LEN);
}

/* 先按英文别名找, 再按数字编号找; atoi 对非数字返回 0, 不会误匹配 */
static int ir_find(const char *key)
{
    for (int i = 0; i < AC_CODE_COUNT; i++)
    {
        if (strcmp(s_ac_codes[i].alias, key) == 0)
        {
            return i;
        }
    }

    int n = atoi(key);
    if (n >= 1 && n <= AC_CODE_COUNT)
    {
        return n - 1;
    }
    return -1;
}

static void ir_usage(void)
{
    rt_kprintf("usage:\r\n");
    rt_kprintf("  ir list            list all %d frames\r\n", AC_CODE_COUNT);
    rt_kprintf("  ir <1-%d>          send by index\r\n", AC_CODE_COUNT);
    rt_kprintf("  ir <alias>         send by alias, e.g. ir on / ir off / ir fan_low\r\n");
    rt_kprintf("  ir all             send all frames, %d ms apart\r\n", IR_ALL_GAP_MS);
}

static void ir_cmd(int argc, char **argv)
{
    if (argc < 2)
    {
        ir_usage();
        return;
    }

    if (strcmp(argv[1], "list") == 0)
    {
        for (int i = 0; i < AC_CODE_COUNT; i++)
        {
            rt_kprintf("  %2d  %-12s %s\r\n",
                       i + 1, s_ac_codes[i].alias, s_ac_codes[i].name);
        }
        return;
    }

    if (strcmp(argv[1], "all") == 0)
    {
        for (int i = 0; i < AC_CODE_COUNT; i++)
        {
            ir_send_one(i);
            rt_thread_mdelay(IR_ALL_GAP_MS);
        }
        return;
    }

    int idx = ir_find(argv[1]);
    if (idx < 0)
    {
        rt_kprintf("[IR] unknown key: %s\r\n", argv[1]);
        ir_usage();
        return;
    }
    ir_send_one(idx);
}
/* 命令名用 ir, 函数用 ir_cmd: 避免命令名与函数名同名引发的 undeclared 问题 */
MSH_CMD_EXPORT_ALIAS(ir_cmd, ir, IR05T code test: ir list | ir <1-15|alias> | ir all);

/*****************************************************************************
 * 入口: 只初始化红外串口, 之后所有动作都由上位机 msh 命令手动触发。
 *****************************************************************************/
int main(void)
{
    rt_err_t err = irtrans_init();

    rt_kprintf("\r\n");
    rt_kprintf("=== IR05T code test (01_blink_LED) ===\r\n");
    rt_kprintf("device %s @%d-8N1 (pins from rtconfig.h)\r\n",
               IRTRANS_DEV_NAME, IRTRANS_BAUDRATE);
    rt_kprintf("irtrans_init: %s\r\n", (err == RT_EOK) ? "ok" : "FAIL - check wiring");
    rt_kprintf("%d frames loaded, type 'ir list'\r\n", AC_CODE_COUNT);
    rt_kprintf("NOTE: 'sent OK' only means UART write; verify by camera / AC response\r\n");
    rt_kprintf("\r\n");

    while (1)
    {
        rt_thread_mdelay(1000);
    }
    return 0;
}
