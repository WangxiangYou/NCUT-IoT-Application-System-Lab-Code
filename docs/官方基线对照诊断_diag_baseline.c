/*
 * 官方基线对照诊断（第二阶段用）
 * ============================================================
 * 目的：在【官方 esp-idf v5.4.1 环境】的 scan 例程（同一块 TDY_C6 板、
 *       同一套 v5.4.1 预编译 WiFi 库）中，采样与 RT-Thread 移植侧完全相同的
 *       观测点，得到"正常环境"的真值表，与移植侧日志逐项对比。
 *
 * 使用步骤：
 *  1. 打开官方 scan 例程（esp-idf/examples/wifi/scan，D:\ESPressif\ESP\v5.4.1\esp-idf\examples\wifi\scan）
 *  2. 把本文件拷到 example 的 main 目录，命名为 diag_baseline.c
 *  3. 在 scan_example_main.c 里：
 *       #include "diag_baseline.h"      // 若用头文件方式
 *       或在 app_main() 的扫描开始前调用 diag_baseline_start();
 *       在扫描结束后（SCAN_DONE 后）调用 diag_baseline_stop();
 *  4. idf.py build flash monitor，抓串口日志回贴
 *
 * 说明：符号 wDevCtrl / g_scan / pp_wdev_funcs / esp_test_rx_statistics
 *       在官方链接中同样存在（同一批预编译库），可直接 extern 引用。
 *
 * 输出标签：与 RT-Thread 移植侧保持同名，方便 diff：
 *   [FRAME] 捕获描述符内容（扫描中，30ms 采样，抓到即停）
 *   [SCAN]  lmac14/all15/elapsed（wDevCtrl+56/+60 计数）
 *   [GSCAN] g_scan 登记状态（bssid/flag/cur/total）
 *   [WFUNC] pp_wdev_funcs 帧分发表
 *   [RXDMP] free_heap + 链表头缓冲内容
 *
 * 对比判定表（移植侧日志 vs 官方基线日志）：
 *   - 官方能捕获 [FRAME]（bit30=1 描述符+帧内容）而移植侧抓不到 → DMA/PHY 层差异
 *   - 双方都能捕获但帧内容不同（官方=合法 beacon 0x80 0x00，移植侧=垃圾）→ RF 解调质量
 *   - 双方帧内容相同但官方 g_scan 登记而我们不登记 → net80211/登记路径差异
 *     （此时查 OSI 适配层：esp_event/queue/ppTask 优先级等）
 */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "esp_timer.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* ===== 与预编译固件共享的符号（官方链接同样存在） ===== */
extern uint32_t wDevCtrl[];            /* libpp.a: RX 链表/计数 */
extern unsigned char g_scan;           /* libnet80211.a: 扫描登记状态 */
extern uint32_t pp_wdev_funcs;         /* libpp.a: 帧分发函数表 */

/* ===== 帧采样器（扫描中 200µs 采样，抓满 4 帧即停） =====
   第145轮：2ms 实测命中窗口极短（15 帧 2.5s 内仅命中 1 次），降到 200µs；
   已证实帧数据在缓冲+92（rxctrl=92B 头之后），FC=0x0050 Probe Response 合法。 */
#define DIAG_SAMPLER_MAX_CAP 4
#define DIAG_SAMPLER_PERIOD_US 200

static esp_timer_handle_t s_diag_timer;
static volatile uint32_t s_diag_cap_count;

static void diag_frame_sampler_cb(void *arg)
{
    uint32_t head = wDevCtrl[0];
    uint32_t node = head;

    (void)arg;
    if (head < 0x40800000 || head >= 0x40880000) return;

    for (int i = 0; i < 256; i++) {
        volatile uint32_t *d = (volatile uint32_t *)node;
        uint32_t flags = d[0];
        uint32_t next = d[2];
        if ((flags >> 30) & 1) {                       /* bit30 = 有数据 */
            uint32_t buf = d[1];
            if (buf >= 0x40800000 && buf < 0x40880000) {
                volatile uint8_t *fb = (volatile uint8_t *)buf;
                s_diag_cap_count++;
                printf("[FRAME#%u] desc@0x%08x flags=0x%08x buf=0x%08x lmac14=%u all15=%u\n",
                       (unsigned)s_diag_cap_count,
                       (unsigned)node, (unsigned)flags, (unsigned)buf,
                       (unsigned)wDevCtrl[14], (unsigned)wDevCtrl[15]);
                printf("[FRAME] buf[0..15]=%02x %02x %02x %02x %02x %02x %02x %02x "
                       "%02x %02x %02x %02x %02x %02x %02x %02x\n",
                       fb[0], fb[1], fb[2], fb[3], fb[4], fb[5], fb[6], fb[7],
                       fb[8], fb[9], fb[10], fb[11], fb[12], fb[13], fb[14], fb[15]);
                printf("[FRAME] 帧头[88..119]=%02x %02x %02x %02x %02x %02x %02x %02x "
                       "%02x %02x %02x %02x %02x %02x %02x %02x "
                       "%02x %02x %02x %02x %02x %02x %02x %02x "
                       "%02x %02x %02x %02x %02x %02x %02x %02x\n",
                       fb[88], fb[89], fb[90], fb[91], fb[92], fb[93], fb[94], fb[95],
                       fb[96], fb[97], fb[98], fb[99], fb[100], fb[101], fb[102], fb[103],
                       fb[104], fb[105], fb[106], fb[107], fb[108], fb[109], fb[110], fb[111],
                       fb[112], fb[113], fb[114], fb[115], fb[116], fb[117], fb[118], fb[119]);
            }
            if (s_diag_cap_count >= DIAG_SAMPLER_MAX_CAP) {
                if (s_diag_timer) esp_timer_stop(s_diag_timer);   /* 抓满即停 */
            }
            return;
        }
        if (next == head || next == node ||
            next < 0x40800000 || next >= 0x40880000) break;
        node = next;
    }
}

void diag_baseline_start(void)
{
    esp_timer_create_args_t args = {
        .callback = diag_frame_sampler_cb,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "diag_frame",
        .skip_unhandled_events = true,
    };
    s_diag_cap_count = 0;
    if (esp_timer_create(&args, &s_diag_timer) == ESP_OK) {
        esp_timer_start_periodic(s_diag_timer, DIAG_SAMPLER_PERIOD_US);   /* 2ms */
    }
}

void diag_baseline_stop(void)
{
    if (s_diag_timer) {
        esp_timer_stop(s_diag_timer);
    }
    /* 扫描结束观测（与移植侧同名标签） */
    printf("[SCAN] lmac14=%u all15=%u wdev0=0x%08x free_heap=%u\n",
           (unsigned)wDevCtrl[14], (unsigned)wDevCtrl[15],
           (unsigned)wDevCtrl[0], (unsigned)esp_get_free_heap_size());
    {
        uint32_t gscan = *(volatile uint32_t *)&g_scan;
        if (gscan >= 0x40800000 && gscan < 0x40880000) {
            volatile uint8_t *gs = (volatile uint8_t *)gscan;
            printf("[GSCAN] bssid[156..161]=%02x %02x %02x %02x %02x %02x flag[162]=%u cur=%u total=%u\n",
                   gs[156], gs[157], gs[158], gs[159], gs[160], gs[161],
                   (unsigned)gs[162], (unsigned)gs[69], (unsigned)gs[72]);
        }
    }
    {
        uint32_t wf = pp_wdev_funcs;
        if (wf >= 0x40800000 && wf < 0x40880000) {
            volatile uint32_t *tbl = (volatile uint32_t *)wf;
            printf("[WFUNC] pp_wdev_funcs=0x%08x off380..428: %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x\n",
                   (unsigned)wf,
                   (unsigned)tbl[95], (unsigned)tbl[96], (unsigned)tbl[97], (unsigned)tbl[98],
                   (unsigned)tbl[99], (unsigned)tbl[100], (unsigned)tbl[101], (unsigned)tbl[102],
                   (unsigned)tbl[103], (unsigned)tbl[104], (unsigned)tbl[105], (unsigned)tbl[106],
                   (unsigned)tbl[107]);
        }
    }
    /* 第145轮：描述符空闲态对比（扫描结束）——移植侧空闲态恒 0x81a906a4（bit30=0），
       官方空闲态应一致；若不一致说明描述符初始化/重武装配置有差异。 */
    {
        uint32_t head = wDevCtrl[0];
        if (head >= 0x40800000 && head < 0x40880000) {
            for (int k = 0; k < 4; k++) {
                volatile uint32_t *d = (volatile uint32_t *)(head + k * 12);
                uint32_t fl = d[0];
                uint32_t buf = d[1];
                uint32_t nxt = d[2];
                printf("[DDMP] 项%d: flags=0x%08x(bit31=OWN bit30=data) buf=0x%08x next=0x%08x\n",
                       k, (unsigned)fl, (unsigned)buf, (unsigned)nxt);
                if (buf >= 0x40800000 && buf < 0x40880000) {
                    volatile uint8_t *fb = (volatile uint8_t *)buf;
                    printf("[DDMP]   buf[0..15]=%02x %02x %02x %02x %02x %02x %02x %02x "
                           "%02x %02x %02x %02x %02x %02x %02x %02x\n",
                           fb[0], fb[1], fb[2], fb[3], fb[4], fb[5], fb[6], fb[7],
                           fb[8], fb[9], fb[10], fb[11], fb[12], fb[13], fb[14], fb[15]);
                    printf("[DDMP]   +88..119=%02x %02x %02x %02x %02x %02x %02x %02x "
                           "%02x %02x %02x %02x %02x %02x %02x %02x "
                           "%02x %02x %02x %02x %02x %02x %02x %02x "
                           "%02x %02x %02x %02x %02x %02x %02x %02x\n",
                           fb[88], fb[89], fb[90], fb[91], fb[92], fb[93], fb[94], fb[95],
                           fb[96], fb[97], fb[98], fb[99], fb[100], fb[101], fb[102], fb[103],
                           fb[104], fb[105], fb[106], fb[107], fb[108], fb[109], fb[110], fb[111],
                           fb[112], fb[113], fb[114], fb[115], fb[116], fb[117], fb[118], fb[119]);
                }
            }
        }
    }
    if (s_diag_cap_count > 0) {
        printf("[FRAME] 捕获汇总: %u帧（2ms 采样，抓满 4 帧即停）\n", (unsigned)s_diag_cap_count);
    } else {
        printf("[FRAME] 2ms 采样全程未捕获 bit30=1 描述符\n");
    }
}
