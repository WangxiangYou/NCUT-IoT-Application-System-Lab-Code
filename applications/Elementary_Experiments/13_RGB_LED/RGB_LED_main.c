/***********************************************************************
 * 这个例子是通过LED灯带控制库实现对ws2812b灯珠的驱动和控制
 * 效果：红，绿，蓝三种颜色间隔1秒交替闪烁
 * 具体驱动文件在drivers文件夹下
 * 可在终端界面执行 scons --menuconfig在env工具界面进行例程配置
************************************************************************/


#include <rtthread.h>
#include <rtdevice.h>
#include "driver/gpio.h"
#include "led_strip.h"       // LED灯带控制库
#include "esp_log.h"         // ESP32日志库

static const char *TAG = "Blink";  // 日志标签

#define BLINK_GPIO BLINK_STRIP_GPIO  // 定义LED控制引脚，通过menuconfig配置

static uint8_t s_led_state = 0;  // LED状态变量：0表示关，1表示开

#ifdef BLINK_LED_STRIP  // 如果配置为使用LED灯带

static led_strip_handle_t led_strip;  // LED灯带控制句柄

static uint32_t red=0,green=0,blue=0;//RGB参数配置

/**
 * @brief LED灯带控制函数
 * 根据s_led_state状态控制LED灯带
 */
static void blink_led(void)
{
    /* 当LED状态为开启时 */
    if (s_led_state) {
        /* 设置LED像素颜色：RGB(blue,green,red) -  */
        led_strip_set_pixel(led_strip, 0, blue, green, red);
        /* 刷新灯带以发送数据 */
        led_strip_refresh(led_strip);
    } else {
        /* 关闭所有LED像素 */
        led_strip_clear(led_strip);
    }
}

/**
 * @brief LED灯带初始化配置
 * 配置LED灯带使用的GPIO和参数
 */
static void configure_led(void)
{
    ESP_LOGI(TAG, "Example configured to blink addressable LED!");  // 日志输出
    
    /* LED灯带配置结构体 */
    led_strip_config_t strip_config = {
        .strip_gpio_num = BLINK_GPIO,  // 控制引脚
        .max_leds = 1,                 // 至少一个LED
    };
    
    /* RMT配置结构体（用于控制灯带） */
    led_strip_rmt_config_t rmt_config = {
        .resolution_hz = 10 * 1000 * 1000, // 10MHz分辨率
        .flags.with_dma = false,            // 不使用DMA
    };
    
    /* 创建新的RMT设备控制灯带 */
    ESP_ERROR_CHECK(led_strip_new_rmt_device(&strip_config, &rmt_config, &led_strip));

    /* 初始清除灯带状态 */
    led_strip_clear(led_strip);
}

#elif BLINK_LED_GPIO  // 如果配置为使用普通GPIO控制LED

/**
 * @brief GPIO控制LED函数
 * 根据s_led_state状态控制GPIO电平
 */
static void blink_led(void)
{
    /* 根据状态设置GPIO电平（低电平或高电平） */
    gpio_set_level(BLINK_GPIO, s_led_state);
}

/**
 * @brief GPIO控制LED初始化
 * 配置GPIO为输出模式
 */
static void configure_led(void)
{
    ESP_LOGI(TAG, "Example configured to blink GPIO LED!");  // 日志输出
    
    /* 重置GPIO引脚 */
    gpio_reset_pin(BLINK_GPIO);
    
    /* 设置GPIO为推挽输出模式 */
    gpio_set_direction(BLINK_GPIO, GPIO_MODE_OUTPUT);
}

#else
#error "unsupported LED type"  // 如果未配置LED类型则编译错误
#endif

/**
 * @brief 主函数
 * 初始化LED并进入主循环实现LED闪烁
 */
void main()
{
    configure_led();  // 初始化LED配置
    int count=0;
    while (1)  // 主循环
    {
        if(count%3==0) red=255,green=0,blue=0;
        else if(count%3==1) red=0,green=255,blue=0;
        else if(count%3==2) red=0,green=0,blue=255;
        blink_led();  // 根据当前状态控制LED
        
        /* 切换LED状态 */
        s_led_state = !s_led_state;
        
        /* 延时1秒 */
        rt_thread_mdelay(1000);
        count++;
        if(count>=3) count=0;
    }
}