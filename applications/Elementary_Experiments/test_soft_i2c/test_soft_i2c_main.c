/*
 * Copyright (c) 2021-2022, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2024-03-31     TDY fix version
 */

#include <rtthread.h>
#include <rtdevice.h>
#include "drv_uart.h"
#include <board.h>


#define AHT10_I2C_BUS_NAME "i2c1"  /* 传感器连接的I2C总线设备名称  只是一个名称*/
#define AHT10_ADDR 0x3c            /* 从机地址  根据实际修改*/
struct rt_i2c_bus_device *i2c_bus; /* I2C总线设备句柄 */

int main(void)
{

    rt_pin_mode(8, PIN_MODE_OUTPUT_OD);
    rt_pin_mode(9, PIN_MODE_OUTPUT_OD);


    rt_pin_write(8, PIN_HIGH);
    rt_pin_write(9, PIN_HIGH);
    

    rt_kprintf("Hello!RT-THREAD!\r\n");
    rt_device_t uart_dev = rt_device_find("i2c1"); // 根据实际情况获取串口设备
    if (uart_dev != RT_NULL)
    {
       rt_kprintf("find __device_i2c1\n");

    }else
    {
        rt_kprintf("no_device_i2c1\n");
    }

    i2c_bus = (struct rt_i2c_bus_device *)rt_device_find(AHT10_I2C_BUS_NAME);
    rt_kprintf("Hello!RT-THREAD-----!\r\n");
    if (i2c_bus == RT_NULL)
    {
        rt_kprintf("can't find device!\n");
    }
    else
    {
        char buf[] = "hello";
        struct rt_i2c_msg msgs;

        msgs.addr = AHT10_ADDR; /* 从机地址 */
        msgs.flags = RT_I2C_WR; /* 读标志 */
        msgs.buf = buf;         /* 读写数据缓冲区指针　*/
        msgs.len = 5;           /* 读写数据字节数 */

        /* 调用I2C设备接口传输数据  简单测试*/
        if (rt_i2c_transfer(i2c_bus, &msgs, 1) == 1)
        {

            rt_kprintf("ok\r\n");
        }
        else
        {
            rt_kprintf("pin_8:%d\r\n",rt_pin_read(8));
            rt_kprintf("pin_9:%d\r\n",rt_pin_read(9));
            rt_kprintf("fail\r\n");
        }
    }

    rt_kprintf("end!\r\n");
}


