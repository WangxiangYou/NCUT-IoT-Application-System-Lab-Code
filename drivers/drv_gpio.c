/*
 * Copyright (c) 2021-2022, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2024-03-31     TDY    first version
 *
 */

 #include <rtthread.h>
 #include <rtdevice.h>
 #include "driver/gpio.h"
 #include "esp_log.h"
 #ifdef RT_USING_PIN
 
 
 #define ESP_INTR_FLAG_DEFAULT 0
 //自定义
 static bool isr_service_installed = false;

 static void mcu_pin_write(rt_device_t dev, rt_base_t pin, rt_uint8_t value)
 {
     gpio_set_level(pin, value);
     /*TODO:set gpio out put mode */
 }
 
 static rt_ssize_t mcu_pin_read(rt_device_t dev, rt_base_t pin)
 {
     rt_uint8_t value;
     value = gpio_get_level(pin);
     return (rt_ssize_t)value;
 }
 static gpio_config_t init_io(gpio_num_t num)
 {
     gpio_config_t io_conf;
     io_conf.intr_type = GPIO_INTR_DISABLE;
     io_conf.mode = GPIO_MODE_OUTPUT;
     io_conf.pin_bit_mask = (1ULL << num);
     io_conf.pull_down_en = 0;
     io_conf.pull_up_en = 0;
     return io_conf;
 }
 gpio_config_t io_conf;
 static void mcu_pin_mode(rt_device_t dev, rt_base_t pin, rt_uint8_t mode)
 {
    
     
     io_conf.pin_bit_mask = (1ULL << pin);
     io_conf.pull_down_en = 0;
     io_conf.pull_up_en = 0;
     if (mode == PIN_MODE_OUTPUT)
     {
         gpio_set_direction(pin, GPIO_MODE_OUTPUT);
         io_conf.mode = GPIO_MODE_OUTPUT;
     }
     if (mode == PIN_MODE_INPUT)
     {
         gpio_set_direction(pin, GPIO_MODE_INPUT);
         io_conf.mode = GPIO_MODE_INPUT;
     }
     if (mode == PIN_MODE_OUTPUT_OD)
     {
         gpio_set_direction(pin, GPIO_MODE_INPUT_OUTPUT_OD);
         io_conf.mode = GPIO_MODE_INPUT_OUTPUT_OD;
     } 
     gpio_config(&io_conf);
     /*TODO:set gpio  mode */
 }
 
 
 static rt_err_t mcu_pin_attach_irq(struct rt_device *device, rt_base_t pin,
                                    rt_uint8_t irq_mode, void (*hdr)(void *args), void *args)
 {
     //gpio_config_t io_conf; //zero-initialize the config structure.
       
     io_conf.pin_bit_mask = (1ULL << pin);; //bit mask of the pins
     //io_conf.mode = PIN_MODE_INPUT_PULLUP; //set as input mode
    
 
     if(irq_mode==PIN_IRQ_MODE_RISING )
     {
         io_conf.intr_type = GPIO_INTR_POSEDGE; // 上升沿触发
         io_conf.pull_up_en = 0; //enable pull-up mode
         io_conf.pull_down_en = 1;
     }
     if(irq_mode==PIN_IRQ_MODE_FALLING)
     {
         io_conf.intr_type = GPIO_INTR_NEGEDGE; // 下降沿触发 
         io_conf.pull_up_en = 1; //enable pull-up mode
         io_conf.pull_down_en = 0;
     }
     if(irq_mode==PIN_IRQ_MODE_RISING_FALLING)
     {
         io_conf.intr_type = GPIO_INTR_ANYEDGE; // 上升沿和下降沿触发
         io_conf.pull_up_en = 1; //enable pull-up mode
         io_conf.pull_down_en = 0;
     }
     if(irq_mode==PIN_IRQ_MODE_HIGH_LEVEL)
     {
         io_conf.intr_type = GPIO_INTR_HIGH_LEVEL; // 高电平触发 
         io_conf.pull_up_en = 0; //enable pull-up mode
         io_conf.pull_down_en = 1;
     }
     if(irq_mode==PIN_IRQ_MODE_LOW_LEVEL)
     {
         io_conf.intr_type = GPIO_INTR_LOW_LEVEL; // 低电平触发 
         io_conf.pull_up_en = 1; //enable pull-up mode
         io_conf.pull_down_en = 0;
     }
    gpio_config(&io_conf);
    if (!isr_service_installed) {
        esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_DEFAULT);
        if (err == ESP_OK) {
            isr_service_installed = true;
        }
    }
    gpio_isr_handler_add(pin, *hdr, (void*) pin);
     /*TODO: start irq handle */
     return RT_EOK;
 }
 
 static rt_err_t mcu_pin_dettach_irq(struct rt_device *device, rt_base_t pin)
 {
     /*TODO:disable gpio irq handle */
     gpio_isr_handler_add(pin,RT_NULL, (void*) pin);
     return RT_EOK;
 }
 
 static rt_err_t mcu_pin_irq_enable(struct rt_device *device, rt_base_t pin,
                                    rt_uint8_t enabled)
 {
     if(enabled==PIN_IRQ_ENABLE)
     {
         gpio_intr_enable(pin);
         return RT_EOK;
     }
     if(enabled==PIN_IRQ_DISABLE)
     {
         gpio_intr_disable(pin);
         return RT_EOK;
     }
     /*TODO:start irq handle */
     return RT_ERROR;
 }
 
 const static struct rt_pin_ops _mcu_pin_ops =
 {
     mcu_pin_mode,
     mcu_pin_write,
     mcu_pin_read,
     mcu_pin_attach_irq,
     mcu_pin_dettach_irq,
     mcu_pin_irq_enable,
     RT_NULL,
 };
 
 int rt_hw_pin_init(void)
 {
     /*TODO: INIT THE GPIO CLOCK AND OTHER */
     return rt_device_pin_register("pin", &_mcu_pin_ops, RT_NULL);
 }
 INIT_BOARD_EXPORT(rt_hw_pin_init);
 
 #endif /* RT_USING_PIN */
 