/***********************************************************************
 * 这个例子是UART串口应用
 * 效果：先通过串口输出自定义字符串
 *      然后，将串口接收到的数据再错位串口输出
 * rtconfig.h中关于串口的宏定义如下：
 * #define RT_BSP_UART_PORT 0
 * #define RT_BSP_UART_TX_PIN 16
 * #define RT_BSP_UART_RX_PIN 17
 * UART相关参数设置在/drivers/drv_uart.c中配置，
 * 波特率是115200,8位数据、1位停止、无奇偶校验
************************************************************************/

#include <rtthread.h>
#include <rtdevice.h>
#include <board.h>

/* 全局变量 */
static rt_device_t uart_dev = NULL;    // 串口设备句柄

/* 使用控制台设备名，避免写死不存在的"uart"设备 */
#define UART_APP_DEV_NAME RT_CONSOLE_DEVICE_NAME

/**
 * @brief UART轮询处理线程
 * 在后台线程中处理UART接收和echo
 * @param parameter 线程参数（未使用）
 */
static void uart_echo_thread(void *parameter) {
    char ch;
    
    rt_thread_mdelay(500);  /* 等待初始化完成 */
    
    while(1) {
        if (uart_dev == NULL) {
            rt_thread_mdelay(100);
            continue;
        }
        
        /* 轮询读取数据 */
        if(rt_device_read(uart_dev, -1, &ch, 1) == 1) {
            /* 处理echo：字符+1后发送回去 */
            ch = ch + 1;
            rt_device_write(uart_dev, 0, &ch, 1);
        }
        
        rt_thread_mdelay(10);
    }
}

/**
 * @brief 串口初始化函数
 * 查找并打开默认串口设备用于调试输出
 */
static void uart_init(void) {
    uart_dev = rt_device_find(UART_APP_DEV_NAME);
    if (uart_dev == RT_NULL) return;

    if (rt_device_open(uart_dev, RT_DEVICE_FLAG_STREAM | RT_DEVICE_FLAG_INT_RX) != RT_EOK) {
        uart_dev = RT_NULL;
        return;
    }
    
    /* 手动启用接收中断 */
    rt_device_control(uart_dev, RT_DEVICE_CTRL_SET_INT, RT_NULL);
}


/**
 * @brief 串口设置修改函数（运行时修改波特率）
 * 使用直接调用驱动ops的方法，绕过RT-Thread框架限制
 * 
 * 原理：rt_device_control框架对CONFIG命令有保护，
 * 但直接调用serial->ops->control可以绕过此限制
 */
static void uart_config_update(void) {
    struct serial_configure config = RT_SERIAL_CONFIG_DEFAULT;
    
    if (uart_dev == RT_NULL) {
        return;
    }
    
    /* 准备新配置参数 */
    config.baud_rate = BAUD_RATE_57600;        /* 目标波特率 */
    config.data_bits = DATA_BITS_8;
    config.stop_bits = STOP_BITS_1;
    config.bufsz     = 128;
    config.parity    = PARITY_NONE;
    
    /* 获取serial_device并直接调用control函数 */
    struct rt_serial_device *serial = (struct rt_serial_device *)uart_dev;
    
    if (serial == NULL || serial->ops == NULL || serial->ops->control == NULL) {
        return;
    }
    
    /* 直接调用驱动的control函数，绕过rt_device_control框架 */
    serial->ops->control(serial, RT_DEVICE_CTRL_CONFIG, &config);
    
    /* 关闭和重新打开设备以稳定新的波特率 */
    rt_device_close(uart_dev);
    rt_thread_mdelay(100);
    rt_device_open(uart_dev, RT_DEVICE_FLAG_STREAM | RT_DEVICE_FLAG_INT_RX);
    rt_thread_mdelay(100);
    
    /* 重新启用中断 */
    rt_device_control(uart_dev, RT_DEVICE_CTRL_SET_INT, RT_NULL);
}

/**
 * @brief 串口输出函数
 * 通过串口发送字符串数据
 * @param str 要发送的字符串
 */
static void uart_print(const char *str) {
    if (uart_dev) rt_device_write(uart_dev, 0, str, rt_strlen(str));
}

void main(void)
{
    rt_thread_t tid;
    
    uart_init();  /* 初始化串口 */

    if (uart_dev == RT_NULL) return;

    /* 在115200波特率下输出初始信息 */
    rt_kprintf("\n");
    uart_print("Hello UART! \r\n");  // 用串口输出字符串
    uart_print("This is a sample program! \r\n");
    uart_print("\r\n");
    
    rt_thread_mdelay(200);

    /* 调用函数修改波特率 */
    uart_config_update(); 

    /* 波特率已修改为57600，以下消息将以57600发送 */
    rt_thread_mdelay(200);
    uart_print("Hello UART! \r\n");  // 用串口输出字符串
    uart_print("This is a sample program! \r\n");
    
    /* 创建UART echo处理线程 - 在后台轮询处理，不阻塞FinSH */
    tid = rt_thread_create("uart_echo", uart_echo_thread, NULL, 1024, 20, 10);
    if (tid != NULL) {
        rt_thread_startup(tid);
    }
}