/************************************************
   第2个例程，用按键来控制LED灯的亮灭
   按键1：按下并保持，LED灯点亮，松开按键后LED灯熄灭
   按键2：按下并保持，LED灯闪烁，松开按键后LED灯熄灭
*************************************************/
#include <stdio.h>
#include <rtthread.h>
#include <rtdevice.h>
#include "driver/gpio.h"
#include "esp_log.h"
#include "rom/ets_sys.h"
#include "soc/gpio_reg.h"

#define LED_PIN     3    
#define KEY_1       0   
#define KEY_2       1     
// 设置LED的引脚编号为3,因为TDY_C6开发板是GPIO3连接LED的阴极
// TDY_C6开发板上KEY1/KEY2分别连接GPIO0和GPIO1，按下GPIO口是低电平
void main(void)
{
    rt_pin_mode(LED_PIN, PIN_MODE_OUTPUT);  //配置GPIO3为推挽输出
    rt_pin_mode(KEY_1, PIN_MODE_INPUT);  //配置用于KEY1按键的GPIO0为输入
    rt_pin_mode(KEY_2, PIN_MODE_INPUT);  //配置用于KEY2按键的GPIO1为输入
    uint8_t KEY_1_Status, KEY_2_Status; 
    while (1)
    {
        KEY_1_Status = rt_pin_read(KEY_1);
        KEY_2_Status = rt_pin_read(KEY_2);
        if(!KEY_1_Status)
            rt_pin_write(LED_PIN, 0);  //设置LED引脚输出高电平，点亮LED灯
        else
            rt_pin_write(LED_PIN, 1);  //设置LED引脚输出低电平，熄灭LED灯
        if(!KEY_2_Status)
            {
                rt_pin_write(LED_PIN, 0);  //设置LED引脚输出低电平，点亮LED灯
                rt_thread_mdelay(100);    //延时0.1s 
                rt_pin_write(LED_PIN, 1);  //设置LED引脚输出低电平，熄灭LED灯
                rt_thread_mdelay(100);   //延时0.1s
            }      
        rt_thread_mdelay(10);   //让RTT系统进行任务切换          
    }
}


