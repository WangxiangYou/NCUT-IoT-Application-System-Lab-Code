#include "key.h"

int key1_val = 1;
int key2_val = 1;
void KEY1pressed(void *args)     //设置LED2引脚为低电平
{
    key1_val=0;
}

void KEY2Pressed(void *args)    //设置LED2引脚为高电平
{
    key2_val=0;
}

void pin_led_sample(void)
{
    /* 按键0引脚为输入模式 */
    rt_pin_mode(KEY1_PIN, PIN_MODE_INPUT);
    /* 绑定中断，下降沿模式，回调函数名为LED_on */
    rt_pin_attach_irq(KEY1_PIN, PIN_IRQ_MODE_FALLING, KEY1pressed, RT_NULL);
    /* 使能中断 */
    rt_pin_irq_enable(KEY1_PIN, PIN_IRQ_ENABLE);

    /* 按键1引脚为输入模式 */
    rt_pin_mode(KEY2_PIN, PIN_MODE_INPUT);
    /* 绑定中断，下降沿模式，回调函数名为LED_off */
    rt_pin_attach_irq(KEY2_PIN, PIN_IRQ_MODE_FALLING, KEY2Pressed, RT_NULL);
    /* 使能中断 */
    rt_pin_irq_enable(KEY2_PIN, PIN_IRQ_ENABLE);
}