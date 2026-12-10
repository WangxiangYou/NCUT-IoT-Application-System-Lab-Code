/*
 * Copyright (c) 2006-2022, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2022-08-04     tangzz98     first version
 * 2024-01-20     AI Assistant enhanced for multi-uart support
 *
 */

#ifndef __DRV_UART_H__
#define __DRV_UART_H__

#include <rtconfig.h>
#include <rtdevice.h>
#include <board.h>

#ifdef RT_USING_SERIAL_V1

/* 先包含ESP-IDF头文件以避免宏定义冲突 */
#include "driver/uart.h"

/* UART port definitions */
#define UART0_PORT    0
#define UART1_PORT    1
#ifdef RT_USING_UART1
    #define UART_PORT_MAX 2
#else
    #define UART_PORT_MAX 1
#endif

/* Default pin configurations - can be overridden in board.h */
/* UART0: TX=GPIO16, RX=GPIO17（板载 CH343 控制台，与下面 #define 一致） */
/* UART1: TX=GPIO5,  RX=GPIO8 （外接 TTL；应用可在运行时改为 GPIO2/3）   */
#ifndef RT_BSP_UART0_TX_PIN
#define RT_BSP_UART0_TX_PIN    16   
#endif
#ifndef RT_BSP_UART0_RX_PIN  
#define RT_BSP_UART0_RX_PIN    17
#endif
#ifndef RT_BSP_UART1_TX_PIN
#define RT_BSP_UART1_TX_PIN    5
#endif
#ifndef RT_BSP_UART1_RX_PIN
#define RT_BSP_UART1_RX_PIN    8
#endif


/* UART configuration structure */
typedef struct
{
    rt_uint32_t baud_rate;
    rt_uint32_t data_bits;
    rt_uint32_t stop_bits; 
    rt_uint32_t parity;
    rt_uint32_t buf_size;
    rt_base_t tx_pin;
    rt_base_t rx_pin;
} mcu_uart_config_t;

/* External functions */
int rt_hw_uart_init(void);
rt_err_t mcu_uart_port_configure(rt_ubase_t uart_port, mcu_uart_config_t *config);
rt_err_t mcu_uart_deinit(rt_ubase_t uart_port);

/* Get serial device by port */
struct rt_serial_device *mcu_uart_get_device(rt_ubase_t uart_port);

/* Helper functions for application */
rt_device_t mcu_uart_get_rt_device(rt_ubase_t uart_port);
rt_err_t mcu_uart_send(rt_ubase_t uart_port, const rt_uint8_t *data, rt_size_t size);
rt_err_t mcu_uart_receive(rt_ubase_t uart_port, rt_uint8_t *buffer, rt_size_t size, rt_int32_t timeout);

/* Debug: UART ISR interrupt counters */
extern uint32_t uart_isr_count[UART_PORT_MAX];

/* Debug function: Check UART FIFO status */
void mcu_uart_debug_fifo_status(rt_ubase_t uart_port);

#endif /* RT_USING_SERIAL_V1 */

#endif /* __DRV_UART_H__ */