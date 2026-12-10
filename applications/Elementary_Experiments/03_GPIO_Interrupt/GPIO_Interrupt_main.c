/************************************************
   第3个例程，用按键触发中断来控制LED灯的亮灭
   按键1：按下并保持，LED灯点亮，松开按键后LED灯熄灭
   按键2：按下并保持，LED灯闪烁，松开按键后LED灯熄灭
*************************************************/
#include <rtthread.h>
#include "board.h"
#include <rtdevice.h>
#include "esp_log.h"  
#define DBG_TAG "main"
#define DBG_LVL DBG_LOG
#include <rtdbg.h>
 
#define LED1_PIN    3               //引脚编号 
#define KEY1_PIN    0               //按键引脚定义
#define KEY2_PIN    1               
static const char *TAG = "LED";  // 日志标签
static const char *state="OFF";
int count1=0;
int count2=0;
/*
 * 程序清单：这是一个 PIN 设备使用例程
 * 程序功能：通过按键控制LED对应引脚的电平状态控制LED
*/

void LED_on(void *args)     //设置LED2引脚为低电平
{
    rt_pin_write(LED1_PIN, PIN_LOW);
    count1++;
    state="ON";
}

void LED_off(void *args)    //设置LED2引脚为高电平
{
    rt_pin_write(LED1_PIN, PIN_HIGH);
    count2++;
    state="OFF";
}

static void pin_led_sample(void)
{
    /* LED2引脚为输出模式 */
    rt_pin_mode(LED1_PIN, PIN_MODE_OUTPUT);

    /* 默认高电平 */
    rt_pin_write(LED1_PIN, PIN_HIGH);

    /* 按键0引脚为输入模式 */
    rt_pin_mode(KEY1_PIN, PIN_MODE_INPUT);
    /* 绑定中断，下降沿模式，回调函数名为LED_on */
    rt_pin_attach_irq(KEY1_PIN, PIN_IRQ_MODE_FALLING, LED_on, RT_NULL);
    /* 使能中断 */
    rt_pin_irq_enable(KEY1_PIN, PIN_IRQ_ENABLE);

    /* 按键1引脚为输入模式 */
    rt_pin_mode(KEY2_PIN, PIN_MODE_INPUT);
    /* 绑定中断，下降沿模式，回调函数名为LED_off */
    rt_pin_attach_irq(KEY2_PIN, PIN_IRQ_MODE_FALLING, LED_off, RT_NULL);
    /* 使能中断 */
    rt_pin_irq_enable(KEY2_PIN, PIN_IRQ_ENABLE);
}


void  main(){
    pin_led_sample();  //调用函数，实现功能。
    while (1)
    {
        ESP_LOGI(TAG,"%s numkey1:%d numkey2:%d",state,count1,count2);
        rt_thread_mdelay(1000);  //延时1秒
    }
}

