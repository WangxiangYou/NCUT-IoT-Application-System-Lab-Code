/***********************************************************************
 * 这是通过红外信号控制电器(空调)的代码
 * 主要功能：
 * 通过key1(长按开空调)
 * 通过key2(长按关空调)
 * 通过key1(短按升高温度)
 * 通过key2(短按降低温度)
 * 对象：目前基于NEC标准控制格力空调
 * 数据码由“0”“1”组成： 
 * 起始码（S）+35位数据码+连接码（C）+32位数据码 
 * 0的电平宽度为：560us低电平+560us高电平，
 * 1的电平宽度为：560us低电平+1690us高电平
 * 起始码S电平宽度为：9000us低电平+4500us高电平
 * 连接码C电平宽度为：560us低电平+20000us高电平
 * ！注意！控制空调的红外发射二极管波长必须是940nm,开发板上是840nm的，可在18口外接红外发射模块(940nm)即可
************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "source.h"
#include "stdio.h"
#include "key.h"

/* 引脚定义 */
#define IR_TX_GPIO_NUM       18   // 红外发射引脚

/* RMT红外参数 */
#define RMT_CLK_DIV          80      // 1MHz时钟 (80分频)
#define CARRIER_FREQ         38000   // 38kHz
#define CARRIER_DUTY         50      // 占空比50%
#define MAX_DECODED_SIZE     200     // 最大编码数

/* 红外信号定义 */
static rmt_symbol_word_t ir_symbols[MAX_DECODED_SIZE];
static size_t symbol_count = 0;

/* 空调控制参数 */
static int air_power = 1;     // 开关状态：0关,1开
static int air_temp = 24;     // 当前温度(16-30)
char temp_value[20] ={0};
static rt_tick_t key1_press_time = 0;     
static const rt_tick_t long_press_threshold = 1000; 

/* RMT红外控制 */
static rmt_channel_handle_t ir_tx_chan = NULL;
static rmt_encoder_handle_t ir_encoder = NULL;
static rmt_transmit_config_t ir_tx_config = { .loop_count = 0 };

/* 定义空调数据码 */
uint8_t bin_data[67] = {
    1,0,0,      //模式位(000(自动),100(制冷),010(除湿),110(通风),001(制热))
    1,          //开关(1/0)
    1,0,        //风速(00自动,10一级,01二级,11三级)
    0,          //扫风
    0,          //睡眠
    1,0,0,0,    //温度(0000(16)->1000(17)..0111(30)逆序递增)
    0,0,0,0,0,0,0,0,//定时数据
    0,          //加湿
    1,          //灯光
    0,          //负离子
    0,          //节电
    0,          //换气
    0,0,0,1,0,1,0,0,1,0,//固定值
    0,          //上下扫风
    0,0,0,
    1,          //左右扫风
    0,0,0,
    0,0,        //温度显示
    0,0,0,1,0,0,0,0,0,0,
    0,0,0,0,0,0,
    0,         //节能
    0,
    1,1,1,0    //校验码
};

/* 函数声明 */
rt_err_t init_ir_tx(void);
void init_keys(void);
void key_scan_thread_entry(void *parameter);
void hardware_init(void);
void send_ir_signal(void);
void update_ir_data(void);


// oled显示
struct rt_spi_device *spi_Oled_device;
/* 将OLED显示屏挂载到SPI总线上，并找到设备*/
void get_device()
{
    // 1. 初始化SPI设备
    rt_hw_spi_device_attach("spi2", "oled", RT_BSP_SPI_CS);
    
    // 2. 查找SPI设备
    spi_Oled_device = (struct rt_spi_device *)rt_device_find("oled");
    if (!spi_Oled_device) {
        printf("fail to attach spi device!!!");
    }
}

/* 将OLED显示屏初始化*/
void rt_Oled_SPI_init()
{
    rt_ssd1306_gpio_init();
    rt_ssd1306_reset();
    rt_ssd1306_panel_init(spi_Oled_device);
}

/*----------------------------------------------------------
 * 更新红外数据码(根据空调当前状态)
 *---------------------------------------------------------*/
void update_ir_data(void)
{
    /* 模式位固定为制冷100 */
    bin_data[0] = 1;
    bin_data[1] = 0;
    bin_data[2] = 0;
    
    /* 开关状态 */
    bin_data[3] = air_power;
    
    /* 温度处理: 24℃为基准 */
    int temp_val = air_temp - 16;
    if (temp_val < 0) temp_val = 0;
    if (temp_val > 14) temp_val = 14;
    
    // 正常二进制(4位): 24℃->8(1000)
    uint8_t normal_bin[4] = {
        (temp_val >> 3) & 1, // 最高位
        (temp_val >> 2) & 1,
        (temp_val >> 1) & 1,
        temp_val & 1          // 最低位
    };
    
    // 逆序存入数据码(协议要求): 1000 -> 0001
    bin_data[8] = normal_bin[3]; // 原最低位变最高位
    bin_data[9] = normal_bin[2];
    bin_data[10] = normal_bin[1];
    bin_data[11] = normal_bin[0]; // 原最高位变最低位
    
    /* 计算校验码: (温度-18 + 开关*8)的低四位逆序 */
    int checksum_val = (air_temp - 18 + (air_power ? 8 : 0)) & 0x0F;
    uint8_t checksum_bin[4] = {
        (checksum_val >> 3) & 1,  // 最高位
        (checksum_val >> 2) & 1,
        (checksum_val >> 1) & 1,
        checksum_val & 1          // 最低位
    };
    
    // 逆序存入校验位(63-66位置)
    bin_data[63] = checksum_bin[3]; // 原最低位放最高位
    bin_data[64] = checksum_bin[2];
    bin_data[65] = checksum_bin[1];
    bin_data[66] = checksum_bin[0]; // 原最高位放最低位
}

/*----------------------------------------------------------
 * 将数据码转换为RMT符号
 *---------------------------------------------------------*/
static void bin_to_symbols(void)
{
    /* 添加引导码: 9ms低电平 + 4.5ms高电平 */
    ir_symbols[symbol_count++] = (rmt_symbol_word_t) {
        .level0 = 1,
        .duration0 = 9000,  // 低电平时间
        .level1 = 0,
        .duration1 = 4500    // 高电平时间
    };
    
    /* 处理所有数据位 */
    size_t bin_lenth = sizeof(bin_data)/sizeof(bin_data[0]);

    for (size_t i = 0; i < bin_lenth; i++) {

        if(i == 35) // 35位后添加连接码
        {
            ir_symbols[symbol_count++] = (rmt_symbol_word_t) {
                .level0 = 1,  // 低电平
                .duration0 = 560,
                .level1 = 0,  // 高电平
                .duration1 = 20000  // 20ms高电平
            };
        }
        
        uint32_t duration_high = bin_data[i] ? 1690 : 560;
        
        ir_symbols[symbol_count++] = (rmt_symbol_word_t) {
            .level0 = 1,  // 低电平(有载波)
            .duration0 = 560,
            .level1 = 0,  // 高电平(无载波)
            .duration1 = duration_high
        };
        
        if (symbol_count >= MAX_DECODED_SIZE) {
            printf("[错误] 符号数组溢出\n");
            return;
        }
    }
    
    /* 添加结束脉冲: 560μs低电平 + 20000μs高电平 */
    ir_symbols[symbol_count++] = (rmt_symbol_word_t) {
        .level0 = 1,
        .duration0 = 560,   // 结束脉冲低电平
        .level1 = 0,
        .duration1 = 20000   // 结束脉冲高电平
    };
    
    printf("[红外] 信号转换完成 (%d个符号)\n", symbol_count);
}

/*----------------------------------------------------------
 * 发送红外信号
 *---------------------------------------------------------*/
void send_ir_signal(void)
{
    /* 转换Bin数据为RMT符号 */
    symbol_count = 0;
    bin_to_symbols();
    
    if (symbol_count == 0) {
        printf("[错误] 没有可发送的符号\n");
        return;
    }
    
    /* 发送前点亮LED */
    rt_pin_write(LED_PIN, 1);
    
    /* 使用复制编码器发送信号 */
    rmt_transmit(ir_tx_chan, ir_encoder, ir_symbols, 
                symbol_count * sizeof(rmt_symbol_word_t), &ir_tx_config);
    
    /* 等待发送完成 */
    rmt_tx_wait_all_done(ir_tx_chan, RT_WAITING_FOREVER);
    
    /* 发送后熄灭LED */
    rt_pin_write(LED_PIN, 0);
    
    printf("[红外] 信号已发送(温度:%d℃,状态:%s)\n", 
               air_temp, air_power ? "开" : "关");
    
    /* LED闪烁指示发送成功 */
    for (int i = 0; i < 3; i++) {
        rt_pin_write(LED_PIN, 1);
        rt_thread_mdelay(100);
        rt_pin_write(LED_PIN, 0);
        rt_thread_mdelay(100);
    }
}

/*----------------------------------------------------------
 * 红外初始化（适配RT-Thread）
 *---------------------------------------------------------*/
rt_err_t init_ir_tx(void)
{
    /* 创建复制编码器 */
    rmt_copy_encoder_config_t config = {};
    if(rmt_new_copy_encoder(&config, &ir_encoder) != RT_EOK) {
        printf("[错误] 复制编码器创建失败\n");
        return RT_ERROR;
    }
    
    /* 配置GPIO18为输出模式 */
    rt_pin_mode(IR_TX_GPIO_NUM, PIN_MODE_OUTPUT);
    rt_pin_write(IR_TX_GPIO_NUM, 0);
    
    rmt_tx_channel_config_t tx_config = {
        .gpio_num = IR_TX_GPIO_NUM,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = 1000000,  // 1MHz, 1μs分辨率
        .mem_block_symbols = 64,
        .trans_queue_depth = 4,
        .flags.invert_out = false, // 正常输出
    };
    
    if(rmt_new_tx_channel(&tx_config, &ir_tx_chan) != RT_EOK) {
        return RT_ERROR;
    }
    
    // 配置38kHz载波
    rmt_carrier_config_t carrier = {
        .duty_cycle = 0.5,
        .frequency_hz = CARRIER_FREQ,
    };
    rmt_apply_carrier(ir_tx_chan, &carrier);
    
    if(rmt_enable(ir_tx_chan) != RT_EOK) {
        return RT_ERROR;
    }
    
    return RT_EOK;
}

/*----------------------------------------------------------
 * 按键初始化
 *---------------------------------------------------------*/
void init_keys(void)
{
    //按键中断配置
    pin_led_sample();

    #ifdef SOC_GPIO_SUPPORT_DEEPSLEEP_WAKEUP
    gpio_deep_sleep_wakeup_enable(KEY1_PIN, GPIO_INTR_LOW_LEVEL);
    #endif
    
    printf("[按键] GPIO配置完成 (KEY1:GPIO%d, KEY2:GPIO%d)\n", KEY1_PIN, KEY2_PIN);
    
    // 创建按键扫描线程
    rt_thread_t thread = rt_thread_create(
        "key_scan", 
        key_scan_thread_entry, 
        RT_NULL,
        2048,
        20,
        10
    );
    
    if (thread) {
        rt_thread_startup(thread);
    } else {
        printf("[错误] 按键线程创建失败\n");
    }
}

/*----------------------------------------------------------
 * 按键扫描线程
 *---------------------------------------------------------*/
void key_scan_thread_entry(void *parameter) 
{
    key_state_t key1_state = KEY_IDLE;
    key_state_t key2_state = KEY_IDLE;
    rt_tick_t key1_tick = 0, key2_tick = 0;
    
    while (1) {
        /* KEY1处理 - 支持短按/长按 */
        switch(key1_state) {
            case KEY_IDLE:
                if(key1_val == 0) { // 按下
                    key1_state = KEY_PRESSED;
                    key1_tick = rt_tick_get();
                    printf("[按键] KEY1按下\n");
                }
                break;
                
            case KEY_PRESSED:
                if(rt_pin_read(KEY1_PIN) == 1) { // 释放
                    key1_val = 1;
                    rt_tick_t duration = rt_tick_get() - key1_tick;
                    if(duration > 50 && duration < long_press_threshold) {
                        printf("[按键] KEY1短按\n");
                        /* 短按功能：升高温度 */
                        if(air_power && air_temp < 30) {
                            air_temp++;
                            update_ir_data();
                            send_ir_signal();
                        }
                    }
                    key1_state = KEY_IDLE;
                } 
                else if(rt_tick_get() - key1_tick >= long_press_threshold) {
                    printf("[按键] KEY1长按\n");
                    /* 长按功能：开空调 */
                    if(!air_power) {
                        air_power = 1;
                        // 确保温度在合理范围内
                        if(air_temp < 16 || air_temp > 30) {
                            air_temp = 17;
                        }
                        update_ir_data();
                        send_ir_signal();
                    }
                    key1_state = KEY_LONG_PRESS;
                }
                break;
                
            case KEY_LONG_PRESS:
                if(rt_pin_read(KEY1_PIN) == 1) { // 释放
                    key1_val = 1;
                    key1_state = KEY_IDLE;
                }
                break;
        }
        
        /* KEY2处理 - 支持短按/长按 */
        switch(key2_state) {
            case KEY_IDLE:
                if(key2_val == 0) { // 按下
                    key2_state = KEY_PRESSED;
                    key2_tick = rt_tick_get();
                    printf("[按键] KEY2按下\n");
                }
                break;
                
            case KEY_PRESSED:
                if(rt_pin_read(KEY2_PIN) == 1) { // 释放
                    key2_val = 1;
                    rt_tick_t duration = rt_tick_get() - key2_tick;
                    if(duration > 50 && duration < long_press_threshold) {
                        printf("[按键] KEY2短按\n");
                        /* 短按功能：降低温度 */
                        if(air_power && air_temp > 16) {
                            air_temp--;
                            update_ir_data();
                            send_ir_signal();
                        }
                    }
                    key2_state = KEY_IDLE;
                }
                else if(rt_tick_get() - key2_tick >= long_press_threshold) {
                    printf("[按键] KEY2长按\n");
                    /* 长按功能：关空调 */
                    if(air_power) {
                        air_power = 0;
                        update_ir_data();
                        send_ir_signal();
                    }
                    key2_state = KEY_LONG_PRESS;
                }
                break;
                
            case KEY_LONG_PRESS:
                if(rt_pin_read(KEY2_PIN) == 1) { // 释放
                    key2_val = 1;
                    key2_state = KEY_IDLE;
                }
                break;
        }
        sprintf(temp_value,"airtemp:%d",air_temp);
        rt_ssd1306_display_text(3, temp_value, strlen(temp_value));
        rt_thread_mdelay(20); // 50Hz扫描频率
    }
}

/*----------------------------------------------------------
 * 硬件初始化
 *---------------------------------------------------------*/
void hardware_init(void) 
{
    // LED初始化
    rt_pin_mode(LED_PIN, PIN_MODE_OUTPUT);
    rt_pin_write(LED_PIN, 0);
    printf("[硬件] LED就绪 (GPIO%d)\n", LED_PIN);
    
    //OLED初始化
    get_device();
    rt_Oled_SPI_init();


    // 红外初始化
    if (init_ir_tx() != RT_EOK) {
        printf("[错误] 红外初始化失败\n");
        // 错误指示：LED闪烁
        while(1) {
            rt_pin_write(LED_PIN, !rt_pin_read(LED_PIN));
            rt_thread_mdelay(200);
        }
    }
    
    // 按键初始化
    init_keys();
    
    printf("[系统] 硬件初始化完成\n");
}

/*----------------------------------------------------------
 * 主函数
 *---------------------------------------------------------*/
int main(void) 
{
    printf("\n===== 红外信号发送器 =====\n");
    printf("硬件: ESP32-C6\n");
    printf("红外: GPIO%d (38kHz)\n", IR_TX_GPIO_NUM);
    printf("按键: KEY1(GPIO%d), KEY2(GPIO%d)\n", KEY1_PIN, KEY2_PIN);
    printf("空调: 当前状态: %s, 温度: %d℃\n", air_power ? "开" : "关", air_temp);
    printf("编译: %s %s\n", __DATE__, __TIME__);
    printf("========================\n");
    
    hardware_init();
    
    while (1) {
        rt_thread_mdelay(1000);
    }
    return 0;
}