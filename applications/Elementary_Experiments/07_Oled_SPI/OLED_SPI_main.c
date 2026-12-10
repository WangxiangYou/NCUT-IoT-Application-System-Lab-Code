/***********************************************************************
 *  这是OLED 屏幕的测试例程，SPI方式驱动
 * SPI 引脚定义在rtconfig.h中
 * SPI_MOSI ------ IO.7   IO.21(TDY_C6)
 * SPI_MISO ------ IO.2   IO.19(TDY_C6) 未使用
 * SPI_CLK ------- IO.6   IO.20(TDY_C6)
 * SPI_CS -------- IO.3   IO.15(TDY_C6) 
 * SPI_DC -------- IO.11  IO.23(TDY_C6)
 * SPI_RES ------- IO.10  IO.22(TDY_C6)
 * 
 * OLED 1306驱动  应用相关事项
 * 寻址方式一：页寻址---128*64像素，每8行为1页，共8页，编号为0--7
 *                  扫描方式为从0页0列到127列，然后手动+1页
 *     默认是页寻址模式
 * 寻址方式二：水平寻址---128*64像素，每8行为1页，共8页，编号为0--7
 *                  也是从0页开始一页一页扫描，没扫完1页，页地址自动+1
 * 寻址方式三：垂直寻址---128*64像素，
 *                  逐列扫描，每扫完1列，列地址自动+1
 * 每一行的像素称为一个COM，共64个COM，COM0---COM63
 * 每一列的像素称为一个SEG，共128个SEG，SEG0---SEG127
************************************************************************/
#include "OLED_SPI_main.h"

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

char Oled_text_1[] = "ESP32-C6:";
char Oled_text_2[] = "RT-Thread!";


static char ssd1306_thread_stack[1024 * 10];
static struct rt_thread ssd1306_thread_pid;

void ssd1306_thread(void *param)
{
   while(1)
   {
        /***** 测试1：显示小字体 **********/
        rt_ssd1306_clear_screen();
        rt_thread_mdelay(3);
        rt_ssd1306_display_text(1, Oled_text_1, strlen(Oled_text_1));
        rt_ssd1306_display_text(3, Oled_text_2, strlen(Oled_text_2));
        rt_thread_mdelay(3000);
        
        /***** 测试2：显示8x16字体 **********/
        rt_ssd1306_clear_screen();
        rt_ssd1306_display_title_8x16(RTT_16_8_font, 18);   
        rt_thread_mdelay(2000);

        /***** 测试3：显示16x16汉字 **********/
        rt_ssd1306_clear_screen();
        rt_ssd1306_display_title_16x16(1, IOT_16_16_font, 6);    
        rt_thread_mdelay(2000);

        /***** 测试4：显示16x16汉字 **********/
        rt_ssd1306_clear_screen();
        rt_ssd1306_display_title_32x16(0, 0, RTT_32_16_font, 30);    
        rt_thread_mdelay(3000);

        /***** 测试5：显示图片 RTT的logo **********/
        rt_ssd1306_clear_screen();
        for (uint8_t i = 0; i < 8; i++)
        {
            rt_ssd1306_display_image(i, 0, &TDYC6_BMP_128_64[i*128], 128);
        }
        rt_thread_mdelay(90000);
   }
    
}

void main(void)
{
    get_device();
     /* 将OLED显示屏挂载到SPI总线上，并找到设备*/

    rt_Oled_SPI_init(); //  初始化OLED显示屏

        rt_thread_t oled_thread = rt_thread_create("oled", ssd1306_thread, NULL, 4096, 10, 5);
    if (oled_thread) {
        rt_thread_startup(oled_thread);
    } else {
        printf("Failed to create OLED thread");
    }
    //rt_thread_init(&ssd1306_thread_pid, "ssd1306_thread", ssd1306_thread, RT_NULL,ssd1306_thread_stack, sizeof(ssd1306_thread_stack), THREAD_PRIORITY - 1, THREAD_TIMESLICE * 9);
    // 初始化线程，这种方式更稳定，重启现象较少
   // rt_thread_startup(&ssd1306_thread_pid); //启动线程
    
}
