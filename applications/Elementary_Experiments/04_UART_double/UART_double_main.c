/*****************************************************************************************************
示例功能：通过 UART0 和 UART1 在单块开发板上实现双串口全双工通信
通信行为：
UART0 每隔 1 秒向上位机发送一次自定义数据
UART1 每隔 1.5 秒向上位机发送一次自定义数据
两个 UART 接口均可同时接收上位机下发的数据，并实时回传给上位机
硬件连接说明：
UART0 使用 USB 线连接，对应引脚为 TX(16)、RX(17)
UART1 需通过 USB 转 TTL 模块连接，对应引脚为 TX(5)、RX(8)
注意：UART1 的 RX 未使用芯片手册中标注的 LP_UART_RXD 引脚（引脚 4），具体可用引脚请参考实际电路设计
使用方式：
可同时打开两个串口调试助手，分别对应 UART0 和 UART1，实现双向数据收发测试
例程意义：许多项目需要同时使用2个串口，以连接LoRa、NB-IoT、传感器等外设或调试，本例程为同时使用2串口提供参考 
*****************************************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>
#include "drv_uart.h"
#include "esp_log.h"

#ifdef RT_USING_FINSH
#include <finsh.h>
#endif

#define BUF_SIZE 1024

static const char *TAG = "UART_APP";

// 为每个UART定义接收控制块
struct uart_rx_control {
    rt_device_t uart_dev;
    rt_sem_t rx_sem;        // 接收信号量
    char rx_buffer[BUF_SIZE];
    rt_size_t rx_length;
};

static struct uart_rx_control uart0_rx_ctrl, uart1_rx_crtl;

// 串口接收回调函数
static rt_err_t uart_rx_ind(rt_device_t dev, rt_size_t size)
{
    struct uart_rx_control *rx_ctrl = RT_NULL;
    
    if (dev == uart0_rx_ctrl.uart_dev) {
        rx_ctrl = &uart0_rx_ctrl;
    } else if (dev == uart1_rx_crtl.uart_dev) {
        rx_ctrl = &uart1_rx_crtl;
    } else {
        return RT_EOK;
    }
    
    if (rx_ctrl != RT_NULL) {
        while (1) {
            char ch;
            rt_size_t ret = rt_device_read(dev, 0, &ch, 1);
            if (ret != 1) {
                break;
            }
            
            if (ch == '\n' || ch == '\r') {
                if (rx_ctrl->rx_length > 0) {
                    rx_ctrl->rx_buffer[rx_ctrl->rx_length] = '\0';
                    
                    if (rx_ctrl->rx_sem != RT_NULL) {
                        rt_sem_release(rx_ctrl->rx_sem);
                    }
                    break;
                }
                continue;
            }
            
            if (rx_ctrl->rx_length < sizeof(rx_ctrl->rx_buffer) - 1) {
                rx_ctrl->rx_buffer[rx_ctrl->rx_length++] = ch;
            } else {
                rx_ctrl->rx_buffer[rx_ctrl->rx_length] = '\0';
                if (rx_ctrl->rx_sem != RT_NULL) {
                    rt_sem_release(rx_ctrl->rx_sem);
                }
                break;
            }
        }
    }
    
    return RT_EOK;
}

// 处理接收到的数据（UART1支持shell命令）
static void process_received_data(rt_device_t uart_dev, char *buffer, rt_size_t length)
{
    if (length > 0) {
        // UART1: 执行shell命令并回显结果
        if (uart_dev == uart1_rx_crtl.uart_dev) {
#ifdef RT_USING_FINSH
            buffer[length] = '\0';  // 确保字符串结尾
            
            // 先回显收到的命令
            char echo_prefix[] = "[UART1] Echo: ";
            rt_device_write(uart_dev, 0, echo_prefix, rt_strlen(echo_prefix));
            rt_device_write(uart_dev, 0, buffer, length);
            rt_device_write(uart_dev, 0, "\n", 1);
            
            // 执行msh命令
            extern int msh_exec(char *cmd, rt_size_t length);
            
            // 临时保存并切换控制台设备
            rt_device_t old_console = rt_console_get_device();
            rt_console_set_device(uart_dev->parent.name);
            
            // 执行命令
            msh_exec(buffer, length);
            
            // 恢复原控制台
            if (old_console != RT_NULL) {
                rt_console_set_device(old_console->parent.name);
            }
#else
            // 没有finsh支持，仅回显
            char echo_buffer[BUF_SIZE];
            int echo_len = rt_snprintf(echo_buffer, sizeof(echo_buffer), "[UART1] Echo: ");
            
            int data_pos = echo_len;
            for (rt_size_t i = 0; i < length && data_pos < sizeof(echo_buffer) - 2; i++) {
                if (buffer[i] != '\r' && buffer[i] != '\n') {
                    echo_buffer[data_pos++] = buffer[i];
                }
            }
            echo_buffer[data_pos++] = '\n';
            echo_buffer[data_pos] = '\0';
            
            rt_device_write(uart_dev, 0, echo_buffer, data_pos);
#endif
        }
        // UART0: 回显并执行shell命令
        else {
#ifdef RT_USING_FINSH
            buffer[length] = '\0';  // 确保字符串结尾
            
            // 先回显收到的命令
            char echo_prefix[] = "[UART0] Echo: ";
            rt_device_write(uart_dev, 0, echo_prefix, rt_strlen(echo_prefix));
            rt_device_write(uart_dev, 0, buffer, length);
            rt_device_write(uart_dev, 0, "\n", 1);
            
            // 执行msh命令
            extern int msh_exec(char *cmd, rt_size_t length);
            
            // 临时保存并切换控制台设备到UART0
            rt_device_t old_console = rt_console_get_device();
            rt_console_set_device(uart_dev->parent.name);
            
            // 执行命令
            msh_exec(buffer, length);
            
            // 恢复原控制台
            if (old_console != RT_NULL) {
                rt_console_set_device(old_console->parent.name);
            }
#else
            // 没有finsh支持，仅回显
            char echo_buffer[BUF_SIZE];
            int echo_len = rt_snprintf(echo_buffer, sizeof(echo_buffer), "Echo: ");
            
            int data_pos = echo_len;
            for (rt_size_t i = 0; i < length && data_pos < sizeof(echo_buffer) - 2; i++) {
                if (buffer[i] != '\r' && buffer[i] != '\n') {
                    echo_buffer[data_pos++] = buffer[i];
                }
            }
            echo_buffer[data_pos++] = '\n';
            echo_buffer[data_pos] = '\0';
            
            rt_device_write(uart_dev, 0, echo_buffer, data_pos);
#endif
        }
    }
}

// UART0任务
static void uart0_task(void *parameter)
{
    const char *message = "UART0: Hello | Count: %d\n";
    uint32_t count = 0;
    rt_tick_t last_send_time = 0;
    
    uart0_rx_ctrl.uart_dev = mcu_uart_get_rt_device(UART0_PORT);
    if (uart0_rx_ctrl.uart_dev == RT_NULL) {
        return;
    }
    
    uart0_rx_ctrl.rx_sem = rt_sem_create("uart0_rx_ctrl", 0, RT_IPC_FLAG_FIFO);
    if (uart0_rx_ctrl.rx_sem == RT_NULL) {
        return;
    }
    
    if (uart0_rx_ctrl.uart_dev->open_flag == 0) {
        if (rt_device_open(uart0_rx_ctrl.uart_dev, RT_DEVICE_FLAG_RDWR) != RT_EOK) {
            rt_sem_delete(uart0_rx_ctrl.rx_sem);
            return;
        }
    }
    
    /* 禁用中断以避免在设置回调前触发 */
    rt_device_control(uart0_rx_ctrl.uart_dev, RT_DEVICE_CTRL_CLR_INT, RT_NULL);
    
    /* 设置回调函数 */
    rt_device_set_rx_indicate(uart0_rx_ctrl.uart_dev, uart_rx_ind);
    
    /* 现在启用中断 */
    rt_device_control(uart0_rx_ctrl.uart_dev, RT_DEVICE_CTRL_SET_INT, RT_NULL);
    
    while (1) {
        rt_tick_t current_time = rt_tick_get();
        
        if (rt_sem_take(uart0_rx_ctrl.rx_sem, 100) == RT_EOK) {
            if (uart0_rx_ctrl.rx_length > 0) {
                process_received_data(uart0_rx_ctrl.uart_dev, uart0_rx_ctrl.rx_buffer, uart0_rx_ctrl.rx_length);
                uart0_rx_ctrl.rx_length = 0;
            }
        }
        
        if (current_time - last_send_time >= rt_tick_from_millisecond(2000)) {
            char tx_buffer[64];
            int len = rt_snprintf(tx_buffer, sizeof(tx_buffer), message, count++);
            
            if (len > 0) {
                rt_device_write(uart0_rx_ctrl.uart_dev, 0, tx_buffer, len);
            }
            
            last_send_time = current_time;
        }
        
        rt_thread_mdelay(10);
    }
}

// UART1任务
static void uart1_task(void *parameter)
{
    const char *message = "UART1: Hi The Second UART! | Count: %d\n";
    uint32_t count = 0;
    rt_tick_t last_send_time = 0;

    uart1_rx_crtl.uart_dev = mcu_uart_get_rt_device(UART1_PORT);
    if (uart1_rx_crtl.uart_dev == RT_NULL) {
        return;
    }
    
    uart1_rx_crtl.rx_sem = rt_sem_create("uart1_rx_crtl", 0, RT_IPC_FLAG_FIFO);
    if (uart1_rx_crtl.rx_sem == RT_NULL) {
        return;
    }
    
    if (uart1_rx_crtl.uart_dev->open_flag == 0) {
        if (rt_device_open(uart1_rx_crtl.uart_dev, RT_DEVICE_FLAG_RDWR) != RT_EOK) {
            rt_sem_delete(uart1_rx_crtl.rx_sem);
            return;
        }
    }
    
    /* 禁用中断以避免在设置回调前触发 */
    rt_device_control(uart1_rx_crtl.uart_dev, RT_DEVICE_CTRL_CLR_INT, RT_NULL);
    
    /* 设置回调函数 */
    rt_device_set_rx_indicate(uart1_rx_crtl.uart_dev, uart_rx_ind);
    
    /* 现在启用中断 */
    rt_device_control(uart1_rx_crtl.uart_dev, RT_DEVICE_CTRL_SET_INT, RT_NULL);
    
    while (1) {
        rt_tick_t current_time = rt_tick_get(); // 获取当前时间

        if (rt_sem_take(uart1_rx_crtl.rx_sem, 100) == RT_EOK) {
            if (uart1_rx_crtl.rx_length > 0) {
                process_received_data(uart1_rx_crtl.uart_dev, uart1_rx_crtl.rx_buffer, uart1_rx_crtl.rx_length);
                uart1_rx_crtl.rx_length = 0;
            }
        }

        if (current_time - last_send_time >= rt_tick_from_millisecond(3900)) {
            char tx_buffer[64];
            int len = rt_snprintf(tx_buffer, sizeof(tx_buffer), message, count++);
            
            if (len > 0) {
                rt_device_write(uart1_rx_crtl.uart_dev, 0, tx_buffer, len);
            }
            
            last_send_time = current_time;
        }
        
        rt_thread_mdelay(10);
    }
}

int main(void)
{  
    rt_thread_t thread0 = rt_thread_create("uart0_task", uart0_task, RT_NULL, 
                                          2048, 5, 20);
    if (thread0 != RT_NULL) {
        rt_thread_startup(thread0);
    }
    
    rt_thread_mdelay(100);
    
    rt_thread_t thread1 = rt_thread_create("uart1_task", uart1_task, RT_NULL, 
                                          4096, 5, 20);
    if (thread1 != RT_NULL) {
        rt_thread_startup(thread1);
    }
    
    return 0;
}