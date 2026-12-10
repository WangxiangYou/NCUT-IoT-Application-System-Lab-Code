#include <rtthread.h>
#include <rtdevice.h>
#include "esp_log.h"
#include "drv_hwtimer.h"
#include <stdio.h>
#include <stdlib.h>
#include "lcd_ili9341.h"
#include <string.h>
#include "lvgl.h"
#include "lv_port_disp.h"
#include "lv_port_indev.h"
#include "key.h"
#include "uitest.h"
#include "gui_guider.h"
#include "custom.h"

static rt_mutex_t lvgl_api_lock;  
static volatile rt_bool_t system_running = RT_TRUE;  // 系统运行标志

// 共享
lv_ui guider_ui;

static const char *TAG = "screen";

// 内存监控任务
static void memory_monitor_task(void *arg)
{
    while (1) {
        // 使用正确的RT-Thread内存信息函数
    rt_size_t total = 0, used = 0, max_used = 0;

    rt_memory_info(&total, &used, &max_used);
        
        ESP_LOGI("MEM", "Total: %d, Used: %d, Max used: %d", 
                 total, used, max_used);
        rt_thread_mdelay(5000); // 每5秒检查一次
    }
}


// static void key_task(void *arg)
// {
//     int num=21;
//     char temp_str[12];

//     while (system_running) {

//         // 处理按键事件（带互斥锁保护）
//         if (key1_val == 0 ) {
//             ESP_LOGI(TAG, "key1press");
//             if (rt_mutex_take(lvgl_api_lock, RT_WAITING_FOREVER) == RT_EOK) {
//                 num++;
//                 if(num>30) num=30;
//                 snprintf(temp_str, sizeof(temp_str), "%d", num);
//                 lv_obj_set_y(guider_ui.homescreen_btn_1, 200);
//                 lv_label_set_text(guider_ui.homescreen_label_1, temp_str);
//                 rt_mutex_release(lvgl_api_lock);
//             }
//             key1_val = 1;  // 重置按键状态
//         }

//         if (key2_val == 0 ) {
//             ESP_LOGI(TAG, "key2press");
//             if (rt_mutex_take(lvgl_api_lock, RT_WAITING_FOREVER) == RT_EOK) {
//                 num--;
//                 if(num<0) num=0; 
//                 snprintf(temp_str, sizeof(temp_str), "%d", num);
//                 lv_obj_set_y(guider_ui.homescreen_btn_1, 152);
//                 lv_label_set_text(guider_ui.homescreen_label_1, temp_str);
//                 rt_mutex_release(lvgl_api_lock);
//             }
//             key2_val = 1; 
//         }

//         rt_thread_mdelay(20);  // 添加合理延时
//     }
// }

static void lvgl_task(void *arg)
{
    while (system_running) {
        // 保护LVGL主循环
        if (rt_mutex_take(lvgl_api_lock, 5) == RT_EOK) {  // 缩短超时时间
            lv_timer_handler();
            rt_mutex_release(lvgl_api_lock);
            rt_thread_mdelay(5);  // 确保其他线程有机会运行
        } else {
            // 仅在连续多次失败时警告
            static int fail_count = 0;
            if (++fail_count > 10) {
                ESP_LOGW(TAG, "LVGL lock contention high");
                fail_count = 0;
            }
        }     
    }
}

int main(void)
{
    ESP_LOGI(TAG, "System start!");
    
    // 初始化互斥锁
    lvgl_api_lock = rt_mutex_create("lvgl_lock", RT_IPC_FLAG_FIFO);
    if (lvgl_api_lock == RT_NULL) {
        ESP_LOGE(TAG, "Failed to create LVGL mutex");
        return -1;
    }

    // 1. 初始化SPI设备
    if (rt_hw_spi_device_attach("spi2", "ili9341", RT_BSP_SPI_CS) != RT_EOK) {
        ESP_LOGE(TAG, "Failed to attach LCD SPI device");
        goto error;  // 使用goto统一错误处理
    }

    // 2. 配置SPI参数
    struct rt_spi_configuration lcd_cfg = {
        .mode = RT_SPI_MASTER | RT_SPI_MODE_0 | RT_SPI_MSB,
        .data_width = 8,
        .max_hz = 40 * 1000 * 1000, // 40MHz
    };
  
    // 查找LCD SPI设备
    struct rt_spi_device *spi_dev_lcd = (struct rt_spi_device *)rt_device_find("ili9341");
    if (!spi_dev_lcd) {
        ESP_LOGE(TAG, "LCD SPI device not found");
        goto error;
    }
    
    // 配置LCD SPI
    if (rt_spi_configure(spi_dev_lcd, &lcd_cfg) != RT_EOK) {
        ESP_LOGE(TAG, "LCD SPI configuration failed");
        goto error;
    }
       
    // 3. 初始化LCD设备
    rt_device_t lcd = rt_device_find("lcd");
    if (!lcd) {
        ESP_LOGE(TAG, "LCD device not found");
        goto error;
    }
    
    if (rt_device_init(lcd) != RT_EOK) {
        ESP_LOGE(TAG, "LCD device init failed");
        goto error;
    }
    
    ESP_LOGI(TAG, "LCD init successfully");
    
    // 4. 初始化LVGL
    lv_init();
    
    // 初始化显示接口
    lv_port_disp_init();

    // 注册触摸屏输入设备
    lv_port_indev_init();

    // 增加延迟确保初始化完成
    rt_thread_mdelay(200);

    // 按键中断配置  
    // pin_led_sample();  //配合按键操作

    // 6. 显示LVGL UI
    ESP_LOGI(TAG, "Display LVGL UI");
    setup_ui(&guider_ui); //显示GUI_guider界面
    // example_lvgl_demo_ui();  //显示测试ui界面

    // 7. 创建线程（优先级从高到低排列）
    // LVGL线程 - 最高优先级，确保界面流畅
    rt_thread_t lvgl_thread = rt_thread_create("lvgl", lvgl_task, NULL, 4096, 10, 5);
    if (lvgl_thread) {
        rt_thread_startup(lvgl_thread);
    } else {
        ESP_LOGE(TAG, "Failed to create LVGL thread");
        goto error;
    }

    // // 按键任务线程 - 中等优先级
    // rt_thread_t key_thread = rt_thread_create("key", key_task, NULL, 2048, 15, 10);
    // if (key_thread) {
    //     rt_thread_startup(key_thread);
    // } else {
    //     ESP_LOGE(TAG, "Failed to create key thread");
    //     goto error;
    // }

    // 内存监控任务 - 最低优先级
    rt_thread_t mem_thread = rt_thread_create("mem_mon", memory_monitor_task, NULL, 2048, 20, 10);
    if (mem_thread) {
        rt_thread_startup(mem_thread);
    } else {
        ESP_LOGE(TAG, "Failed to create mem_mon thread");
        goto error;
    }

    // 主线程循环
    while (1) {
        // 可添加系统状态监控或命令处理
        rt_thread_mdelay(1000);
    }

error:
    // 错误处理：释放已创建资源
    if (lvgl_api_lock) {
        rt_mutex_delete(lvgl_api_lock);
    }
    system_running = RT_FALSE;
    return -1;
}