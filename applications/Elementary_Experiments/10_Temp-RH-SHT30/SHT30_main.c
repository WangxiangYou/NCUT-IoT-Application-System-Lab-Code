/***********************************************************************
 * 这个例子是通过I2C接口读取SHT30温湿度传感器的数据
 * 效果：每2秒读取一次温湿度数据并通过串口输出
 * 包含CRC校验和数据转换功能
 * 使用RT-Thread操作系统和软件I2C驱动
************************************************************************/

#include <rtthread.h>
#include <rtdevice.h>

#define SHT30_I2C_BUS_NAME "i2c1"  // 使用软件I2C1
#define SHT30_ADDR 0x44            // ADDR接地时为0x44
#define SHT30_CMD_MEASURE_HIGH 0x2C06  // 高精度测量命令

static rt_device_t uart_dev;       // 串口设备句柄
struct rt_i2c_bus_device *i2c_bus; // I2C总线设备指针

/**
 * @brief 串口初始化函数
 * 查找并打开默认串口设备
 * @return 成功返回RT_EOK，失败返回错误码
 */
static int uart_init(void) {
    uart_dev = rt_device_find("uart");
    if (uart_dev == RT_NULL) {
        return -RT_ERROR;
    }
    if (rt_device_open(uart_dev, RT_DEVICE_FLAG_STREAM) != RT_EOK) {
        return -RT_ERROR;
    }
    return RT_EOK;
}

/**
 * @brief 串口发送数据函数
 * 通过串口发送字符串数据
 * @param str 要发送的字符串
 */
static void uart_send(const char *str) {
    rt_device_write(uart_dev, 0, str, rt_strlen(str));
}

/**
 * @brief CRC8校验函数
 * 用于校验SHT30传感器返回的数据
 * @param data 要校验的数据指针
 * @param len 数据长度
 * @return 计算得到的CRC8校验值
 */
static rt_uint8_t sht30_crc8(rt_uint8_t *data, rt_uint32_t len) {
    rt_uint8_t crc = 0xFF;
    for (rt_uint32_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (rt_uint8_t bit = 8; bit > 0; bit--) {
            crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : (crc << 1);
        }
    }
    return crc;
}

/**
 * @brief 读取SHT30传感器数据
 * 通过I2C接口读取温湿度原始数据并进行CRC校验
 * @param temp 存储温度原始数据的指针
 * @param humi 存储湿度原始数据的指针
 * @return 成功返回RT_EOK，失败返回错误码
 */
int sht30_read_data(rt_uint16_t *temp, rt_uint16_t *humi) {
    rt_uint8_t cmd[2] = {0x2C, 0x06};  // 高精度测量命令
    rt_uint8_t buf[6];                 // 存储读取的数据(6字节)
    struct rt_i2c_msg msgs[2];         // I2C消息结构体数组
    char err_msg[64];                  // 错误信息缓冲区
    int result;                        // 操作结果

    // 发送命令
    msgs[0].addr = SHT30_ADDR;
    msgs[0].flags = RT_I2C_WR;
    msgs[0].buf = cmd;
    msgs[0].len = 2;
    
    result = rt_i2c_transfer(i2c_bus, &msgs[0], 1);
    if (result != 1) {
        rt_snprintf(err_msg, sizeof(err_msg), "[SHT30] Failed to send command, result=%d\r\n", result);
        uart_send(err_msg);
        return -RT_ERROR;
    }

    // 等待测量完成（至少15ms）
    rt_thread_mdelay(20);

    // 读取数据（6字节：温度+CRC+湿度+CRC）
    msgs[1].addr = SHT30_ADDR;
    msgs[1].flags = RT_I2C_RD;
    msgs[1].buf = buf;
    msgs[1].len = 6;

    result = rt_i2c_transfer(i2c_bus, &msgs[1], 1);
    if (result != 1) {
        rt_snprintf(err_msg, sizeof(err_msg), "[SHT30] Failed to read data, result=%d\r\n", result);
        uart_send(err_msg);
        return -RT_ERROR;
    }

    // 打印原始数据用于调试
    rt_snprintf(err_msg, sizeof(err_msg), "[SHT30] Raw data: %02X %02X %02X %02X %02X %02X\r\n", 
                buf[0], buf[1], buf[2], buf[3], buf[4], buf[5]);
    uart_send(err_msg);

    // CRC校验
    if (sht30_crc8(&buf[0], 2) != buf[2]) {
        rt_snprintf(err_msg, sizeof(err_msg), "[SHT30] Temp CRC check failed (%02X vs %02X)\r\n", 
                   sht30_crc8(&buf[0], 2), buf[2]);
        uart_send(err_msg);
        return -RT_ERROR;
    }
    if (sht30_crc8(&buf[3], 2) != buf[5]) {
        rt_snprintf(err_msg, sizeof(err_msg), "[SHT30] Humi CRC check failed (%02X vs %02X)\r\n", 
                   sht30_crc8(&buf[3], 2), buf[5]);
        uart_send(err_msg);
        return -RT_ERROR;
    }

    // 解析数据
    *temp = (buf[0] << 8) | buf[1];
    *humi = (buf[3] << 8) | buf[4];
    return RT_EOK;
}

/**
 * @brief SHT30线程入口函数
 * 主循环中每2秒读取一次温湿度数据并通过串口输出
 * @param param 线程参数(未使用)
 */
static void sht30_thread_entry(void *param) {
    rt_uint16_t temp, humi;  // 存储原始温湿度数据
    char msg[64];             // 串口输出缓冲区

    while (1) {
        if (sht30_read_data(&temp, &humi) == RT_EOK) {
            // 使用整数运算避免浮点数
            int temp_i = (int)temp * 175 / 65535 - 45;
            int temp_f = ((int)temp * 175 % 65535) * 100 / 65535;
            int humi_i = (int)humi * 100 / 65535;
            int humi_f = ((int)humi * 100 % 65535) * 100 / 65535;
            
            rt_snprintf(msg, sizeof(msg), "Temp: %d.%02d C, Humi: %d.%02d%%\r\n", 
                       temp_i, abs(temp_f), humi_i, abs(humi_f));
            uart_send(msg);
        } else {
            uart_send("[SHT30] Read error, retrying...\r\n");
        }
        rt_thread_mdelay(2000);
    }
}

/**
 * @brief 主函数
 * 初始化串口和I2C设备，创建并启动SHT30线程
 * @return 成功返回0，失败返回-1
 */
int main(void) {
    // 初始化串口
    if (uart_init() != RT_EOK) {
        return -1;
    }
    uart_send("\r\nSHT30 Sensor Application Start...\r\n");

    // 初始化I2C引脚
    rt_pin_mode(11, PIN_MODE_OUTPUT_OD);
    rt_pin_mode(10, PIN_MODE_OUTPUT_OD);
    rt_pin_write(11, PIN_HIGH);
    rt_pin_write(10, PIN_HIGH);

    // 查找I2C设备
    i2c_bus = (struct rt_i2c_bus_device *)rt_device_find(SHT30_I2C_BUS_NAME);
    if (i2c_bus == RT_NULL) {
        uart_send("ERROR: I2C device not found!\r\n");
        return -1;
    }
    uart_send("I2C device initialized successfully\r\n");

    // 启动SHT30线程
    rt_thread_t thread = rt_thread_create("sht30", sht30_thread_entry, RT_NULL, 2048, 20, 10);
    if (thread) {
        rt_thread_startup(thread);
        uart_send("SHT30 thread started\r\n");
    } else {
        uart_send("ERROR: SHT30 thread create failed!\r\n");
        return -1;
    }

    return 0;
}