
#include <rtthread.h>
#include <rtdevice.h>
#include "drv_hw_i2c.h"
#include "driver/i2c.h"
#include "esp_err.h"
#include "drv_gpio.h"
#include "esp_log.h"
static const char *I2C_TAG = "i2c";

#ifdef RT_USING_I2C
struct esp32_i2c //
{
    i2c_port_t i2c_num;
    struct rt_i2c_bus_device bus;
    i2c_config_t *base; //
    char *device_name;
};

static struct esp32_i2c i2c0 = {0};

static rt_ssize_t _master_xfer(struct rt_i2c_bus_device *bus, struct rt_i2c_msg msgs[], rt_uint32_t num)
{
    i2c_cmd_handle_t cmd; // 定义命令链接
    rt_size_t ret = (0);
    rt_uint32_t index = 0;
    struct esp32_i2c *esp32_i2c = (struct esp32_i2c *)bus->priv;
    struct rt_i2c_msg *msg = RT_NULL;
    i2c_rw_t direction; // 写-0 读-1
    esp_err_t result = ESP_OK;
    RT_ASSERT(bus != RT_NULL);

    for (index = 0; index < num; index++)
    {
        msg = &msgs[index];
        direction = ((msg->flags & RT_I2C_RD) ? I2C_MASTER_READ : I2C_MASTER_WRITE);
        cmd = i2c_cmd_link_create();
        i2c_master_start(cmd);
        i2c_master_write_byte(cmd, msg->addr << 1 | direction, I2C_MASTER_ACK);
        if (direction == I2C_MASTER_WRITE)
        {
            // i2c_master_write(cmd, msg->buf, msg->len, I2C_MASTER_ACK);
            for (int i = 0; i < msg->len; i++)
            {
                i2c_master_write_byte(cmd, *(msg->buf + i), I2C_MASTER_ACK);
            }
            // if (msg->len != 1)
            // {
            //     i2c_master_write(cmd, msg->buf, msg->len - 1, I2C_MASTER_ACK);
            //     i2c_master_write_byte(cmd, msg->buf + msg->len - 1, I2C_MASTER_NACK);
            // }
            // else
            // {
            //     i2c_master_write_byte(cmd, msg->buf, I2C_MASTER_NACK);
            // }
        }
        else
        {
            if (msg->len != 1)
            {
                i2c_master_read(cmd, msg->buf, msg->len - 1, I2C_MASTER_ACK);
                i2c_master_read_byte(cmd, msg->buf + msg->len - 1, I2C_MASTER_NACK);
            }
            else
            {
                i2c_master_read_byte(cmd, msg->buf, I2C_MASTER_NACK);
            }
        }
        i2c_master_stop(cmd);
        ESP_ERROR_CHECK(i2c_master_cmd_begin(I2C_MASTER_NUM, cmd, 1000));
        i2c_cmd_link_delete(cmd);
    }

    if (result == ESP_OK)
    {
        ret = index;
    }

    return ret;
}

static rt_ssize_t _slave_xfer(struct rt_i2c_bus_device *bus, struct rt_i2c_msg msgs[], rt_uint32_t num)
{
    return -RT_ENOSYS;
}

static rt_err_t _i2c_bus_control(struct rt_i2c_bus_device *bus, int cmd, void *arg)
{
    return -RT_EINVAL;
}

static const struct rt_i2c_bus_device_ops i2c_ops =
    {
        _master_xfer,     //	主机模式的数据收发
        _slave_xfer,      //	从机模式的数据收发
        _i2c_bus_control, //	i2c总线的的操作参数等设置
};

int rt_hw_I2c_init(void)
{
    i2c0.device_name = "i2c0";
    i2c0.bus.ops = &i2c_ops;
    i2c0.i2c_num = I2C_MASTER_NUM;
    i2c_config_t conf = {
        .mode = I2C_MODE_MASTER, // 注册为主设备
        .sda_io_num = I2C_MASTER_SDA_IO,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_io_num = I2C_MASTER_SCL_IO,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 100000,
    };

    i2c_param_config(i2c0.i2c_num, &conf);
    i2c_driver_install(i2c0.i2c_num, conf.mode, 0, 0, 0);
    i2c0.bus.priv = (void *)&i2c0;
    rt_i2c_bus_device_register(&i2c0.bus, i2c0.device_name);
    return RT_EOK;
}
INIT_BOARD_EXPORT(rt_hw_I2c_init);

#endif /* RT_USING_I2C */