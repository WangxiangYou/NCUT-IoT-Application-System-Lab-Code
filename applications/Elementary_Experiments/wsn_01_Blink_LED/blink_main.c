/*********************************
   第1个例程，嵌入式编程的"Hello World!"
   功能：让LED灯闪烁起来
**********************************/

#include <stdio.h>
#include <rtthread.h>
#include <rtdevice.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "rom/ets_sys.h"
#include "soc/gpio_reg.h"

#define LED_PIN     8    
// 设置LED的引脚编号为8 
// LED长脚接LED_PIN，LED短脚接GND
void main(void)
{
    rt_pin_mode(LED_PIN, PIN_MODE_OUTPUT);  //配置GPIO8为推挽输出
    while (1)
    {
        rt_pin_write(LED_PIN, 1);  //设置LED引脚输出高电平，熄灭LED灯
        rt_thread_mdelay(1000);   //延时1s
        rt_pin_write(LED_PIN, 0);  //设置LED引脚输出低电平，点亮LED灯
        rt_thread_mdelay(1000);    //延时1s 
        rt_kprintf("- RT -     LED_BLINK_LOOP\n");
    }
}


