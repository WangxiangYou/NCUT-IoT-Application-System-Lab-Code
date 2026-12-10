/*
 * Copyright (c) 2006-2018, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2018-11-08     balanceTWK   first version
 */



#include <board.h>
#include <rtthread.h>
#include <rtdevice.h>

#ifdef RT_USING_I2C

#include "drv_soft_i2c.h"
#include "driver/gpio.h"



#define SCL_PIN BSP_I2C1_SCL_PIN
#define SDA_PIN BSP_I2C1_SDA_PIN

struct esp32_i2c
{
    struct rt_i2c_bit_ops ops;
    struct rt_i2c_bus_device i2c2_bus;
    char *device_name;
};

static struct esp32_i2c esp32_i2c_obj;



/**
 * This function initializes the i2c pin.
 *

 */
static void esp32_i2c_gpio_init()
{
    //注意在main函数里写入以下代码，初始化i2c引脚，这里初始化会导致rt调度器无法启动
    // rt_pin_mode(8, PIN_MODE_OUTPUT_OD);
    // rt_pin_mode(9, PIN_MODE_OUTPUT_OD);
    // rt_pin_write(8, PIN_HIGH);
    // rt_pin_write(9, PIN_HIGH);

}

/**
 * This function sets the sda pin.
 *

 */
static void esp32_set_sda(void *data, rt_int32_t state)
{
    if (state)
    {
        rt_pin_write(SDA_PIN, PIN_HIGH);
    }
    else
    {
        rt_pin_write(SDA_PIN, PIN_LOW);
    }
}

/**
 * This function sets the scl pin.
 *

 */
static void esp32_set_scl(void *data, rt_int32_t state)
{
    if (state)
    {
        rt_pin_write(SCL_PIN, PIN_HIGH);
    }
    else
    {
        rt_pin_write(SCL_PIN, PIN_LOW);
    }
}

/**
 * This function gets the sda pin state.
 *

 */
static rt_int32_t esp32_get_sda(void *data)
{

    return rt_pin_read(SDA_PIN);
}

/**
 * This function gets the scl pin state.
 *
 
 */
static rt_int32_t esp32_get_scl(void *data)
{

    return rt_pin_read(SCL_PIN);
}
/**
 * The time delay function.
 *

 */

static void esp32_udelay(rt_uint32_t milliseconds)
{
  int i=0;
  while (i<100)
  {
    i++;
  }
  
}

static const struct rt_i2c_bit_ops esp32_bit_ops_default =
{
    .data     = RT_NULL,
    .set_sda  = esp32_set_sda,
    .set_scl  = esp32_set_scl,
    .get_sda  = esp32_get_sda,
    .get_scl  = esp32_get_scl,
    .udelay   = esp32_udelay,
    .delay_us = 1,
    .timeout  = 100
};

/**


/* I2C initialization function */
int rt_soft_i2c_init(void)
{


    rt_err_t result;
    esp32_i2c_obj.device_name="i2c1";
    esp32_i2c_obj.ops = esp32_bit_ops_default;
    //esp32_i2c_obj.ops.data = (void*)&soft_i2c_config[i];
    esp32_i2c_obj.i2c2_bus.priv = &esp32_i2c_obj.ops;
    esp32_i2c_gpio_init();
   result = rt_i2c_bit_add_bus(&esp32_i2c_obj.i2c2_bus, esp32_i2c_obj.device_name);
        
    return RT_EOK;
}
INIT_BOARD_EXPORT(rt_soft_i2c_init);

#endif /* RT_USING_I2C */
