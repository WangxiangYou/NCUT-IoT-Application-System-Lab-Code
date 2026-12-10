/***********************************************************************
 * 这个例子是通过I2C接口读取AP3216C光强和接近传感器的数据
 * 效果：通过中断或轮询方式读取数据并通过串口输出
 * 包含硬件初始化、中断处理和数据处理功能
 * 使用RT-Thread操作系统和软件I2C驱动
************************************************************************/

#include <rtthread.h>
#include <rtdevice.h>

/* AP3216C寄存器定义 */
#define AP3216C_ADDR         0x1E    // I2C设备地址
#define AP3216C_SYS_CFG      0x00    // 系统配置寄存器
#define AP3216C_INT_CFG      0x01    // 中断配置寄存器
#define AP3216C_ALS_DATA_L   0x0C    // 光强数据低字节
#define AP3216C_ALS_DATA_H   0x0D    // 光强数据高字节
#define AP3216C_PS_DATA_L    0x0E    // 接近数据低字节
#define AP3216C_PS_DATA_H    0x0F    // 接近数据高字节
#define AP3216C_INT_PIN      5       // GPIO5作为中断引脚

/* 全局变量 */
static struct rt_i2c_bus_device *i2c_bus = NULL;  // I2C总线设备指针
static struct rt_event ap3216c_event;            // 事件控制块
static rt_device_t uart_dev = NULL;               // 串口设备句柄

/**
 * @brief 串口初始化函数
 * 查找并打开默认串口设备用于调试输出
 */
static void uart_init(void) {
    uart_dev = rt_device_find("uart");
    if (uart_dev) {
        if (rt_device_open(uart_dev, RT_DEVICE_FLAG_STREAM) != RT_EOK) {
            uart_dev = NULL;
        }
    }
}

/**
 * @brief 串口输出函数
 * 通过串口发送字符串数据
 * @param str 要发送的字符串
 */
static void uart_print(const char *str) {
    if (uart_dev) {
        rt_size_t len = rt_strlen(str);
        if (len > 0) {
            rt_device_write(uart_dev, 0, str, len);
        }
    }
}

/**
 * @brief 中断回调函数
 * 当传感器触发中断时发送事件
 * @param args 中断参数(未使用)
 */
static void ap3216c_irq_handler(void *args) {
    rt_event_send(&ap3216c_event, 0x01);
}

/**
 * @brief I2C写寄存器函数
 * 向AP3216C的指定寄存器写入数据
 * @param reg 寄存器地址
 * @param val 要写入的值
 * @return 成功返回RT_EOK，失败返回错误码
 */
static rt_err_t ap3216c_write(uint8_t reg, uint8_t val) {
    if (!i2c_bus) return -RT_ERROR;
    
    uint8_t buf[2] = {reg, val};
    struct rt_i2c_msg msg;
    msg.addr = AP3216C_ADDR;
    msg.flags = RT_I2C_WR;
    msg.buf = buf;
    msg.len = 2;
    
    return rt_i2c_transfer(i2c_bus, &msg, 1) == 1 ? RT_EOK : -RT_ERROR;
}

/**
 * @brief I2C读寄存器函数
 * 从AP3216C的指定寄存器读取数据
 * @param reg 寄存器地址
 * @param buf 存储读取数据的缓冲区
 * @param len 要读取的数据长度
 * @return 成功返回RT_EOK，失败返回错误码
 */
static rt_err_t ap3216c_read(uint8_t reg, uint8_t *buf, rt_size_t len) {
    if (!i2c_bus || !buf) return -RT_ERROR;
    
    struct rt_i2c_msg msgs[2];
    msgs[0].addr = AP3216C_ADDR;
    msgs[0].flags = RT_I2C_WR;
    msgs[0].buf = &reg;
    msgs[0].len = 1;
    
    msgs[1].addr = AP3216C_ADDR;
    msgs[1].flags = RT_I2C_RD;
    msgs[1].buf = buf;
    msgs[1].len = len;
    
    return rt_i2c_transfer(i2c_bus, msgs, 2) == 2 ? RT_EOK : -RT_ERROR;
}

/**
 * @brief 传感器初始化函数
 * 配置AP3216C的工作模式和中断
 * @return 成功返回RT_EOK，失败返回错误码
 */
static rt_err_t ap3216c_init(void) {
    rt_err_t ret;
    
    // 硬件复位
    if (ap3216c_write(AP3216C_SYS_CFG, 0x04) != RT_EOK) {
        uart_print("Reset failed\r\n");
        return -RT_ERROR;
    }
    rt_thread_mdelay(10);
    
    // 配置为ALS+PS连续测量
    if (ap3216c_write(AP3216C_SYS_CFG, 0x03) != RT_EOK) {
        uart_print("Mode config failed\r\n");
        return -RT_ERROR;
    }
    
    // 设置中断（光强+接近）
    if (ap3216c_write(AP3216C_INT_CFG, 0x03) != RT_EOK) {
        uart_print("Interrupt config failed\r\n");
        return -RT_ERROR;
    }
    
    // 配置中断引脚
    ret = rt_pin_attach_irq(AP3216C_INT_PIN, PIN_IRQ_MODE_FALLING, 
                          ap3216c_irq_handler, RT_NULL);
    if (ret != RT_EOK) {
        uart_print("Attach IRQ failed\r\n");
        return ret;
    }
    
    ret = rt_pin_irq_enable(AP3216C_INT_PIN, PIN_IRQ_ENABLE);
    if (ret != RT_EOK) {
        uart_print("Enable IRQ failed\r\n");
        return ret;
    }
    
    return RT_EOK;
}

/**
 * @brief 读取传感器数据函数
 * 获取光强和接近传感器的原始数据
 * @param als 存储光强数据的指针
 * @param ps 存储接近数据的指针
 * @return 成功返回RT_EOK，失败返回错误码
 */
static rt_err_t ap3216c_get_data(uint16_t *als, uint16_t *ps) {
    if (!als || !ps) return -RT_ERROR;
    
    uint8_t buf[4];
    
    if (ap3216c_read(AP3216C_ALS_DATA_L, buf, 2) != RT_EOK) {
        uart_print("ALS read failed\r\n");
        return -RT_ERROR;
    }
    *als = (buf[1] << 4) | (buf[0] & 0x0F); // 12位数据
    
    if (ap3216c_read(AP3216C_PS_DATA_L, &buf[2], 2) != RT_EOK) {
        uart_print("PS read failed\r\n");
        return -RT_ERROR;
    }
    *ps = (buf[3] << 8) | buf[2];
    
    return RT_EOK;
}

/**
 * @brief 传感器线程入口函数
 * 主循环中处理中断或轮询读取传感器数据
 * @param param 线程参数(未使用)
 */
static void ap3216c_thread(void *param) {
    uint16_t als, ps;
    char msg[64];
    
    while (1) {
        if (rt_event_recv(&ap3216c_event, 0x01, 
                         RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                         rt_tick_from_millisecond(1000), RT_NULL) == RT_EOK) {
            // 中断触发读取
            if (ap3216c_get_data(&als, &ps) == RT_EOK) {
                // 将浮点值转换为整数和小数部分 (0.35 = 35/100)
                uint32_t als_value = als * 35;
                uint16_t integer_part = als_value / 100;
                uint16_t decimal_part = als_value % 100;
                
                rt_snprintf(msg, sizeof(msg), 
                           "INT: ALS=%d.%02dlx PS=%d\r\n", 
                           integer_part, decimal_part, ps);
                uart_print(msg);
            }
        } else {
            // 定时读取
            if (ap3216c_get_data(&als, &ps) == RT_EOK) {
                uint32_t als_value = als * 35;
                uint16_t integer_part = als_value / 100;
                uint16_t decimal_part = als_value % 100;
                
                rt_snprintf(msg, sizeof(msg), 
                           "Poll: ALS=%d.%02dlx PS=%d\r\n",
                           integer_part, decimal_part, ps);
                uart_print(msg);
            }
        }
    }
}

/**
 * @brief 主函数
 * 初始化硬件和创建传感器线程
 * @return 成功返回0，失败返回-1
 */
int main(void) {
    // 初始化调试接口
    uart_init();
    uart_print("\r\nAP3216C Sensor Demo\r\n");
    
    // 初始化软件I2C引脚
    rt_pin_mode(11, PIN_MODE_OUTPUT_OD);
    rt_pin_mode(10, PIN_MODE_OUTPUT_OD);
    rt_pin_write(11, PIN_HIGH);
    rt_pin_write(10, PIN_HIGH);
    
    // 获取I2C总线
    i2c_bus = (struct rt_i2c_bus_device *)rt_device_find("i2c1");
    if (!i2c_bus) {
        uart_print("I2C Bus Init Failed!\r\n");
        return -1;
    }
    
    // 初始化事件和传感器
    if (rt_event_init(&ap3216c_event, "ap3216c", RT_IPC_FLAG_FIFO) != RT_EOK) {
        uart_print("Event init failed\r\n");
        return -1;
    }
    
    if (ap3216c_init() != RT_EOK) {
        uart_print("Sensor Init Failed!\r\n");
        return -1;
    }
    uart_print("AP3216C Ready\r\n");
    
    // 创建传感器线程
    rt_thread_t thread = rt_thread_create("ap3216c", ap3216c_thread, 
                                        NULL, 4096, 20, 10);
    if (thread) {
        rt_thread_startup(thread);
    } else {
        uart_print("Thread create failed\r\n");
        return -1;
    }
    
    return 0;
}