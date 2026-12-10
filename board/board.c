/*
 * Copyright (c) 2021-2022, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2022-06-02     TDY     first version
 */

#include <rtthread.h>
#include "hal/systimer_hal.h"
#include "hal/systimer_ll.h"
#include "esp_private/panic_internal.h"
#include "esp_private/systimer.h"
#include "esp_private/periph_ctrl.h"
#include "esp_intr_alloc.h"
#include "esp_attr.h"

static systimer_hal_context_t systimer_hal;
IRAM_ATTR void rt_SysTickIsrHandler(void *arg)   //定时器中断函数（实现时钟节拍）
{
    systimer_ll_clear_alarm_int(systimer_hal.dev, SYSTIMER_ALARM_OS_TICK_CORE0);
    rt_interrupt_enter();  //rt_interrupt_enter函数用于通知OS，当前已经进入了中断状态。
    rt_tick_increase();    //每经过一个时钟节拍，全局变量 rt_tick 的值就会加 1。然后检查当前线程的时间片是否用完，以及是否有定时器超时。如果当前线程的时间片用完，则进行同优先级线程之间的切换。
    rt_interrupt_leave();  //rt_interrupt_leave函数用于通知OS，已经离开中断状态
}

void rt_hw_systick_init(void)
{ 
    //                    /*中断源*/                        /*指定特定级别或触发方法*/                   /*中断处理程序和中断服务例程*  /*传递给中断处理程序的可选参数*/ 
    // 注意：不要加 ESP_INTR_FLAG_IRAM。
    // ESP32-C3/C6 的 spi_flash 驱动在每次 flash 操作（NVS 读写等）时都会禁用缓存并屏蔽"非IRAM安全"中断，
    // 只保留带 ESP_INTR_FLAG_IRAM 的中断。若 systick 带该标志，则 flash 缓存被挂起的窗口内 systick 仍会触发，
    // 与缓存恢复/中断开关产生竞态，曾导致 NVS 初始化时在页面读取处随机卡死。
    // 去掉该标志后，flash 操作期间 systick 会被屏蔽（tick 短暂暂停，可接受），消除该竞态。
    esp_intr_alloc(ETS_SYSTIMER_TARGET0_EDGE_INTR_SOURCE, ESP_INTR_FLAG_LEVEL1, rt_SysTickIsrHandler, &systimer_hal, NULL); 
    /*驱动程序可以调用esp_intr_alloc（或 esp_intr_alloc_sintrstatus）为某个外设分配一个中断。它可以通过一个传递给该函数的标志设置所分配中断的类型，指明指定的等级或者触发方法。
    然后中断分配代码会知道一个可用的中断，使用中断复用矩阵将它与外设挂在一起，并安装驱动程序传递给它的中断 hander 和 ISR。*/
    periph_module_enable(PERIPH_SYSTIMER_MODULE); //通过取消时钟门控并取消复位信号来启用外围模块（系统时钟模块）。
    systimer_hal_init(&systimer_hal);            //系统时钟hal库初始化（要加C6的进去）
    systimer_hal_tick_rate_ops_t ops = {
            .ticks_to_us = systimer_ticks_to_us,           //时钟周期转换为一微秒为单位的时间
            .us_to_ticks = systimer_us_to_ticks,           //以微妙为单位的时间转换为时钟周期 
    };
    systimer_hal_set_tick_rate_ops(&systimer_hal, &ops);  //设置时钟周期（将ops里的ticks_to_us和us_to_ticks转换为systimer_hal的）
    systimer_ll_set_counter_value(systimer_hal.dev, SYSTIMER_COUNTER_OS_TICK , 0);
    systimer_ll_apply_counter_value(systimer_hal.dev, SYSTIMER_COUNTER_OS_TICK );
    systimer_hal_connect_alarm_counter(&systimer_hal, SYSTIMER_ALARM_OS_TICK_CORE0, SYSTIMER_COUNTER_OS_TICK );//将报警装置连接到所选计数器
    systimer_hal_set_alarm_period(&systimer_hal, SYSTIMER_ALARM_OS_TICK_CORE0, 1000000UL / RT_TICK_PER_SECOND); //设置报警周期的值
    systimer_hal_select_alarm_mode(&systimer_hal, SYSTIMER_ALARM_OS_TICK_CORE0, SYSTIMER_ALARM_MODE_PERIOD);  //选择报警模式
    systimer_hal_counter_can_stall_by_cpu(&systimer_hal, 1, 0, true);  //设置当CPU被调试器暂停时计数器是否应停止
    systimer_hal_enable_alarm_int(&systimer_hal, SYSTIMER_ALARM_OS_TICK_CORE0);  //使能报警中断
    systimer_hal_enable_counter(&systimer_hal, SYSTIMER_COUNTER_OS_TICK );  //使能系统时间计数器
}

#include "esp_rom_sys.h"
#include "hal/cache_hal.h"
#include "hal/mmu_hal.h"
#include "hal/mmu_ll.h"
#include "esp32c6/rom/cache.h"
#include "soc/extmem_reg.h"
#include "soc/ext_mem_defs.h"

/* WiFi Cache error 诊断（第 23 轮，见 README 第三十三节）：
 * 崩溃点 = 读 flash rodata 0x420d8bc8（wlog 字符串页 0x420d0000）时 Cache error。
 * 本轮用实测数据判定：该页 MMU 映射是否有效、autoload 是否使能、开机时是否可读。 */
void wifi_cache_diag(const char *tag)
{
    uint32_t autoload = REG_READ(EXTMEM_L1_CACHE_AUTOLOAD_CTRL_REG);
    rt_kprintf("[DIAG:%s] AUTOLOAD_CTRL=0x%08x ENA=%u\r\n", tag, autoload,
               (autoload >> EXTMEM_L1_CACHE_AUTOLOAD_ENA_S) & 1);

    rt_kprintf("[DIAG:%s] MMU entries (vaddr->paddr):\r\n", tag);
    for (int i = 0; i < 16; i++) {
        uint32_t vaddr = SOC_MMU_IBUS_VADDR_BASE + (uint32_t)i * SOC_MMU_PAGE_SIZE;
        uint32_t entry = mmu_ll_read_entry(0, mmu_ll_get_entry_id(0, vaddr));
        rt_kprintf("  0x%08x -> 0x%05x\r\n", vaddr, entry);
    }

    /* 探针读段 0 起始（_rodata_reserved_start，符号引用）——保证在已映射页内。
       第63轮修正：原硬编码 0x420d8bc8（wlog 字符串）在布局前移（段 0 起始 0x420b0020→0x420a0020，
       rodata 结束 0x420c4448）后落在未映射页 → 读它即 Cache error 崩溃（回归）。
       改用符号让探针地址自动跟随链接布局。 */
    extern int _rodata_reserved_start;
    volatile uint8_t *p = (volatile uint8_t *)&_rodata_reserved_start;
    rt_kprintf("[DIAG:%s] probe 0x%08x bytes: %02x %02x %02x %02x %02x %02x %02x %02x\r\n",
               tag, (unsigned)(uintptr_t)p, p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
}

/* 补齐 bootloader 未映射的 flash rodata MMU 页（Cache error 根治，见 README 第三十四节）：
 * bootloader 对 bin 段 0（vaddr 0x420b0020 ↔ flash paddr 0x10020，len 0x2a448）
 * 的 MMU 映射只覆盖前 128KB（32KB 页 entry 22-25），.rodata_wlog_* 落在未映射的
 * vaddr 0x420d0000+ 页（entry 26/27）→ 读固件日志字符串即 Cache error（MCAUSE=0x19）。
 * 按 MMU 当前页大小，把段 0 覆盖的全部页按 vaddr/paddr 同余规则补齐。 */
void wifi_mmu_fix(void)
{
    extern int _rodata_reserved_start;
    extern int _rodata_reserved_end;

    uint32_t page = mmu_hal_pages_to_bytes(0, 1);               /* 当前 MMU 页大小（C6 实际 32KB） */
    uint32_t vbase = (uint32_t)&_rodata_reserved_start;          /* 段 0 vaddr 基址 0x420b0020 */
    uint32_t vstart = vbase & ~(page - 1);                       /* 页对齐起点 */
    uint32_t vend = (uint32_t)&_rodata_reserved_end;
    /* bin 段 0 的 flash paddr（esptool：app@0x10000 后第一个段，段头 0x20 字节） */
    const uint32_t pbase = 0x10020;
    uint32_t fixed = 0;

    for (uint32_t v = vstart; v < vend; v += page) {
        uint32_t entry = mmu_ll_get_entry_id(0, v);
        if (mmu_ll_read_entry(0, entry) == 0) {
            uint32_t paddr = pbase + (v - vbase);
            mmu_ll_write_entry(0, entry, mmu_ll_format_paddr(0, paddr, MMU_TARGET_FLASH0),
                               MMU_TARGET_FLASH0);
            rt_kprintf("[MMU-fix] v=0x%08x entry=%u paddr=0x%05x\r\n", v, entry, paddr);
            fixed++;
        }
    }
    if (fixed) {
        Cache_Invalidate_Addr(vstart, vend - vstart);
        rt_kprintf("[MMU-fix] %u entries fixed, cache invalidated\r\n", fixed);
    }
}

void rt_hw_board_init(void)
{
    /* flash cache 上下文初始化（见 README 第三十二节）：
     * cache_hal_resume() 依赖 ctx（autoload 状态），ctx 由 cache_hal_init() 从硬件
     * 寄存器捕获。bootloader 调用过，但本 BSP 的 app 入口（call_start_cpu0）未调用，
     * 必须在任何 flash 挂起/恢复之前补初始化（该修复本身不足以解决 Cache error，
     * 根因是 MMU 缺页，见下方 wifi_mmu_fix）。 */
    cache_hal_init();

    /* 补齐 bootloader 缺失的 rodata MMU 页（第 24 轮实测：段 0 覆盖 vaddr 0x420b0020-
     * 0x420da468，但 MMU 只映射前 4 个 32KB 页，0x420d0000+ 页缺失 → 读 wlog 字符串
     * Cache error）。必须先于任何对 0x420d0000+ 的访问执行。 */
    wifi_mmu_fix();

    /* 启用 RT-Thread 共用堆（NVS/WiFi 跨堆崩溃的根治，见 README 第十二节）：
     * port.c 的 heap_caps_malloc 在 s_rt_heap_ready==0 时使用 4096B 的 s_early_heap 静态堆，
     * 而 rt_heap_adapter_set_ready() 此前从未被调用 → ESP 侧 malloc 全部挤占 early_heap，
     * NVS 第 5 次 512B 分配耗尽 early_heap → 分配失败 + early_heap 指针被误交给 rt_heap 的
     * rt_smem_free → 断言/panic/挂死。此处 rt_heap 已由 startup 的 rt_system_heap_init()
     * 初始化完毕，调用安全。 */
    extern void rt_heap_adapter_set_ready(void);
    rt_heap_adapter_set_ready();

    /* 第117轮：移除 wifi_cache_diag("boot") 诊断（第23轮 Cache error 问题已解决，
       保留功能修复 wifi_mmu_fix()，只去掉 MMU dump 输出） */

    rt_hw_systick_init();
    /* Board underlying hardware initialization 板底层硬件初始化*/
#ifdef RT_USING_COMPONENTS_INIT
    rt_components_board_init(); //在该功能中，将调用板级初始化功能，以完成板载外设的初始化。
#endif
#if defined(RT_USING_CONSOLE) && defined(RT_USING_DEVICE)
    rt_console_set_device(RT_CONSOLE_DEVICE_NAME);  //此功能将设备设置为控制台设备。将设备设置为控制台后，rt_kprintf的所有输出都将重定向到此新设备。
#endif
}
