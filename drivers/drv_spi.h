#include "rtdevice.h"
#include "rtthread.h"
#include "string.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "soc/spi_periph.h"
#include "periph_ctrl.h"
#include "esp_private/spi_common_internal.h"
#ifdef RT_USING_SPI

#if (configUSE_16_BIT_TICKS == 1)
typedef uint16_t TickType_t;
#define portMAX_DELAY (TickType_t)  0xffff
#else
typedef uint32_t TickType_t;
#define portMAX_DELAY (TickType_t)  0xffffffffUL
#endif

struct msg{
    uint8_t *CommandByte;
    spi_transaction_t spi_trans;
    int dc_line;
};

rt_err_t rt_hw_spi_device_attach(const char *bus_name, const char *device_name, rt_base_t cs_pin);
struct rt_spi_message rt_spi_prepareMSG(uint8_t cmd, uint8_t *tx_buffer, uint8_t *rx_buffer, int dc_line, int data_len);

#endif