/*
 * SPDX-FileCopyrightText: 2017-2021 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <sys/param.h>
#include "sdkconfig.h"
#include "esp_timer_impl.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_compiler.h"
#include "soc/periph_defs.h"
#include "soc/soc_caps.h"
#include "esp_private/esp_clk.h"
#include "esp_private/systimer.h"
#include "esp_private/periph_ctrl.h"
// #include "freertos/FreeRTOS.h"
#include "port.h"
#include "hal/systimer_ll.h"
#include "hal/systimer_types.h"
#include "hal/systimer_hal.h"
#include "soc/plic_reg.h"
#include "soc/interrupt_reg.h"
#include "soc/systimer_reg.h"
#include "riscv/rv_utils.h"
#include <rtthread.h>

/**
 * @file esp_timer_systimer.c
 * @brief Implementation of esp_timer using systimer.
 *
 * This timer is a 64-bit up-counting timer, with a programmable compare value (called 'alarm' hereafter).
 * When the timer reaches compare value, interrupt is raised.
 * The timer can be configured to produce an edge interrupt.
 *
 * @note systimer counter0 and alarm2 are adopted to implemented esp_timer
 */

static const char *TAG = "esp_timer_systimer";

/* Interrupt handle returned by the interrupt allocator */
static intr_handle_t s_timer_interrupt_handle;

/* Function from the upper layer to be called when the interrupt happens.
 * Registered in esp_timer_impl_init.
 */
static intr_handler_t s_alarm_handler = NULL;

/* Systimer HAL layer object */
static systimer_hal_context_t systimer_hal;

/* 报警中断触发计数（诊断：扫描卡死是否因定时器中断未触发，README 第四十一节） */
volatile uint32_t s_alarm_fire_count = 0;
uint32_t esp_timer_alarm_fire_count_get(void) { return s_alarm_fire_count; }

/* Spinlock used to protect access to the hardware registers. */
// static portMUX_TYPE s_time_update_lock = portMUX_INITIALIZER_UNLOCKED;

void esp_timer_impl_lock(void)
{
    rtt_enter_critical();
}

void esp_timer_impl_unlock(void)
{
    rtt_exit_critical();
}

uint64_t IRAM_ATTR esp_timer_impl_get_counter_reg(void)
{
    return systimer_hal_get_counter_value(&systimer_hal, SYSTIMER_COUNTER_ESPTIMER);
}

int64_t IRAM_ATTR esp_timer_impl_get_time(void)
{
    // we hope the execution time of this function won't > 1us
    // thus, to save one function call, we didn't use the existing `systimer_hal_get_time`
    return systimer_hal.ticks_to_us(systimer_hal_get_counter_value(&systimer_hal, SYSTIMER_COUNTER_ESPTIMER));
}

int64_t esp_timer_get_time(void) __attribute__((alias("esp_timer_impl_get_time")));

void IRAM_ATTR esp_timer_impl_set_alarm_id(uint64_t timestamp, unsigned alarm_id)
{
    static uint64_t timestamp_id[2] = { UINT64_MAX, UINT64_MAX };
    rtt_enter_critical();
    timestamp_id[alarm_id] = timestamp;
    timestamp = MIN(timestamp_id[0], timestamp_id[1]);
    systimer_hal_set_alarm_target(&systimer_hal, SYSTIMER_ALARM_ESPTIMER, timestamp);
    /* 诊断（README 第四十五节）：counter0 是否递增、alarm 是否武装、CPU 中断使能、
       矩阵路由（TARGET0=systick 工作 vs TARGET2=esp_timer 不工作 的对比）。 */
    if (s_alarm_fire_count == 0) {
        uint64_t n1 = esp_timer_impl_get_counter_reg();
        uint64_t n2 = esp_timer_impl_get_counter_reg();
        uint32_t mie = 0;
#if __riscv_xlen == 32
        __asm__ volatile("csrr %0, mie" : "=r"(mie));
#endif
        uint32_t route0 = REG_READ(DR_REG_INTERRUPT_MATRIX_BASE + 4 * ETS_SYSTIMER_TARGET0_EDGE_INTR_SOURCE);
        uint32_t route2 = REG_READ(DR_REG_INTERRUPT_MATRIX_BASE + 4 * ETS_SYSTIMER_TARGET2_EDGE_INTR_SOURCE);
        /* [TIMER] set_alarm/matrix 诊断打印已禁用 */
        /* [TIMER] set_alarm/matrix 诊断打印已禁用 */
        /* 最终诊断（README 第四十八节）：target_conf[2] —— bit30=period_mode(0=oneshot)、
           bit31=unit_sel(0=counter0)。这是 alarm2 硬件比较/连接的最后一处未验证配置。 */
        /* [TIMER] set_alarm/matrix 诊断打印已禁用 */
    }
    rtt_exit_critical();
}

void IRAM_ATTR esp_timer_impl_set_alarm(uint64_t timestamp)
{
    // esp_timer_impl_set_alarm_id(timestamp, 0);
}

static void IRAM_ATTR timer_alarm_isr(void *arg)
{
    // clear the interrupt
    systimer_ll_clear_alarm_int(systimer_hal.dev, SYSTIMER_ALARM_ESPTIMER);
    s_alarm_fire_count++;
    /* Call the upper layer handler */
    (*s_alarm_handler)(arg);
}

void IRAM_ATTR esp_timer_impl_update_apb_freq(uint32_t apb_ticks_per_us)
{
#if !SOC_SYSTIMER_FIXED_DIVIDER
    systimer_hal_on_apb_freq_update(&systimer_hal, apb_ticks_per_us);
#endif
}

void esp_timer_impl_set(uint64_t new_us)
{
    // rtt_enter_critical();
    // systimer_counter_value_t new_count = {
    //     .val = systimer_hal.us_to_ticks(new_us),
    // };
    // systimer_ll_set_counter_value(systimer_hal.dev, SYSTIMER_COUNTER_ESPTIMER, new_count.val);
    // systimer_ll_apply_counter_value(systimer_hal.dev, SYSTIMER_COUNTER_ESPTIMER);
    // rtt_exit_critical();
}

void esp_timer_impl_advance(int64_t time_diff_us)
{
    // rtt_enter_critical();
    // systimer_hal_counter_value_advance(&systimer_hal, SYSTIMER_COUNTER_ESPTIMER, time_diff_us);
    // rtt_exit_critical();
}

esp_err_t esp_timer_impl_early_init(void)
{
    periph_module_enable(PERIPH_SYSTIMER_MODULE);
    systimer_hal_tick_rate_ops_t ops = {
        .ticks_to_us = systimer_ticks_to_us,
        .us_to_ticks = systimer_us_to_ticks,
    };
    systimer_hal_init(&systimer_hal);
    systimer_hal_set_tick_rate_ops(&systimer_hal, &ops);

#if !SOC_SYSTIMER_FIXED_DIVIDER
    assert(esp_clk_xtal_freq() == (40 * 1000000) &&
           "update the step for xtal to support other XTAL:APB frequency ratios");
    systimer_hal_set_steps_per_tick(&systimer_hal, 0, 2); // for xtal
    systimer_hal_set_steps_per_tick(&systimer_hal, 1, 1); // for pll
#endif

    systimer_hal_enable_counter(&systimer_hal, SYSTIMER_COUNTER_ESPTIMER);
    systimer_hal_select_alarm_mode(&systimer_hal, SYSTIMER_ALARM_ESPTIMER, SYSTIMER_ALARM_MODE_ONESHOT);
    systimer_hal_connect_alarm_counter(&systimer_hal, SYSTIMER_ALARM_ESPTIMER, SYSTIMER_COUNTER_ESPTIMER);

    /* 诊断（README 第四十三节）：early_init 是否执行 + counter0 是否运行 */
    uint32_t c0 = systimer_ll_get_counter_value_low(systimer_hal.dev, SYSTIMER_COUNTER_ESPTIMER);
    rt_kprintf("[TIMER] early_init done conf=0x%08x counter0_lo=0x%08x\r\n",
               (unsigned)systimer_hal.dev->conf.val, (unsigned)c0);

    return ESP_OK;
}

esp_err_t esp_timer_impl_init(intr_handler_t alarm_handler)
{
    s_alarm_handler = alarm_handler;
    const int interrupt_lvl = (1 << CONFIG_ESP_TIMER_INTERRUPT_LEVEL) & ESP_INTR_FLAG_LEVELMASK;
#if SOC_SYSTIMER_INT_LEVEL
    int int_type = 0;
#else
    int int_type = ESP_INTR_FLAG_EDGE;
#endif // SOC_SYSTIMER_INT_LEVEL
    /* 注意：不申请 ESP_INTR_FLAG_IRAM 与 ESP_INTR_FLAG_INTRDISABLED（与 board.c systick 相同策略）：
       1) flash 操作（NVS/PHY 校准）期间 cache 被挂起且非 IRAM 中断被屏蔽，
          带 IRAM 标志的中断会在缓存挂起窗口触发，与 flash 读写产生竞态；
       2) INTRDISABLED 会触发 esp_intr_alloc 内的 esp_intr_disable（矩阵路由到
          INT_MUX_DISABLED_INTNO=6）+ 手动 esp_intr_enable（重路由）往返，在 C6/CLIC
          架构下破坏 CPU 线使能（esp_intr_enable 只做矩阵路由，不恢复 CLIC 每线使能）→
          报警中断永不触发 → 扫描驻留定时器永不超时 → SCAN_DONE 永不产生（README 第四十二节）。
          systick 未用 INTRDISABLED 故一直正常。 */
    esp_err_t err = esp_intr_alloc(ETS_SYSTIMER_TARGET2_EDGE_INTR_SOURCE,
                                   int_type | interrupt_lvl,
                                   &timer_alarm_isr, NULL, &s_timer_interrupt_handle);

    if (err != ESP_OK) {
        ESP_EARLY_LOGE(TAG, "esp_intr_alloc failed (0x%x)", err);
        goto err_intr_alloc;
    }

    /* 诊断（README 第四十六节）：esp_timer 分配的中断号 vs PLIC 使能/阈值/优先级。
       C6 是 PLIC 架构（SOC_INT_PLIC_SUPPORTED）。systick(TARGET0->line9) 能工作而
       esp_timer(TARGET2->line11) 不触发 → 对比两者的 intno、PLIC 使能位、阈值与
       优先级（PLIC 触发条件 priority > threshold，prio=1 可能被 THRESH=1 屏蔽）。 */
    if (s_timer_interrupt_handle) {
        int inum = esp_intr_get_intno(s_timer_interrupt_handle);
        /* 读取 systick(TARGET0) 与 esp_timer(TARGET2) 的矩阵路由（第 36 轮：T0->line9, T2->line11） */
        uint32_t route0 = REG_READ(DR_REG_INTERRUPT_MATRIX_BASE + 4 * ETS_SYSTIMER_TARGET0_EDGE_INTR_SOURCE);
        int line0 = (int)(route0 & 0x1f);
    }

    /* TODO: if SYSTIMER is used for anything else, access to SYSTIMER_INT_ENA_REG has to be
    * protected by a shared spinlock. Since this code runs as part of early startup, this
    * is practically not an issue.
    */
    systimer_hal_enable_alarm_int(&systimer_hal, SYSTIMER_ALARM_ESPTIMER);

    /* 自检（README 第四十九节）：隔离验证 alarm2 比较器+中断+ISR 链路。
       不依赖 WiFi 扫描时序——arm alarm2 一次性定时器 5ms → 等 50ms →
       读 int_st bit2 与 fire_count：
       - bit2=1 且 fired>=1 → alarm2 硬件链路正常（扫描卡死另有原因）；
       - bit2=0 → alarm2 比较器/连接/使能层问题 → 需测 period 模式或核对 connect。 */
    {
        uint64_t now_us = systimer_hal_get_time(&systimer_hal, SYSTIMER_COUNTER_ESPTIMER);
        systimer_hal_set_alarm_target(&systimer_hal, SYSTIMER_ALARM_ESPTIMER, now_us + 5000);
        rt_thread_mdelay(50);
        uint32_t st = REG_READ(SYSTIMER_INT_ST_REG);
        uint32_t fired = s_alarm_fire_count;
        if (st & (1 << SYSTIMER_ALARM_ESPTIMER)) {
            systimer_ll_clear_alarm_int(systimer_hal.dev, SYSTIMER_ALARM_ESPTIMER);
        }
        systimer_ll_enable_alarm(systimer_hal.dev, SYSTIMER_ALARM_ESPTIMER, false);
        s_alarm_fire_count = 0;
    }

    return ESP_OK;

err_intr_alloc:
    s_alarm_handler = NULL;
    return err;
}

void esp_timer_impl_deinit(void)
{
    // esp_intr_disable(s_timer_interrupt_handle);
    // systimer_ll_enable_alarm(systimer_hal.dev, SYSTIMER_ALARM_ESPTIMER, false);
    // /* TODO: may need a spinlock, see the note related to SYSTIMER_INT_ENA_REG in systimer_hal_init */
    // systimer_ll_enable_alarm_int(systimer_hal.dev, SYSTIMER_ALARM_ESPTIMER, false);
    // esp_intr_free(s_timer_interrupt_handle);
    // s_timer_interrupt_handle = NULL;
    // s_alarm_handler = NULL;
}

uint64_t IRAM_ATTR esp_timer_impl_get_min_period_us(void)
{
    return 50;
}

uint64_t esp_timer_impl_get_alarm_reg(void)
{
    // rtt_enter_critical();
    // uint64_t val = systimer_hal_get_alarm_value(&systimer_hal, SYSTIMER_ALARM_ESPTIMER);
    // rtt_exit_critical();
    // return val;
}

void esp_timer_private_update_apb_freq(uint32_t apb_ticks_per_us) __attribute__((alias("esp_timer_impl_update_apb_freq")));
void esp_timer_private_set(uint64_t new_us) __attribute__((alias("esp_timer_impl_set")));
void esp_timer_private_advance(int64_t time_diff_us) __attribute__((alias("esp_timer_impl_advance")));
void esp_timer_private_lock(void) __attribute__((alias("esp_timer_impl_lock")));
void esp_timer_private_unlock(void) __attribute__((alias("esp_timer_impl_unlock")));
