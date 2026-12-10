/***********************************************************************
 * 这个例子是通过I2C接口读取ICM-20608-G加速度计和陀螺仪的数据
 * 效果：通过中断或轮询方式读取数据并通过串口输出
 * 包含设备ID验证、传感器配置、中断处理和数据读取功能
 * 使用RT-Thread操作系统和软件I2C驱动
************************************************************************/

#include <rtthread.h>
#include <rtdevice.h>

/* ICM-20608-G寄存器定义 */
#define ICM20608_ADDR         0x68    // 当AD0引脚接地时为0x68，接VCC时为0x69
#define ICM20608_WHO_AM_I     0x75    // 设备ID寄存器
#define ICM20608_PWR_MGMT_1   0x6B    // 电源管理寄存器1
#define ICM20608_CONFIG       0x1A    // 配置寄存器
#define ICM20608_GYRO_CONFIG  0x1B    // 陀螺仪配置寄存器
#define ICM20608_ACCEL_CONFIG 0x1C    // 加速度计配置寄存器
#define ICM20608_ACCEL_XOUT_H 0x3B    // 加速度计X轴高字节
#define ICM20608_GYRO_XOUT_H  0x43    // 陀螺仪X轴高字节
#define ICM20608_INT_PIN_CFG  0x37    // 中断引脚配置寄存器
#define ICM20608_INT_ENABLE   0x38    // 中断使能寄存器
#define ICM20608_INT_STATUS   0x3A    // 中断状态寄存器
#define ICM20608_INT_PIN      4       // GPIO4作为中断引脚

/* 全局变量 */
static struct rt_i2c_bus_device *i2c_bus = NULL;  // I2C总线设备指针
static struct rt_event icm20608_event;            // 事件控制块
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
static void icm20608_irq_handler(void *args) {
    rt_event_send(&icm20608_event, 0x01);
}

/**
 * @brief I2C写寄存器函数
 * 向ICM20608的指定寄存器写入数据
 * @param reg 寄存器地址
 * @param val 要写入的值
 * @return 成功返回RT_EOK，失败返回错误码
 */
static rt_err_t icm20608_write(uint8_t reg, uint8_t val) {
    if (!i2c_bus) return -RT_ERROR;
    
    uint8_t buf[2] = {reg, val};
    struct rt_i2c_msg msg;
    msg.addr = ICM20608_ADDR;
    msg.flags = RT_I2C_WR;
    msg.buf = buf;
    msg.len = 2;
    
    return rt_i2c_transfer(i2c_bus, &msg, 1) == 1 ? RT_EOK : -RT_ERROR;
}

/**
 * @brief I2C读寄存器函数
 * 从ICM20608的指定寄存器读取数据
 * @param reg 寄存器地址
 * @param buf 存储读取数据的缓冲区
 * @param len 要读取的数据长度
 * @return 成功返回RT_EOK，失败返回错误码
 */
static rt_err_t icm20608_read(uint8_t reg, uint8_t *buf, rt_size_t len) {
    if (!i2c_bus || !buf) return -RT_ERROR;
    
    struct rt_i2c_msg msgs[2];
    msgs[0].addr = ICM20608_ADDR;
    msgs[0].flags = RT_I2C_WR;
    msgs[0].buf = &reg;
    msgs[0].len = 1;
    
    msgs[1].addr = ICM20608_ADDR;
    msgs[1].flags = RT_I2C_RD;
    msgs[1].buf = buf;
    msgs[1].len = len;
    
    return rt_i2c_transfer(i2c_bus, msgs, 2) == 2 ? RT_EOK : -RT_ERROR;
}

/**
 * @brief 传感器初始化函数
 * 配置ICM20608的工作模式、量程和中断
 * @return 成功返回RT_EOK，失败返回错误码
 */
static rt_err_t icm20608_init(void) {
    rt_err_t ret;
    uint8_t who_am_i;
    
    // 检查设备ID
    if (icm20608_read(ICM20608_WHO_AM_I, &who_am_i, 1) != RT_EOK) {
        uart_print("WHO_AM_I read failed\r\n");
        return -RT_ERROR;
    }
    
    if (who_am_i != 0xAF) {  // ICM-20608的WHO_AM_I值应为0xAF
        char msg[32];
        rt_snprintf(msg, sizeof(msg), "Invalid WHO_AM_I: 0x%02X\r\n", who_am_i);
        uart_print(msg);
        return -RT_ERROR;
    }
    
    // 唤醒设备，选择最佳时钟源
    if (icm20608_write(ICM20608_PWR_MGMT_1, 0x01) != RT_EOK) {
        uart_print("Power management config failed\r\n");
        return -RT_ERROR;
    }
    rt_thread_mdelay(100);
    
    // 配置加速度计和陀螺仪
    // 加速度计: ±16g, 1kHz采样率
    if (icm20608_write(ICM20608_ACCEL_CONFIG, 0x18) != RT_EOK) {
        uart_print("Accel config failed\r\n");
        return -RT_ERROR;
    }
    
    // 陀螺仪: ±2000dps, 1kHz采样率
    if (icm20608_write(ICM20608_GYRO_CONFIG, 0x18) != RT_EOK) {
        uart_print("Gyro config failed\r\n");
        return -RT_ERROR;
    }
    
    // 配置低通滤波器(带宽184Hz)
    if (icm20608_write(ICM20608_CONFIG, 0x01) != RT_EOK) {
        uart_print("Config failed\r\n");
        return -RT_ERROR;
    }
    
    // 配置中断
    // 中断引脚配置: 高电平有效, 开漏输出, 锁存模式
    if (icm20608_write(ICM20608_INT_PIN_CFG, 0x30) != RT_EOK) {
        uart_print("Interrupt pin config failed\r\n");
        return -RT_ERROR;
    }
    
    // 启用数据就绪中断
    if (icm20608_write(ICM20608_INT_ENABLE, 0x01) != RT_EOK) {
        uart_print("Interrupt enable failed\r\n");
        return -RT_ERROR;
    }
    
    // 配置中断引脚
    ret = rt_pin_attach_irq(ICM20608_INT_PIN, PIN_IRQ_MODE_RISING, 
                          icm20608_irq_handler, RT_NULL);
    if (ret != RT_EOK) {
        uart_print("Attach IRQ failed\r\n");
        return ret;
    }
    
    ret = rt_pin_irq_enable(ICM20608_INT_PIN, PIN_IRQ_ENABLE);
    if (ret != RT_EOK) {
        uart_print("Enable IRQ failed\r\n");
        return ret;
    }
    
    return RT_EOK;
}

/**
 * @brief 读取传感器数据函数
 * 获取加速度计和陀螺仪的原始数据
 * @param accel 存储加速度计数据的数组(X,Y,Z)
 * @param gyro 存储陀螺仪数据的数组(X,Y,Z)
 * @return 成功返回RT_EOK，失败返回错误码
 */
static rt_err_t icm20608_get_data(int16_t *accel, int16_t *gyro) {
    if (!accel || !gyro) return -RT_ERROR;
    
    uint8_t buf[14];
    
    // 一次性读取所有数据(加速度计XYZ + 温度 + 陀螺仪XYZ)
    if (icm20608_read(ICM20608_ACCEL_XOUT_H, buf, 14) != RT_EOK) {
        uart_print("Data read failed\r\n");
        return -RT_ERROR;
    }
    
    // 加速度计数据(16位有符号数)
    accel[0] = (int16_t)((buf[0] << 8) | buf[1]);  // X
    accel[1] = (int16_t)((buf[2] << 8) | buf[3]);  // Y
    accel[2] = (int16_t)((buf[4] << 8) | buf[5]);  // Z
    
    // 陀螺仪数据(16位有符号数)
    gyro[0] = (int16_t)((buf[8] << 8) | buf[9]);   // X
    gyro[1] = (int16_t)((buf[10] << 8) | buf[11]); // Y
    gyro[2] = (int16_t)((buf[12] << 8) | buf[13]); // Z
    
    return RT_EOK;
}

/**
 * @brief 传感器线程入口函数
 * 主循环中处理中断或轮询读取传感器数据
 * @param param 线程参数(未使用)
 */
static void icm20608_thread(void *param) {
    int16_t accel[3], gyro[3];
    char msg[128];
    
    while (1) {
        if (rt_event_recv(&icm20608_event, 0x01, 
                         RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                         rt_tick_from_millisecond(1000), RT_NULL) == RT_EOK) {
            // 中断触发读取
            if (icm20608_get_data(accel, gyro) == RT_EOK) {
                rt_snprintf(msg, sizeof(msg), 
                           "INT: Accel X=%d Y=%d Z=%d | Gyro X=%d Y=%d Z=%d\r\n", 
                           accel[0], accel[1], accel[2], 
                           gyro[0], gyro[1], gyro[2]);
                uart_print(msg);
            }
        } else {
            // 定时读取
            if (icm20608_get_data(accel, gyro) == RT_EOK) {
                rt_snprintf(msg, sizeof(msg), 
                           "Poll: Accel X=%d Y=%d Z=%d | Gyro X=%d Y=%d Z=%d\r\n",
                           accel[0], accel[1], accel[2], 
                           gyro[0], gyro[1], gyro[2]);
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
    uart_print("\r\nICM-20608-G Sensor Demo\r\n");
    
    // 初始化软件I2C引脚
    rt_pin_mode(11, PIN_MODE_OUTPUT_OD);  // SCL
    rt_pin_mode(10, PIN_MODE_OUTPUT_OD);  // SDA
    rt_pin_write(11, PIN_HIGH);
    rt_pin_write(10, PIN_HIGH);
    
    // 获取I2C总线
    i2c_bus = (struct rt_i2c_bus_device *)rt_device_find("i2c1");
    if (!i2c_bus) {
        uart_print("I2C Bus Init Failed!\r\n");
        return -1;
    }
    
    // 初始化事件和传感器
    if (rt_event_init(&icm20608_event, "icm20608", RT_IPC_FLAG_FIFO) != RT_EOK) {
        uart_print("Event init failed\r\n");
        return -1;
    }
    
    if (icm20608_init() != RT_EOK) {
        uart_print("Sensor Init Failed!\r\n");
        return -1;
    }
    uart_print("ICM-20608-G Ready\r\n");
    
    // 创建传感器线程
    rt_thread_t thread = rt_thread_create("icm20608", icm20608_thread, 
                                        NULL, 4096, 20, 10);
    if (thread) {
        rt_thread_startup(thread);
    } else {
        uart_print("Thread create failed\r\n");
        return -1;
    }
    
    return 0;
}