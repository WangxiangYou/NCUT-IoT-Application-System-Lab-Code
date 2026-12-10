#include <rtthread.h>
#include <rtdevice.h>
#include "drv_spi.h"

#ifdef RT_USING_SPI
struct rt_spi_message rt_spi_prepareMSG(uint8_t cmd, uint8_t *tx_buffer, uint8_t *rx_buffer, int dc_line, int data_len)
{
    struct rt_spi_message message;
    struct msg *rt_msg = (struct msg *)rt_malloc(sizeof(struct msg)); // Allocate memory for rt_msg
    memset(&rt_msg->spi_trans, 0, sizeof(spi_transaction_t));
    rt_msg->spi_trans.cmd = cmd;
    rt_msg->spi_trans.tx_buffer = tx_buffer;
    rt_msg->spi_trans.rx_buffer = rx_buffer;
    rt_msg->spi_trans.length = data_len * 8;
    rt_msg->dc_line = dc_line;
    message.send_buf = (void *)rt_msg;
    message.length = data_len * 8;
    return message;
}

struct esp32_spi {
    const char *bus_name;
    struct rt_spi_bus *spi_bus;
    spi_host_device_t host_id;
    spi_bus_config_t *bus_config;
    spi_device_handle_t spi_handle;
};

#ifdef BSP_USING_SPI2
#define LOG_TAG     "drv.spi"
#include <rtdbg.h>

/* SPI2总线配置 */
static struct rt_spi_bus spi_bus2;
static spi_bus_config_t buscfg;

/* 添加设备结构体扩展 */
struct esp32_spi_device {
    struct rt_spi_device parent;
    spi_device_handle_t spi_handle;  // 每个设备有自己的句柄
};

static struct esp32_spi spi_bus_obj = {
    .bus_name = "spi2",
    .spi_bus = &spi_bus2,
    .host_id = RT_BSP_SPI_BUS,
    .bus_config = &buscfg,
    .spi_handle = NULL,  // 总线不需要句柄
};

/* RT-Thread SPI操作函数 */
static rt_err_t spi_configure(struct rt_spi_device* device, 
                            struct rt_spi_configuration* cfg);
static rt_ssize_t spixfer(struct rt_spi_device* device, 
                        struct rt_spi_message* message);

static struct rt_spi_ops esp32_spi_ops = {
    .configure = spi_configure,
    .xfer = spixfer,
};

static rt_err_t spi_configure(struct rt_spi_device* device,
                            struct rt_spi_configuration* cfg)
{
    struct esp32_spi_device* esp_dev = (struct esp32_spi_device*)device;
    rt_base_t cs_pin = (rt_base_t)device->cs_pin;
    
    spi_device_interface_config_t devcfg = {
        .mode = 0,
        .clock_speed_hz = 10 * 1000 * 1000,
        .spics_io_num = cs_pin,
        .queue_size = 10,
    };

    // 时钟配置
    if (cfg->max_hz >= 80 * 1000 * 1000) {
        devcfg.clock_speed_hz = 80 * 1000 * 1000;
    } else if (cfg->max_hz >= 40 * 1000 * 1000) {
        devcfg.clock_speed_hz = 40 * 1000 * 1000;
    } else {
        devcfg.clock_speed_hz = cfg->max_hz;
    }

    // SPI模式
    switch (cfg->mode & RT_SPI_MODE_MASK) {
    case RT_SPI_MODE_0: devcfg.mode = 0; break;
    case RT_SPI_MODE_1: devcfg.mode = 1; break;
    case RT_SPI_MODE_2: devcfg.mode = 2; break;
    case RT_SPI_MODE_3: devcfg.mode = 3; break;
    }

    // 初始化总线（仅首次调用）
    static bool bus_initialized = false;
    if (!bus_initialized) {
        buscfg = (spi_bus_config_t){
            .mosi_io_num = RT_BSP_SPI_MOSI,
            .miso_io_num = RT_BSP_SPI_MISO,
            .sclk_io_num = RT_BSP_SPI_CLK,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
            .max_transfer_sz = 240 * 80 * sizeof(uint16_t),
        };
        ESP_ERROR_CHECK(spi_bus_initialize(spi_bus_obj.host_id, &buscfg, 
                                         SPI_DMA_CH_AUTO));
        bus_initialized = true;
    }

    // 为每个设备创建专属句柄
    if (esp_dev->spi_handle == NULL) {
        ESP_ERROR_CHECK(spi_bus_add_device(spi_bus_obj.host_id, &devcfg, 
                                         &esp_dev->spi_handle));
    }
    
    return RT_EOK;
}

static rt_ssize_t spixfer(struct rt_spi_device* device,
                        struct rt_spi_message* message)
{
    struct esp32_spi_device* esp_dev = (struct esp32_spi_device*)device;
    spi_transaction_t trans = {
        .tx_buffer = message->send_buf,
        .rx_buffer = message->recv_buf,
        .length = message->length * 8,
    };

    // 使用设备专属句柄
    spi_device_acquire_bus(esp_dev->spi_handle, portMAX_DELAY);
    esp_err_t ret = spi_device_polling_transmit(esp_dev->spi_handle, &trans);
    spi_device_release_bus(esp_dev->spi_handle);
    
    return (ret == ESP_OK) ? message->length : 0;
}

/* 设备挂载函数 */
rt_err_t rt_hw_spi_device_attach(const char *bus_name,
                               const char *device_name,
                               rt_base_t cs_pin)
{
    struct esp32_spi_device *spi_device;
    
    /* 创建设备 */
    spi_device = rt_malloc(sizeof(struct esp32_spi_device));
    RT_ASSERT(spi_device != RT_NULL);
    
    /* 初始化设备结构体 */
    rt_memset(spi_device, 0, sizeof(struct esp32_spi_device));
    spi_device->parent.cs_pin = cs_pin;
    spi_device->spi_handle = NULL;  // 初始化句柄
    
    /* 关联设备到总线 */
    return rt_spi_bus_attach_device(&spi_device->parent, device_name, bus_name, 
                                   RT_NULL);
}

/* SPI总线初始化 */
int rt_hw_spi_init(void)
{
    rt_spi_bus_register(spi_bus_obj.spi_bus, spi_bus_obj.bus_name, 
                      &esp32_spi_ops);
    LOG_D("SPI2 bus initialized");
    return RT_EOK;
}
INIT_BOARD_EXPORT(rt_hw_spi_init);
#endif /* BSP_USING_SPI2 */
#endif /* RT_USING_SPI */