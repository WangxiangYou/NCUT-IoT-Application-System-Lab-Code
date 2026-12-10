/*
 * Copyright (c) 2006-2022, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 */

#include <rtthread.h>
#include <rtdevice.h>

#ifdef RT_USING_SERIAL_V1

#include "driver/uart.h"
#include "hal/uart_hal.h"
#include "hal/uart_ll.h"
#include "soc/uart_periph.h"
#include "sdkconfig.h"
#include "drv_uart.h"
#include "esp_log.h"

#if defined(RT_USING_FINSH) && defined(FINSH_USING_MSH)
#include <finsh.h>          /* MSH_CMD_EXPORT（诊断命令用） */
#endif

static const char *TAG = "UART_DRV";

/* Control whether to emit verbose init logs; default off to keep boot quiet. */
#ifndef UART_INIT_LOG_ENABLED
#define UART_INIT_LOG_ENABLED 0
#endif

#if UART_INIT_LOG_ENABLED
#define UART_INIT_LOGI(...) ESP_LOGI(TAG, __VA_ARGS__)
#else
#define UART_INIT_LOGI(...) ((void)0)
#endif

#ifdef CONFIG_UART_ISR_IN_IRAM
#define UART_ISR_ATTR     IRAM_ATTR
#else
#define UART_ISR_ATTR
#endif

/* Verbose logs are noisy when switching ports; keep them off by default. */
#ifndef UART_VERBOSE_LOG
#define UART_VERBOSE_LOG 0
#endif

/* By default only allow verbose logs on UART0 (console). */
#ifndef UART_VERBOSE_PORT_ALLOWED
#define UART_VERBOSE_PORT_ALLOWED(port) ((port) == UART0_PORT)
#endif

#define UART_DBG(port, fmt, ...)                                                      \
    do {                                                                              \
        if (UART_VERBOSE_LOG && UART_VERBOSE_PORT_ALLOWED(port))                      \
            rt_kprintf(fmt, ##__VA_ARGS__);                                           \
    } while (0)

/* 定义接收超时阈值（符号时间单位） */
#define UART_RX_TOUT_THRESH_DEFAULT  (10)

/* UART硬件上下文 */
typedef struct
{
    uart_hal_context_t hal_ctx;
    rt_bool_t is_initialized;
    rt_base_t tx_pin;
    rt_base_t rx_pin;
} mcu_uart_hw_context_t;

/* 串口设备上下文 */
typedef struct
{
    struct rt_serial_device serial_dev;
    mcu_uart_hw_context_t hw_ctx;
    rt_ubase_t uart_port;
} mcu_serial_device_t;

/* 全局变量 */
static mcu_serial_device_t mcu_serial_devices[UART_PORT_MAX];

/* 跟踪中断分配与设备注册状态，避免重复分配/注册（保守修补） */
static int uart_irq_allocated[UART_PORT_MAX] = {0};
static int uart_device_registered[UART_PORT_MAX] = {0};

/* 默认UART配置 */
static const mcu_uart_config_t default_uart_config[UART_PORT_MAX] = {
    [UART0_PORT] = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .stop_bits = UART_STOP_BITS_1,
        .parity = UART_PARITY_DISABLE,
        .buf_size = 256,
        .tx_pin = RT_BSP_UART0_TX_PIN,
        .rx_pin = RT_BSP_UART0_RX_PIN,
    },
#ifdef RT_USING_UART1
    [UART1_PORT] = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .stop_bits = UART_STOP_BITS_1,
        .parity = UART_PARITY_DISABLE,
        .buf_size = 256,
        .tx_pin = RT_BSP_UART1_TX_PIN,
        .rx_pin = RT_BSP_UART1_RX_PIN,
    }
#endif
};

/* UART硬件实例 */
static uart_dev_t *uart_instances[] = {
    &UART0,
#ifdef RT_USING_UART1
    &UART1,
#endif
};

/* 
 * 修复后的控制台输出函数 
 * 关键修复：移除了在此处重新配置UART的代码，避免打断RX中断或重置FIFO
 */
void rt_hw_console_output(const char *str)
{
    uart_hal_context_t hal_ctx;
    hal_ctx.dev = &UART0;
    
    /* 
     * 不要在这里调用 uart_param_config，否则会导致 FinSH 回显时重置串口，
     * 进而导致输入丢失。
     */
    
    while (*str)
    {
        uint32_t write_size = 0;
        int retry_count = 0;
        char c = *str;

        /* 处理换行符: 将 \n 转换为 \r\n */
        if (c == '\n')
        {
            char cr = '\r';
            do
            {
                uart_hal_write_txfifo(&hal_ctx, (const uint8_t *)&cr, 1, &write_size);
                retry_count++;
                /* 简单的超时保护 */
            } while (write_size == 0 && retry_count < 10000);
            
            write_size = 0;
            retry_count = 0;
        }

        do
        {
            uart_hal_write_txfifo(&hal_ctx, (const uint8_t *)&c, 1, &write_size);
            retry_count++;
        } while (write_size == 0 && retry_count < 10000);
        
        str++;
    }
}

/* 早期控制台初始化 - 只配置硬件 */
static int rt_hw_uart_early_init(void)
{
    /* 配置UART0硬件参数 */
    uart_config_t uart_config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0, /* 明确关闭流控阈值，避免IDF校验报错 */
        .source_clk = UART_SCLK_PLL_F80M,
    };
    
    /* 仅初始化UART0用于早期console输出 */
    if (uart_param_config(UART0_PORT, &uart_config) != ESP_OK)
    {
        return -1;
    }
    
    if (uart_set_pin(UART0_PORT, RT_BSP_UART0_TX_PIN, RT_BSP_UART0_RX_PIN,
                    UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK)
    {
        return -1;
    }
    
    /* 初始化HAL用于console输出 */
    mcu_serial_devices[UART0_PORT].hw_ctx.hal_ctx.dev = &UART0;
    uart_hal_init(&mcu_serial_devices[UART0_PORT].hw_ctx.hal_ctx, UART0_PORT);
    
    /* 立即清空RX FIFO以移除bootloader残留数据 */
    uart_hal_rxfifo_rst(&mcu_serial_devices[UART0_PORT].hw_ctx.hal_ctx);
    uart_hal_txfifo_rst(&mcu_serial_devices[UART0_PORT].hw_ctx.hal_ctx);
    
    mcu_serial_devices[UART0_PORT].hw_ctx.is_initialized = RT_TRUE;
    
    /* 关键：在早期初始化中就设置serial_dev的基本配置，避免后续重复初始化问题 */
    mcu_serial_devices[UART0_PORT].serial_dev.ops = NULL;  /* 占位符，稍后会设置 */
    mcu_serial_devices[UART0_PORT].serial_dev.config = (struct serial_configure)RT_SERIAL_CONFIG_DEFAULT;
    mcu_serial_devices[UART0_PORT].serial_dev.config.baud_rate = 115200;
    mcu_serial_devices[UART0_PORT].serial_dev.config.bufsz = 256;
    mcu_serial_devices[UART0_PORT].uart_port = 0;
    
    return 0;
}
INIT_BOARD_EXPORT(rt_hw_uart_early_init);

/* 中断处理函数 */
uint32_t uart_isr_count[UART_PORT_MAX] = {0}; // 中断计数器（导出供调试使用）

static void UART_ISR_ATTR mcu_uart_rx_intr_handler(void *param)
{
    uint32_t uart_intr_status;
    mcu_serial_device_t *mcu_serial;
    uart_port_t port;
    
    rt_interrupt_enter();
    
    mcu_serial = (mcu_serial_device_t *)param;
    port = (uart_port_t)mcu_serial->uart_port;
    
    if (port >= UART_PORT_MAX || !mcu_serial->hw_ctx.is_initialized)
    {
        rt_interrupt_leave();
        return;
    }
    
    uart_intr_status = uart_hal_get_intsts_mask(&mcu_serial->hw_ctx.hal_ctx);
    
    if (uart_intr_status != 0)
    {
        /* 检查 FIFO 满 或 接收超时（这对处理不定长数据和FinSH至关重要） */
        if ((uart_intr_status & UART_INTR_RXFIFO_FULL) || 
            (uart_intr_status & UART_INTR_RXFIFO_TOUT))
        {
            uint32_t fifo_len = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
            
            /* 关键修复：如果FIFO为空但触发了中断，立即清除并返回，防止中断风暴 */
            if (fifo_len == 0)
            {
                uart_hal_clr_intsts_mask(&mcu_serial->hw_ctx.hal_ctx, uart_intr_status);
                uart_isr_count[port]++;
                if (uart_isr_count[port] <= 5 || uart_isr_count[port] % 100 == 0) {
                    UART_DBG(port, "[ISR] UART%d WARNING: Empty FIFO interrupt! count=%d, status=0x%08x\n", 
                             port, uart_isr_count[port], uart_intr_status);
                }
                rt_interrupt_leave();   

                return;
            }
            
            uart_isr_count[port]++;
            
            /* 为了诊断，UART1每次都打印，UART0只打印前5个中断或每100次 */
            if (port == UART1_PORT || uart_isr_count[port] <= 5 || uart_isr_count[port] % 100 == 0) {
                char intr_type[64] = {0};
                if (uart_intr_status & UART_INTR_RXFIFO_FULL) {
                    rt_snprintf(intr_type, sizeof(intr_type), "FULL");
                }
                if (uart_intr_status & UART_INTR_RXFIFO_TOUT) {
                    if (intr_type[0]) rt_snprintf(intr_type + rt_strlen(intr_type), 
                                                  sizeof(intr_type) - rt_strlen(intr_type), "|TOUT");
                    else rt_snprintf(intr_type, sizeof(intr_type), "TOUT");
                }
                UART_DBG(port, "[ISR] UART%d: count=%d, fifo_len=%d, type=%s\n", port, uart_isr_count[port], fifo_len, intr_type);
            }
            
            /* 检查 serial_rx 是否已初始化（即设备是否已正确打开并配置了接收缓冲区） */
            if (mcu_serial->serial_dev.serial_rx != RT_NULL)
            {
                /* 自愈保护：rt_console_set_device() 内部会以 WRONLY|STREAM 覆写
                 * open_flag，将 RT_DEVICE_FLAG_INT_RX(0x100) 清除。
                 * rt_hw_serial_isr 检查该标志，若为 0 则拒绝读取 HW FIFO 并跳过
                 * rx_indicate 回调，导致第二条命令起完全无响应。
                 * serial_rx 缓冲区存在说明设备曾被正确地以 INT_RX 打开，
                 * 此处出现 INT_RX=0 一定是上述副作用所致，强制恢复即可。 */
                if (!(mcu_serial->serial_dev.parent.open_flag & RT_DEVICE_FLAG_INT_RX))
                {
                    mcu_serial->serial_dev.parent.open_flag |= RT_DEVICE_FLAG_INT_RX;
                }
                /* 标准路径：使用 RT-Thread serial 框架处理接收 */
                rt_hw_serial_isr(&mcu_serial->serial_dev, RT_SERIAL_EVENT_RX_IND);
            }
            else if (mcu_serial->serial_dev.parent.ref_count > 0)
            {
                /* 设备已打开，但 serial_rx 为 NULL
                 * 这种情况下有两个可能：
                 * 1. 用户设置了回调函数 - 通知用户
                 * 2. 用户使用轮询模式 - 数据留在FIFO中，让用户通过rt_device_read读取
                 */
                if (mcu_serial->serial_dev.parent.rx_indicate != RT_NULL)
                {
                    /* 用户设置了回调，通知用户有数据到达 */
                    mcu_serial->serial_dev.parent.rx_indicate(&mcu_serial->serial_dev.parent, fifo_len);
                }
                /* 注意：如果用户没有设置回调，我们不清空FIFO！
                 * 数据会保留在硬件FIFO中，用户可以通过rt_device_read轮询读取
                 * FIFO满了会自然停止接收新数据，这是正常行为 */
            }
            else
            {
                /* 设备未打开，手动读取并丢弃 FIFO 中的数据，防止中断风暴。
                 * 注意：ISR 中不得调用 rt_kprintf，避免在中断上下文进行阻塞 TX 操作。 */
                uint8_t buf[16];
                int len = 0;
                uint32_t fifo_len = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);

                while(fifo_len > 0)
                {
                    len = (fifo_len > sizeof(buf)) ? sizeof(buf) : (int)fifo_len;
                    uart_hal_read_rxfifo(&mcu_serial->hw_ctx.hal_ctx, buf, &len);
                    fifo_len = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
                }
            }
        }
        
        /* 清除中断标志 */
        uart_hal_clr_intsts_mask(&mcu_serial->hw_ctx.hal_ctx, uart_intr_status);
    }
    
    rt_interrupt_leave();
}

/* 内部配置函数 */
static rt_err_t mcu_uart_internal_configure(struct rt_serial_device *serial, struct serial_configure *cfg)
{
    mcu_serial_device_t *mcu_serial;
    uart_port_t port;
    uart_config_t uart_config;
    rt_bool_t is_runtime_change = RT_FALSE;
    
    if (serial == RT_NULL || cfg == RT_NULL)
    {
        return -RT_EINVAL;
    }
    
    mcu_serial = rt_container_of(serial, mcu_serial_device_t, serial_dev);
    port = (uart_port_t)mcu_serial->uart_port;

    UART_DBG(port, "[UART_CONFIGURE] ENTRY: baud=%u\n", cfg->baud_rate);
    
    if (port >= UART_PORT_MAX || !mcu_serial->hw_ctx.is_initialized)
    {
        return -RT_ERROR;
    }
    
    /* M2a：判定“运行时修改”= 设备已被打开过（ref_count > 0）。
     * 注意 RT_DEVICE_FLAG_ACTIVATED(0x010) 是 dev->flag 上的位（device.c 里设置），
     * open_flag 里永远没有它 —— 原判定恒为假，导致运行时改配置后 RX 中断不再被重新使能，
     * 该口从此“只能发不能收”。 */
    if (mcu_serial->serial_dev.parent.ref_count > 0)
    {
        is_runtime_change = RT_TRUE;
    }
    
    /* 转换RT-Thread串口配置到ESP32 UART配置 */
    uart_config.baud_rate = cfg->baud_rate;
    
    switch (cfg->data_bits)
    {
    case DATA_BITS_5: uart_config.data_bits = UART_DATA_5_BITS; break;
    case DATA_BITS_6: uart_config.data_bits = UART_DATA_6_BITS; break;
    case DATA_BITS_7: uart_config.data_bits = UART_DATA_7_BITS; break;
    case DATA_BITS_8: uart_config.data_bits = UART_DATA_8_BITS; break;
    default: uart_config.data_bits = UART_DATA_8_BITS; break;
    }
    
    switch (cfg->stop_bits)
    {
    case STOP_BITS_1: uart_config.stop_bits = UART_STOP_BITS_1; break;
    case STOP_BITS_2: uart_config.stop_bits = UART_STOP_BITS_2; break;
    default: uart_config.stop_bits = UART_STOP_BITS_1; break;
    }
    
    switch (cfg->parity)
    {
    case PARITY_NONE: uart_config.parity = UART_PARITY_DISABLE; break;
    case PARITY_ODD: uart_config.parity = UART_PARITY_ODD; break;
    case PARITY_EVEN: uart_config.parity = UART_PARITY_EVEN; break;
    default: uart_config.parity = UART_PARITY_DISABLE; break;
    }
    
    uart_config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uart_config.rx_flow_ctrl_thresh = 0;
    uart_config.source_clk = UART_SCLK_PLL_F80M;
    
    /* 运行时修改时才需要等待发送完成和清空接收缓冲 */
    if (is_runtime_change)
    {
        uart_wait_tx_done(port, 100);
    }
    
    /* 应用UART配置 */
    UART_DBG(port, "[UART_CONFIGURE] Calling uart_param_config with baud=%u\n", uart_config.baud_rate);
    esp_err_t ret = uart_param_config(port, &uart_config);
    
    if (ret != ESP_OK)
    {
        rt_kprintf("[UART_CONFIGURE] ERROR: uart_param_config failed: %d\n", ret);
        return -RT_ERROR;
    }
    
    /* 关键修复：直接用LL层函数设置FIFO阈值，绕过uart_intr_config */
    UART_DBG(port, "[UART_CONFIGURE] Directly setting UART%d FIFO thresholds via LL API\n", port);
    
    uart_dev_t *uart_hw = mcu_serial->hw_ctx.hal_ctx.dev;
    
    /* 设置RX FIFO满阈值：设为120（接近满），实际只用TOUT中断 */
    uart_hal_set_rxfifo_full_thr(&mcu_serial->hw_ctx.hal_ctx, 120);
    
    /* 设置RX超时阈值（HAL层没包装，直接用LL层） */
    uart_ll_set_rx_tout(uart_hw, UART_RX_TOUT_THRESH_DEFAULT);
    
    /* 设置TX FIFO空阈值（HAL层有包装） */
    uart_hal_set_txfifo_empty_thr(&mcu_serial->hw_ctx.hal_ctx, 10);
    
    /* 验证配置是否生效 */
    uint32_t actual_tout = uart_hal_get_rx_tout_thr(&mcu_serial->hw_ctx.hal_ctx);
    UART_DBG(port, "[UART_CONFIGURE] UART%d rx_tout verified: %u (expected %d), rxfifo_full_thr=120\n", 
             port, actual_tout, UART_RX_TOUT_THRESH_DEFAULT);
    
    /* 禁用所有中断（初次配置时等待 SET_INT；运行时修改后立即恢复） */
    uart_hal_disable_intr_mask(&mcu_serial->hw_ctx.hal_ctx, 0xFFFFFFFF);
    uart_hal_clr_intsts_mask(&mcu_serial->hw_ctx.hal_ctx, 0xFFFFFFFF);
    
    if (is_runtime_change)
    {
        /* M2b：运行时修改：清空RX FIFO，然后立即重新启用接收中断。
         * 上层框架在 RT_DEVICE_CTRL_CONFIG 之后不会再自动调用 SET_INT，
         * 必须在此处主动恢复，否则 UART 接收功能会静默失效。 */
        uart_flush_input(port);
        uart_hal_clr_intsts_mask(&mcu_serial->hw_ctx.hal_ctx, 0xFFFFFFFF);

        /* 该口曾以中断方式打开过（环形缓冲存在）→ 重开接收中断；
         * 同时把可能被 rt_serial_open()（dev->open_flag = oflag & 0xff）擦掉的
         * INT_RX 标志补回，保证 rt_serial_read() 仍走中断环形缓冲路径。 */
        if (mcu_serial->serial_dev.serial_rx != RT_NULL)
        {
            uart_hal_ena_intr_mask(&mcu_serial->hw_ctx.hal_ctx, UART_INTR_RXFIFO_TOUT);
            mcu_serial->serial_dev.parent.open_flag |= RT_DEVICE_FLAG_INT_RX;
            UART_DBG(port, "[UART_CONFIGURE] UART%d runtime: RX TOUT intr re-enabled + INT_RX restored\n", port);
        }
        else
        {
            UART_DBG(port, "[UART_CONFIGURE] UART%d runtime: serial_rx==NULL, wait for SET_INT\n", port);
        }
    }
    else
    {
        UART_DBG(port, "[UART_CONFIGURE] UART%d intr disabled, waiting for SET_INT\n", port);
    }
    
    UART_DBG(port, "[UART_CONFIGURE] SUCCESS: UART%d baud=%u applied (intr reconfig)\n", port, uart_config.baud_rate);
    return RT_EOK;
}

static rt_err_t mcu_uart_control(struct rt_serial_device *serial, int cmd, void *arg)
{
    mcu_serial_device_t *mcu_serial;
    uart_port_t port;
    
    if (serial == RT_NULL)
    {
        return -RT_EINVAL;
    }
    
    mcu_serial = rt_container_of(serial, mcu_serial_device_t, serial_dev);
    port = (uart_port_t)mcu_serial->uart_port;
    
    if (port >= UART_PORT_MAX || !mcu_serial->hw_ctx.is_initialized)
    {
        return -RT_ERROR;
    }
    
    switch (cmd)
    {
    case RT_DEVICE_CTRL_CLR_INT:
        /* 修复（M4）：当前控制台设备不做“关接收中断 + 丢弃 FIFO”。
         * rt_console_set_device() 关闭旧控制台时会走到这里；若真的关掉中断并清空 FIFO，
         * 控制台会丢掉已到达的字符，并因 INT_RX 丢失退化为轮询路径（与 ISR 争抢 FIFO）。 */
        if (rt_console_get_device() == &serial->parent)
        {
            UART_DBG(port, "[UART_CTRL] UART%d CLR_INT ignored (current console)\n", port);
            break;
        }

        /* 禁用RX中断 (禁用 FULL 和 TOUT) */
        uart_hal_disable_intr_mask(&mcu_serial->hw_ctx.hal_ctx, 
                                 UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_TOUT);
        
        /* 验证中断是否被禁用 */
        uint32_t intr_ena_after_disable = uart_hal_get_intr_ena_status(&mcu_serial->hw_ctx.hal_ctx);
        
        /* 关键修复：手动清空FIFO，避免硬件复位产生瞬态信号 */
        uint32_t fifo_check = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
        if (fifo_check > 0) {
            uint8_t discard_buf[128];
            int discard_len;
            while (fifo_check > 0) {
                discard_len = (fifo_check > sizeof(discard_buf)) ? sizeof(discard_buf) : fifo_check;
                uart_hal_read_rxfifo(&mcu_serial->hw_ctx.hal_ctx, discard_buf, &discard_len);
                fifo_check = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
            }
        }
        
        /* 清除所有遗留的中断标志，多次确保干净 */
        for (int i = 0; i < 3; i++) {
            uart_hal_clr_intsts_mask(&mcu_serial->hw_ctx.hal_ctx, 0xFFFFFFFF);
        }
        
        /* 再次验证 */
        uint32_t intr_status_after = uart_hal_get_intsts_mask(&mcu_serial->hw_ctx.hal_ctx);
        
        UART_DBG(port, "[UART_CTRL] UART%d CLR_INT: intr_ena=0x%08x, intr_status=0x%08x\n", 
             port, intr_ena_after_disable, intr_status_after);
        break;
        
    case RT_DEVICE_CTRL_SET_INT:
        /* 关键修复：手动清空FIFO，避免使用rxfifo_rst产生瞬态信号 */
        uint32_t fifo_before_enable = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
        if (fifo_before_enable > 0) {
            uint8_t discard_buf[128];
            int discard_len;
            while (fifo_before_enable > 0) {
                discard_len = (fifo_before_enable > sizeof(discard_buf)) ? sizeof(discard_buf) : fifo_before_enable;
                uart_hal_read_rxfifo(&mcu_serial->hw_ctx.hal_ctx, discard_buf, &discard_len);
                fifo_before_enable = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
            }
            UART_DBG(port, "[UART_CTRL] UART%d SET_INT: cleared FIFO manually\n", port);
        }
        
        /* 清除所有中断标志，多次确保干净 */
        for (int i = 0; i < 5; i++) {
            uart_hal_clr_intsts_mask(&mcu_serial->hw_ctx.hal_ctx, 0xFFFFFFFF);
        }
        
        /* 验证启用前中断状态应该为0 */
        uint32_t intr_status_before = uart_hal_get_intsts_mask(&mcu_serial->hw_ctx.hal_ctx);
        if (intr_status_before != 0) {
            UART_DBG(port, "[UART_CTRL] UART%d WARNING: intr_status=0x%08x before enable! Clearing again...\n", 
                     port, intr_status_before);
            /* 如果还有中断标志，尝试读FIFO再清除 */
            uint32_t fifo_recheck = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
            if (fifo_recheck > 0) {
                uint8_t discard_buf[128];
                int discard_len = (fifo_recheck > sizeof(discard_buf)) ? sizeof(discard_buf) : fifo_recheck;
                uart_hal_read_rxfifo(&mcu_serial->hw_ctx.hal_ctx, discard_buf, &discard_len);
                UART_DBG(port, "[UART_CTRL] UART%d: Found %d bytes in FIFO, cleared\n", port, fifo_recheck);
            }
            uart_hal_clr_intsts_mask(&mcu_serial->hw_ctx.hal_ctx, 0xFFFFFFFF);
        }
        
        /* 启用TOUT中断，不启用FULL（FULL有硬件bug） */
        uart_hal_ena_intr_mask(&mcu_serial->hw_ctx.hal_ctx, UART_INTR_RXFIFO_TOUT);
        
        /* 验证中断确实被启用 */
        uint32_t intr_ena = uart_hal_get_intr_ena_status(&mcu_serial->hw_ctx.hal_ctx);
        UART_DBG(port, "[UART_CTRL] UART%d SET_INT: enabled RX TOUT only, ena_mask=0x%08x\n", port, intr_ena);
        
        /* 读取FIFO配置确认 */
        uint32_t rxtout_thresh = uart_hal_get_rx_tout_thr(&mcu_serial->hw_ctx.hal_ctx);
        UART_DBG(port, "[UART_CTRL] UART%d rx_tout=%u (FULL thr=120, disabled)\n", 
             port, rxtout_thresh);
        break;
        
    case 3:  /* RT_DEVICE_CTRL_CONFIG 的实际值 */
        if (arg != RT_NULL)
        {
            return mcu_uart_internal_configure(serial, (struct serial_configure *)arg);
        }
        break;
        
    default:
        break;
    }
    
    return RT_EOK;
}

/* 调试计数器：追踪每个UART的putc调用次数 */
static uint32_t uart_putc_count[UART_PORT_MAX] = {0};

static int mcu_uart_putc(struct rt_serial_device *serial, char c)
{
    mcu_serial_device_t *mcu_serial;
    uart_port_t port;
    uint32_t write_size = 0;
    int retry_count = 0;
    
    if (serial == RT_NULL)
    {
        return 0;
    }
    
    mcu_serial = rt_container_of(serial, mcu_serial_device_t, serial_dev);
    port = (uart_port_t)mcu_serial->uart_port;
    
    if (port >= UART_PORT_MAX || !mcu_serial->hw_ctx.is_initialized)
    {
        return 0;
    }
    
    uart_putc_count[port]++;
    
    do
    {
        uart_hal_write_txfifo(&mcu_serial->hw_ctx.hal_ctx, (const uint8_t *)&c, 1, &write_size);
        retry_count++;
        if (retry_count > 10000)
        {
            break;
        }
    } while (write_size == 0);
    
    return 1;
}

static int mcu_uart_getc(struct rt_serial_device *serial)
{
    mcu_serial_device_t *mcu_serial;
    uart_port_t port;
    uint8_t c;
    int len;
    
    if (serial == RT_NULL)
    {
        return -1;
    }
    
    mcu_serial = rt_container_of(serial, mcu_serial_device_t, serial_dev);
    port = (uart_port_t)mcu_serial->uart_port;
    
    if (port >= UART_PORT_MAX || !mcu_serial->hw_ctx.is_initialized)
    {
        return -1;
    }
    
    /* 
     * 直接从HAL层读取，这里不需要清中断，因为中断在ISR中清除了。
     * Serial v1 层会在收到 RX_IND 后循环调用 getc 直到返回 -1。
     */
    len = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
    if (len == 0)
    {
        return -1;
    }
    else
    {
        len = 1;
        uart_hal_read_rxfifo(&mcu_serial->hw_ctx.hal_ctx, &c, &len);
        /* 修复（M2）：上面“先查 rxfifo_len、再读 1 字节”之间可能被 RX 中断抢占，
         * FIFO 已被 ISR 取空。此时必须返回 -1（无数据），不能把残留数据当有效字节返回，
         * 否则 FinSH 会收到并回显垃圾字符（表现为命令乱码/行缓冲被污染）。 */
        if (len == 0)
        {
            return -1;
        }
        return (int)c;
    }
}

rt_device_t mcu_uart_get_rt_device(rt_ubase_t uart_port)
{
    if (uart_port >= UART_PORT_MAX)
    {
        return RT_NULL;
    }
    
    return (rt_device_t)&mcu_serial_devices[uart_port].serial_dev;
}

static const struct rt_uart_ops mcu_uart_ops =
{
    .configure = mcu_uart_internal_configure,
    .control = mcu_uart_control,
    .putc = mcu_uart_putc,
    .getc = mcu_uart_getc,
};

int rt_hw_uart_init(void)
{
    rt_uint32_t i;
    int intr_alloc_flags = 0;
    char uart_name[RT_NAME_MAX];
    
    /* 
     * 关键修复：根据实际配置设置中断标志
     * 如果CONFIG_UART_ISR_IN_IRAM未设置，则使用LEVEL1级别中断（不要求IRAM）
     * LEVEL1中断可以访问Flash中的代码
     */
#ifdef CONFIG_UART_ISR_IN_IRAM
    intr_alloc_flags = ESP_INTR_FLAG_IRAM;
#else
    intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;  // 允许中断处理函数在Flash中
#endif

    UART_INIT_LOGI("Starting UART driver initialization...");

    /* 初始化每个UART端口 */
    for (i = 0; i < UART_PORT_MAX; i++)
    {
        mcu_serial_device_t *mcu_serial = &mcu_serial_devices[i];
        uart_intr_config_t uart_intr;

        /* M3：幂等保护 —— 已初始化并注册成功过就整体跳过。
         * 重复执行本函数会先“关掉该口所有中断”，若随后注册因重名失败而 continue，
         * 补偿用的 rt_device_control(SET_INT) 也会被跳过 → 该口 RX 中断永久关闭
         * （TX 走轮询直写 FIFO，表现为“只能发不能收”）。 */
        if (mcu_serial->hw_ctx.is_initialized && uart_device_registered[i])
        {
            UART_INIT_LOGI("UART%d already initialized & registered, skip", i);
            continue;
        }
        
        UART_INIT_LOGI("========== Initializing UART%d ==========", i);
        UART_INIT_LOGI("UART%d TX_PIN=%d, RX_PIN=%d", i, 
                   default_uart_config[i].tx_pin, default_uart_config[i].rx_pin);
        
        /* 如果已经在早期初始化中初始化过UART0，不要重复调用 param_config 以免重置硬件状态 */
        if (i == 0 && mcu_serial->hw_ctx.is_initialized)
        {
            UART_INIT_LOGI("UART0 context reused");
            
            /* 重要：即使重用UART0上下文，也必须设置ops指针 */
            mcu_serial->serial_dev.ops = &mcu_uart_ops;
            /* UART0已经在早期初始化，跳过param_config和hal_init，但需要配置端口号 */
            mcu_serial->uart_port = i;
        }
        else
        {
            /* 初始化硬件上下文（先绑定dev，param_config成功后再init HAL） */
            mcu_serial->hw_ctx.hal_ctx.dev = uart_instances[i];
            mcu_serial->hw_ctx.tx_pin = default_uart_config[i].tx_pin;
            mcu_serial->hw_ctx.rx_pin = default_uart_config[i].rx_pin;
            mcu_serial->uart_port = i;
            
            /* 配置UART参数 */
            uart_config_t uart_config = {
                .baud_rate = default_uart_config[i].baud_rate,
                .data_bits = default_uart_config[i].data_bits,
                .parity = default_uart_config[i].parity,
                .stop_bits = default_uart_config[i].stop_bits,
                .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
                .rx_flow_ctrl_thresh = 0,
                .source_clk = UART_SCLK_PLL_F80M, 
            };
            
            if (uart_param_config(i, &uart_config) != ESP_OK)
            {
                ESP_LOGE(TAG, "UART%d param config failed!", i);
                continue;
            }
            
            /* 设置UART引脚 */
            UART_INIT_LOGI("UART%d configuring pins: TX=%d, RX=%d", i, 
                           mcu_serial->hw_ctx.tx_pin, mcu_serial->hw_ctx.rx_pin);
            
            esp_err_t pin_ret = uart_set_pin(i, mcu_serial->hw_ctx.tx_pin, mcu_serial->hw_ctx.rx_pin, 
                            UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
            
            if (pin_ret != ESP_OK)
            {
                ESP_LOGE(TAG, "UART%d pin config failed with error: %d", i, pin_ret);
                continue;
            }
            
            UART_INIT_LOGI("UART%d pins configured successfully", i);

            /* 完成配置后再初始化HAL，避免硬件未就绪导致配置失败 */
            uart_hal_init(&mcu_serial->hw_ctx.hal_ctx, i);
        }
        
        /* 
         * 配置中断：
         * 1. 设置 RXFIFO_FULL 和 RXFIFO_TOUT 的阈值
         * 2. 关键修改：初始化时不要使能中断 (intr_enable_mask = 0)
         *    中断应该在 rt_serial_open -> control(SET_INT) 时才真正开启
         *    否则会导致在设备未打开时触发中断，导致数据丢失或崩溃
         * 3. 即使UART0被重用，也需要重新配置中断参数，确保FIFO阈值正确设置
         */
        uart_intr.intr_enable_mask = 0; 
        /* 使用较低的FIFO触发阈值以快速响应单字符输入(对finsh很重要) */
        uart_intr.rxfifo_full_thresh = 1; /* 触发阈值设为1，立即响应 */
        uart_intr.rx_timeout_thresh = UART_RX_TOUT_THRESH_DEFAULT; /* 超时阈值 */
        uart_intr.txfifo_empty_intr_thresh = 10;
        
        if (uart_intr_config(i, &uart_intr) != ESP_OK)
        {
            ESP_LOGE(TAG, "UART%d intr config failed!", i);
            continue;
        }
        
        /* 显式禁用中断，确保在设备打开前不会触发中断 */
        uart_hal_disable_intr_mask(&mcu_serial->hw_ctx.hal_ctx, 0xFFFFFFFF);
        /* 清除所有待处理的中断状态 */
        uart_hal_clr_intsts_mask(&mcu_serial->hw_ctx.hal_ctx, 0xFFFFFFFF);
        
        /* 分配中断（如果尚未分配） */
        if (!uart_irq_allocated[i])
        {
            UART_INIT_LOGI("UART%d allocating interrupt with flags=0x%x...", i, intr_alloc_flags);
            if (esp_intr_alloc(uart_periph_signal[i].irq, intr_alloc_flags,
                               mcu_uart_rx_intr_handler, (void *)mcu_serial, NULL) != ESP_OK)
            {
                ESP_LOGE(TAG, "ERROR: UART%d intr alloc FAILED!", i);
                /* 保守处理：跳过该端口的后续注册，避免在中断未就绪时注册并导致运行时错误 */
                continue;
            }
            uart_irq_allocated[i] = 1;
            UART_INIT_LOGI("OK: UART%d interrupt allocated successfully", i);
        }
        else
        {
            UART_INIT_LOGI("UART%d intr already allocated, reuse", i);
        }
        
        /* 初始化串口设备 */
        mcu_serial->serial_dev.ops = &mcu_uart_ops;
        
        /* 对于 UART0，确保沿用早期初始化的配置（含 bufsz=256）
         * 对于其他 UART，正常初始化配置 */
        if (i == 0)
        {
            /* UART0 沿用早期初始化的配置，但如果没有则初始化 */
            if (mcu_serial->serial_dev.config.bufsz == 0)
            {
                mcu_serial->serial_dev.config = (struct serial_configure)RT_SERIAL_CONFIG_DEFAULT;
                mcu_serial->serial_dev.config.baud_rate = 115200;
                mcu_serial->serial_dev.config.bufsz = 256;
            }
        }
        else
        {
            /* 其他 UART 端口初始化配置 */
            mcu_serial->serial_dev.config = (struct serial_configure)RT_SERIAL_CONFIG_DEFAULT;
            mcu_serial->serial_dev.config.baud_rate = default_uart_config[i].baud_rate;
            mcu_serial->serial_dev.config.bufsz = default_uart_config[i].buf_size;
        }
        mcu_serial->hw_ctx.is_initialized = RT_TRUE;
        
        /* 注册串口设备（仅在中断已成功分配时注册） */
        if (uart_irq_allocated[i])
        {
            /* 使用配置中的控制台端口宏 RT_BSP_UART_PORT 来决定哪个端口被注册为控制台设备名
             * 这样避免 RT_CONSOLE_DEVICE_NAME 与实际 UART 端口编号不一致的问题。
             */
            if (i == RT_BSP_UART_PORT)
            {
                rt_snprintf(uart_name, sizeof(uart_name), "%s", RT_CONSOLE_DEVICE_NAME);
            }
            else
            {
                rt_snprintf(uart_name, sizeof(uart_name), "uart%d", i);
            }

            UART_INIT_LOGI("UART%d registering as '%s'...", i, uart_name);
            {
                /* M3：幂等注册 —— 只有“真失败”才 continue；
                 * 同名设备已存在时复用，继续走下面的 console/open/SET_INT 闭环，
                 * 否则该口会停留在“中断已关、注册被跳过”的状态（RX 永久失效）。 */
                rt_device_t exist = rt_device_find(uart_name);

                if (exist != RT_NULL && exist != &mcu_serial->serial_dev.parent)
                {
                    UART_INIT_LOGI("UART%d device '%s' already exists, reuse", i, uart_name);
                }
                else if (rt_hw_serial_register(&mcu_serial->serial_dev, uart_name,
                         RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX | RT_DEVICE_FLAG_STREAM,
                         (void *)i) != RT_EOK)
                {
                    ESP_LOGE(TAG, "ERROR: UART%d register FAILED!", i);
                    continue;
                }
            }
            uart_device_registered[i] = 1;
            UART_INIT_LOGI("OK: UART%d registered successfully, device=%s", i, uart_name);

            /* 对于UART0（控制台设备），设置console并确保打开设备
             * 修复：主动打开console设备，确保FinSH能正常工作 */
            if (i == RT_BSP_UART_PORT)
            {
                rt_console_set_device(RT_CONSOLE_DEVICE_NAME);
                UART_INIT_LOGI("Console device name set to %s", RT_CONSOLE_DEVICE_NAME);
                
                /* 主动打开console设备，确保FinSH能正常初始化
                 * 使用RT_DEVICE_FLAG_STREAM模式，与FinSH期望的模式一致 */
                rt_device_t console = rt_console_get_device();
                if (console != RT_NULL && !(console->open_flag & RT_DEVICE_FLAG_ACTIVATED))
                {
                    rt_err_t ret = rt_device_open(console, RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX | RT_DEVICE_FLAG_STREAM);
                    if (ret == RT_EOK)
                    {
                        /* 关键修复：打开后手动调用SET_INT启用中断
                         * RT-Thread的serial框架在STREAM模式下可能不会自动调用SET_INT */
                        rt_device_control(console, RT_DEVICE_CTRL_SET_INT, RT_NULL);
                        UART_INIT_LOGI("Console device opened and interrupt enabled for FinSH");
                    }
                    else
                    {
                        ESP_LOGW(TAG, "Failed to open console device: %d", ret);
                    }
                }
            }
            else
            {
                /* 对非控制台 UART（如 uart1），主动预打开设备。
                 * 这样所有例程无需在应用层显式调用 rt_device_open，即可直接使用该串口。
                 * RT-Thread 框架在 open 时会：
                 *   1. 调用 configure 配置硬件参数（波特率/数据位等）
                 *   2. 分配 serial_rx 接收环形缓冲区
                 *   3. 调用 SET_INT 启用接收中断
                 * 应用层后续再次 rt_device_open 时只会递增 ref_count，不会重复配置。 */
                rt_device_t aux_uart = &mcu_serial->serial_dev.parent;
                if (!(aux_uart->open_flag & RT_DEVICE_FLAG_ACTIVATED))
                {
                    rt_err_t pre_ret = rt_device_open(aux_uart, RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX);
                    if (pre_ret == RT_EOK)
                    {
                        UART_INIT_LOGI("UART%d pre-opened: device ready for immediate use by any application", i);
                    }
                    else
                    {
                        ESP_LOGW(TAG, "UART%d pre-open failed: %d (will work after app-level open)", i, pre_ret);
                    }
                }
            }
        }
        else
        {
            ESP_LOGW(TAG, "UART%d not registered because IRQ allocation failed", i);
            continue;
        }
    }
    
    return RT_EOK;
}
INIT_DEVICE_EXPORT(rt_hw_uart_init);

/* Debug function: Check UART FIFO status */
void mcu_uart_debug_fifo_status(rt_ubase_t uart_port)
{
    if (uart_port >= UART_PORT_MAX)
    {
        rt_kprintf("Invalid UART port\n");
        return;
    }
    
    mcu_serial_device_t *mcu_serial = &mcu_serial_devices[uart_port];
    
    if (!mcu_serial->hw_ctx.is_initialized)
    {
        rt_kprintf("UART%d not initialized\n", uart_port);
        return;
    }
    
    uint32_t fifo_len = uart_hal_get_rxfifo_len(&mcu_serial->hw_ctx.hal_ctx);
    uint32_t intr_status = uart_hal_get_intsts_mask(&mcu_serial->hw_ctx.hal_ctx);
    uint32_t intr_ena = uart_hal_get_intr_ena_status(&mcu_serial->hw_ctx.hal_ctx);
    uint32_t rx_tout = uart_hal_get_rx_tout_thr(&mcu_serial->hw_ctx.hal_ctx);
    
    rt_kprintf("\n========== UART%d FIFO Debug Info ==========\n", uart_port);
    rt_kprintf("RX FIFO length: %u bytes\n", fifo_len);
    rt_kprintf("Interrupt status: 0x%08x\n", intr_status);
    rt_kprintf("Interrupt enabled: 0x%08x\n", intr_ena);
    rt_kprintf("RX timeout thresh: %u\n", rx_tout);
    rt_kprintf("ISR count: %u\n", uart_isr_count[uart_port]);
    
    if (fifo_len > 0)
    {
        rt_kprintf("WARNING: FIFO has %u bytes but no ISR triggered!\n", fifo_len);
        rt_kprintf("Manually reading FIFO:\n");
        
        uint8_t buf[128];
        int len = (fifo_len > sizeof(buf)) ? sizeof(buf) : fifo_len;
        uart_hal_read_rxfifo(&mcu_serial->hw_ctx.hal_ctx, buf, &len);
        
        rt_kprintf("Read %d bytes: ", len);
        for (int i = 0; i < len; i++)
        {
            if (buf[i] >= 32 && buf[i] < 127)
                rt_kprintf("%c", buf[i]);
            else
                rt_kprintf("[0x%02x]", buf[i]);
        }
        rt_kprintf("\n");
    }
    else
    {
        rt_kprintf("FIFO is empty - data not reaching UART hardware!\n");
    }
    
    rt_kprintf("==========================================\n\n");
}

/* =========================================================================
 * UART1 桥接 Shell（自动在所有例程中启用）
 * =========================================================================
 * 当定义了 RT_USING_UART1 且系统含 FinSH 时，自动启动一个轻量级 MSH 终端线程。
 * 效果：
 *   - uart1 开机自动激活，用户无需在应用层做任何 uart1 开启/配置
 *   - 在 uart1 上输入命令，回显字符，回车后执行，输出结果回写 uart1
 *   - uart0 / FinSH / rt_kprintf 完全不受影响
 *   - 若应用层（如双串口例程）自己设置了 uart1 的 rx_indicate，
 *     本桥接线程的信号量不再被释放，线程进入永久休眠，不干扰应用
 *
 * 注意：msh_exec 期间临时将控制台切换到 uart1，以便命令输出回流到 uart1。
 * rt_console_set_device 会 close 旧设备 / open 新设备（各一次引用计数增减）。
 * FinSH 在启动时已对 uart0 执行过 rt_device_open，故 uart0 引用计数 ≥ 2，
 * 临时 close 后仍保持打开，uart0 功能不受任何影响。
 * ========================================================================= */

#ifndef UART1_BRIDGE_ENABLE
#define UART1_BRIDGE_ENABLE 1     /* 1=启用驱动内置 uart1 命令桥（默认保留）；0=关闭 */
#endif

#if defined(RT_USING_UART1) && defined(RT_USING_FINSH) && (UART1_BRIDGE_ENABLE != 0)

#ifndef UART1_BRIDGE_STACK_SIZE
#define UART1_BRIDGE_STACK_SIZE  2048
#endif
#ifndef UART1_BRIDGE_PRIORITY
#define UART1_BRIDGE_PRIORITY    21   /* 略低于 FinSH 默认优先级 20 */
#endif

static rt_sem_t _u1sh_rx_sem = RT_NULL;

/* uart1 接收回调 —— 仅释放信号量，不做任何阻塞操作 */
static rt_err_t _u1sh_rx_indicate(rt_device_t dev, rt_size_t size)
{
    (void)dev;
    (void)size;
    rt_sem_release(_u1sh_rx_sem);
    return RT_EOK;
}

static void _u1sh_thread_entry(void *param)
{
    rt_device_t dev;
    char        cmd_buf[80];
    rt_size_t   cmd_len = 0;
    char        ch;

    /* msh_exec 声明（避免引入额外头文件） */
    extern int msh_exec(char *cmd, rt_size_t length);

    dev = rt_device_find("uart1");
    if (dev == RT_NULL)
        return;

    /* 驱动初始化已预打开 uart1；若未打开则在此补充打开 */
    if (!(dev->open_flag & RT_DEVICE_FLAG_ACTIVATED))
    {
        if (rt_device_open(dev, RT_DEVICE_FLAG_RDWR | RT_DEVICE_FLAG_INT_RX) != RT_EOK)
            return;
    }

    /* 注册接收通知回调 */
    rt_device_set_rx_indicate(dev, _u1sh_rx_indicate);

    /* 丢弃启动期间积压的杂乱数据 */
    while (rt_device_read(dev, 0, &ch, 1) == 1) { /* discard */ }

    /* 打印首行提示符 */
    rt_device_write(dev, 0, "\r\nmsh >", 7);

    while (1)
    {
        /* 等待 uart1 有数据到达 */
        rt_sem_take(_u1sh_rx_sem, RT_WAITING_FOREVER);

        /* 一次性排空环形缓冲区中的所有字节 */
        while (rt_device_read(dev, 0, &ch, 1) == 1)
        {
            if (ch == '\r' || ch == '\n')
            {
                rt_device_write(dev, 0, "\r\n", 2);

                if (cmd_len > 0)
                {
                    cmd_buf[cmd_len] = '\0';

                    /* 将控制台临时切换到 uart1，执行命令后恢复 */
                    rt_device_t old_console = rt_console_get_device();
                    rt_console_set_device("uart1");

                    msh_exec(cmd_buf, cmd_len);

                    if (old_console != RT_NULL)
                        rt_console_set_device(old_console->parent.name);

                    /* 关键修复：rt_console_set_device 内部调用 rt_serial_open，
                     * 该函数会以 WRONLY|STREAM 覆写 dev->open_flag，导致
                     * RT_DEVICE_FLAG_INT_RX 标志丢失。后续 rt_device_read 检查
                     * open_flag & INT_RX == 0，误走轮询模式读空的硬件 FIFO，
                     * 而数据实际在中断环形缓冲区中，造成第二条命令起完全无响应。
                     * 在此强制恢复 INT_RX 标志，确保读操作始终走中断缓冲区路径。 */
                    dev->open_flag |= RT_DEVICE_FLAG_INT_RX;

                    /* 修复（M3）：上面只补了 uart1 的标志；同一次切换把控制台（uart0）
                     * 以 RDWR|STREAM 重开，rt_serial_open() 会执行
                     *     dev->open_flag = oflag & 0xff;        // INT_RX 被清
                     * 且因为 oflag 里没有 INT_RX，既不重建 serial_rx 也不调用 SET_INT；
                     * 若期间引用计数归零，rt_serial_close() 还会 control(CLR_INT)
                     * 并 rt_free(serial_rx)。结果是 uart0 退化为“轮询硬件 FIFO”，
                     * 与 ISR 争抢同一个 FIFO —— 丢字符、乱码由此产生。
                     * 这里对控制台做完整恢复：带 INT_RX 重新 open（必要时重建环形缓冲），
                     * 再显式 SET_INT 打开接收中断。 */
                    {
                        rt_device_t con = rt_console_get_device();

                        if (con != RT_NULL && con != dev &&
                            !(con->open_flag & RT_DEVICE_FLAG_INT_RX))
                        {
                            rt_device_close(con);
                            if (rt_device_open(con, RT_DEVICE_FLAG_RDWR |
                                                    RT_DEVICE_FLAG_INT_RX |
                                                    RT_DEVICE_FLAG_STREAM) == RT_EOK)
                            {
                                con->open_flag |= RT_DEVICE_FLAG_INT_RX;
                                rt_device_control(con, RT_DEVICE_CTRL_SET_INT, RT_NULL);
                            }
                        }
                    }

                    cmd_len = 0;
                }

                rt_device_write(dev, 0, "msh >", 5);
            }
            else if ((ch == 0x08 || ch == 0x7F) && cmd_len > 0) /* 退格 */
            {
                cmd_len--;
                rt_device_write(dev, 0, "\b \b", 3);
            }
            else if (ch >= 0x20 && ch < 0x7F && cmd_len < (rt_size_t)(sizeof(cmd_buf) - 1))
            {
                cmd_buf[cmd_len++] = ch;
                rt_device_write(dev, 0, &ch, 1); /* 字符回显 */
            }
        }
    }
}

static int _uart1_bridge_init(void)
{
    _u1sh_rx_sem = rt_sem_create("u1sh_s", 0, RT_IPC_FLAG_FIFO);
    if (_u1sh_rx_sem == RT_NULL)
        return -1;

    rt_thread_t tid = rt_thread_create("uart1_sh",
                                       _u1sh_thread_entry,
                                       RT_NULL,
                                       UART1_BRIDGE_STACK_SIZE,
                                       UART1_BRIDGE_PRIORITY,
                                       5);
    if (tid == RT_NULL)
    {
        rt_sem_delete(_u1sh_rx_sem);
        _u1sh_rx_sem = RT_NULL;
        return -1;
    }
    rt_thread_startup(tid);
    return 0;
}
INIT_APP_EXPORT(_uart1_bridge_init);

#endif /* RT_USING_UART1 && RT_USING_FINSH */

#if defined(RT_USING_FINSH) && defined(FINSH_USING_MSH)
/* =========================================================================
 * 诊断命令：mcu_uart_debug_state [port]
 * 用途：现场定位“uart0 只能发不能收”到底属于哪条根因：
 *   serial_rx != 0 但 INT_RX=0    → 标志被 open 擦掉（M1 自愈已覆盖；M5 修源头）
 *   intr_ena 的 RXFIFO_TOUT 位=0  → 中断被关后没恢复（M2/M3）
 *   serial_rx == 0                → 从未以 INT_RX 打开（或注册失败被 continue，M3）
 * 不带参数时打印所有端口。
 * ========================================================================= */
static void _uart_state_print_one(rt_ubase_t port)
{
    mcu_serial_device_t *d = &mcu_serial_devices[port];

    rt_kprintf("uart%u: open_flag=0x%04x INT_RX=%d serial_rx=%p ref=%u intr_ena=0x%08x intsts=0x%08x\n",
               (unsigned)port,
               d->serial_dev.parent.open_flag,
               !!(d->serial_dev.parent.open_flag & RT_DEVICE_FLAG_INT_RX),
               d->serial_dev.serial_rx,
               (unsigned)d->serial_dev.parent.ref_count,
               (unsigned)uart_hal_get_intr_ena_status(&d->hw_ctx.hal_ctx),
               (unsigned)uart_hal_get_intsts_mask(&d->hw_ctx.hal_ctx));
}

static int mcu_uart_debug_state(int argc, char **argv)
{
    rt_ubase_t port;
    rt_ubase_t i;

    if (argc >= 2 && argv[1][0] >= '0' && argv[1][0] <= '9')
    {
        port = (rt_ubase_t)(argv[1][0] - '0');
        if (port >= UART_PORT_MAX)
        {
            rt_kprintf("usage: mcu_uart_debug_state [0..%d]\n", UART_PORT_MAX - 1);
            return -1;
        }
        _uart_state_print_one(port);
        return 0;
    }

    for (i = 0; i < UART_PORT_MAX; i++)
    {
        _uart_state_print_one(i);
    }
    return 0;
}
MSH_CMD_EXPORT(mcu_uart_debug_state, dump uart driver state: mcu_uart_debug_state [port]);
#endif /* RT_USING_FINSH && FINSH_USING_MSH */

#endif /* RT_USING_SERIAL_V1 */