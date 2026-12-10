/*
 * SPDX-FileCopyrightText: 2020-2023 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdint.h>
#include <stddef.h>
#include <assert.h>
#include <rtthread.h>
#include "soc/soc.h"
#include "riscv/interrupt.h"
#include "soc/interrupt_reg.h"
#include "riscv/csr.h"
#include "esp_attr.h"
#include "riscv/rv_utils.h"


#if SOC_INT_CLIC_SUPPORTED

/**
 * If the target is using the CLIC as the interrupt controller, we have 32 external interrupt lines and 16 internal
 * lines. Let's consider the internal ones reserved and not mappable to any handler.
 */
#define RV_EXTERNAL_INT_COUNT   32
#define RV_EXTERNAL_INT_OFFSET  (CLIC_EXT_INTR_NUM_OFFSET)

#else // !SOC_INT_CLIC_SUPPORTED

/**
 * In the case of INTC, all the interrupt lines are dedicated to external peripherals, so the offset is 0.
 * In the case of PLIC, the reserved interrupts are not contiguous, moreover, they are already marked as
 * unusable by the interrupt allocator, so the offset can also be 0 here.
 */
#define RV_EXTERNAL_INT_COUNT   32
#define RV_EXTERNAL_INT_OFFSET  0

/* Since DR_REG_INTERRUPT_CORE0_BASE is not defined on some single-core targets, use the former
 * DR_REG_INTERRUPT_BASE macro instead. */
#ifndef DR_REG_INTERRUPT_CORE0_BASE
#define DR_REG_INTERRUPT_CORE0_BASE DR_REG_INTERRUPT_BASE
#endif // DR_REG_INTERRUPT_CORE0_BASE


#endif // SOC_INT_CLIC_SUPPORTED


typedef struct {
    intr_handler_t handler;
    void *arg;
} intr_handler_item_t;

static intr_handler_item_t s_intr_handlers[SOC_CPU_CORES_NUM][RV_EXTERNAL_INT_COUNT];


static inline void assert_valid_rv_int_num(int rv_int_num)
{
#if !SOC_INT_CLIC_SUPPORTED
    assert(rv_int_num != 0 && "Invalid CPU interrupt number");
#endif
    assert(rv_int_num < RV_EXTERNAL_INT_COUNT && "Invalid CPU interrupt number");
}


static intr_handler_item_t* intr_get_item(int int_no)
{
    assert_valid_rv_int_num(int_no);

    const uint32_t id = rv_utils_get_core_id();

    return &s_intr_handlers[id][int_no];
}

/*************************** Software interrupt dispatcher ***************************/

void intr_handler_set(int int_no, intr_handler_t fn, void *arg)
{
    intr_handler_item_t* item = intr_get_item(int_no);

    *item = (intr_handler_item_t) {
        .handler = fn,
        .arg = arg
    };
}

intr_handler_t intr_handler_get(int rv_int_num)
{
    const intr_handler_item_t* item = intr_get_item(rv_int_num);
    return item->handler;
}

void *intr_handler_get_arg(int rv_int_num)
{
    const intr_handler_item_t* item = intr_get_item(rv_int_num);
    return item->arg;
}

/* called from vectors.S */
static volatile uint32_t s_line_cnt[32] = {0};
static int s_wifi_printed = 0;

/* 第46轮：查询某中断线的累计触发次数（供扫描结束诊断打印） */
uint32_t rt_int_line_cnt_get(int line)
{
    if (line < 0 || line >= 32) {
        return 0;
    }
    return s_line_cnt[line];
}

void _global_interrupt_handler(intptr_t sp, int mcause)
{
    /* mcause contains the interrupt number that triggered the current interrupt, this number
     * also take into account local/internal interrupt, however, this should not happen in practice,
     * since we never map any peripheral to those. */
    assert(mcause >= RV_EXTERNAL_INT_OFFSET && "Interrupt sources must not be mapped to local interrupts");
    /* 诊断（第46轮）：逐线中断计数。line1=WiFi RX(固件), line9=systick, line11=esp_timer。
       WiFi 扫描期间 line1 计数为 0 → RX 中断从未触发（固件接收路径死）；>0 但 0 AP → RF/PHY 层。 */
    {
        int rv_int = mcause - RV_EXTERNAL_INT_OFFSET;
        if (rv_int >= 0 && rv_int < 32) {
            s_line_cnt[rv_int]++;
            if (rv_int == 1) {
                s_wifi_printed = 1;
                /* [IRQ] line1 计数打印已禁用（第116轮：ISR 内 rt_kprintf 阻塞中断路径） */
            }
        }
    }
    /* 第120轮修复（0 AP 终极根因）：移除 handler 前的 MAC/PWR 事件采样读。
       0x600a4c48（MAC INT_ST）与 0x600ad0b0（PWR INT_ST）是【读清(RC)】型寄存器——
       任何读操作都会清除事件位。第86轮的 line1_mac_pre 采样在固件 ISR（wDev_ProcessFiq）
       之前读 0x4c48 → 把固件 RX 完成事件（bit14）读清了 → 固件 ISR 再读得到 0 → s0=0
       → lmacProcessRxSucData 永不调用 → lmac14=0 → 0 AP。
       证据链：第3次烧录日志 pre MAC=0x4020（bit14 置位）但固件 RX 计数恒 0；
       反汇编固件 hal_mac_interrupt_get_event = 纯 lw 读 0x4c48——若事件已被读清则固件永远
       看不到。v5.1.1 时代同样存在此 pre 采样（README 第86轮），故 100+ 轮固件 RX 从未工作。
       移除采样后固件 ISR 成为 0x4c48 的第一个读者，完整拿到事件。 */
    const intr_handler_item_t* item = intr_get_item(mcause - RV_EXTERNAL_INT_OFFSET);
    if (item->handler) {
        (*item->handler)(item->arg);
    }
    /* line1 附源处理（第119/120轮）：MAC 事件不兜底清除（固件自行处理）；
       PWR 事件写回 0x600ad0b4 清除且保留 TSF 使能位 bit7/6/5（第98轮，防 TSF 丢失）。
       固件 ISR 已清事件，此处 pwr_st 通常为 0；若 PWR 残留（非固件处理位）则清除。 */
    if ((mcause - RV_EXTERNAL_INT_OFFSET) == 1) {
        uint32_t pwr_st = REG_READ(0x600ad0b0);
        if (pwr_st) {
            uint32_t cur = REG_READ(0x600ad0b4);
            REG_WRITE(0x600ad0b4, (cur & 0xE0) | (pwr_st & ~0xE0));   /* 保留 bit7/6/5(TSF)，清其余 */
        }
    }
}

/*************************** RISC-V interrupt enable/disable ***************************/

void intr_matrix_route(int intr_src, int intr_num)
{
    assert_valid_rv_int_num(intr_num);

    if (rv_utils_get_core_id() == 0) {
        REG_WRITE(DR_REG_INTERRUPT_CORE0_BASE + 4 * intr_src, intr_num + RV_EXTERNAL_INT_OFFSET);
    }
#if SOC_CPU_CORES_NUM > 1
    else {
        REG_WRITE(DR_REG_INTERRUPT_CORE1_BASE + 4 * intr_src, intr_num + RV_EXTERNAL_INT_OFFSET);
    }
#endif // SOC_CPU_CORES_NUM > 1
}

// CLIC for each interrupt line provides a IE register
// this api is not used
#if !SOC_INT_CLIC_SUPPORTED
uint32_t esprv_intc_get_interrupt_unmask(void)
{
    return REG_READ(INTERRUPT_CORE0_CPU_INT_ENABLE_REG);
}
#endif

/*************************** ESP-RV Interrupt Controller ***************************/


#if SOC_INT_CLIC_SUPPORTED

enum intr_type esprv_intc_int_get_type(int rv_int_num)
{
    uint32_t intr_type_reg = REG_GET_FIELD(CLIC_INT_CTRL_REG(rv_int_num + RV_EXTERNAL_INT_OFFSET), CLIC_INT_ATTR_TRIG);
    return (intr_type_reg & 1) ? INTR_TYPE_EDGE : INTR_TYPE_LEVEL;
}

int esprv_intc_int_get_priority(int rv_int_num)
{
    uint32_t intr_priority_reg = REG_GET_FIELD(CLIC_INT_CTRL_REG(rv_int_num + RV_EXTERNAL_INT_OFFSET), CLIC_INT_CTL);
    return (intr_priority_reg >> (8 - NLBITS));
}


bool esprv_intc_int_is_vectored(int rv_int_num)
{
    const uint32_t shv = REG_GET_FIELD(CLIC_INT_CTRL_REG(rv_int_num + RV_EXTERNAL_INT_OFFSET), CLIC_INT_ATTR_SHV);
    return shv != 0;
}

void esprv_intc_int_set_vectored(int rv_int_num, bool vectored)
{
    REG_SET_FIELD(CLIC_INT_CTRL_REG(rv_int_num + RV_EXTERNAL_INT_OFFSET), CLIC_INT_ATTR_SHV, vectored ? 1 : 0);
}


#else // !SOC_INT_CLIC_SUPPORTED

enum intr_type esprv_intc_int_get_type(int rv_int_num)
{
    uint32_t intr_type_reg = REG_READ(INTERRUPT_CORE0_CPU_INT_TYPE_REG);
    return (intr_type_reg & (1 << rv_int_num)) ? INTR_TYPE_EDGE : INTR_TYPE_LEVEL;
}

int esprv_intc_int_get_priority(int rv_int_num)
{
    uint32_t intr_priority_reg = REG_READ(INTC_INT_PRIO_REG(rv_int_num));
    return intr_priority_reg;
}

#endif // SOC_INT_CLIC_SUPPORTED

/*************************** Exception names. Used in .gdbinit file. ***************************/

const char *riscv_excp_names[16] __attribute__((used)) = {
    "misaligned_fetch",
    "fault_fetch",
    "illegal_instruction",
    "breakpoint",
    "misaligned_load",
    "fault_load",
    "misaligned_store",
    "fault_store",
    "user_ecall",
    "supervisor_ecall",
    "hypervisor_ecall",
    "machine_ecall",
    "exec_page_fault",
    "load_page_fault",
    "reserved",
    "store_page_fault"
};
