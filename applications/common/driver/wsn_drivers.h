/*****************************************************************************
 *  WSN 实验公共驱动接口总表
 *
 *  位置: applications/common/driver/  (2026-11-19 起 common 分为 driver/thread/config)
 *  用途: 本工程所有实验(实验一 ~ 实验七)统一从这里调用驱动。
 *        应用层只需 #include "wsn_drivers.h", 不必记住每个驱动各自的头文件名。
 *
 *  使用前提: applications/SConscript 对应实验分支的 CPPPATH 必须包含
 *            cwd + '/common/driver'  (本工程已配置好，见 SConscript 的 _COMMON_INC)。
 *            需要用到的 .c 也要写进该分支的 src, 例如:
 *                src = Split("""
 *                01_blink_LED/blink_main.c
 *                common/driver/drv_irtrans.c
 *                """)
 *
 *  设计约定(见 EXPERIMENT_NOTES.md):
 *    - 一个外设一个模块, 独立 .c/.h, 模块间互不 include、不共享全局状态
 *    - 配置用宏集中在各自头文件, 多数用 #ifndef 包住, 允许外部覆盖
 *    - 对外只暴露少量 API, 头文件不含底层实现细节(不出现 ESP-IDF / HAL 头)
 *    - 只用 RT-Thread 官方接口 rt_device_* / rt_pin_* / rt_adc_* / rt_pwm_* / rt_thread_*
 *
 *  硬件资源分配(改动引脚前先看这里, 别撞车):
 *    UART0  = GPIO16/17   FinSH 控制台, 不可占用
 *    UART1  = GPIO18/19   IR05T 红外模块, 9600-8N1
 *    PIR    = GPIO21      光敏 = GPIO5(ADC1_CH5)   舵机 = GPIO15
 *    DHT11  = GPIO2       继电器 = GPIO10           风扇 = GPIO20
 *    板载 RGB(WS2812B) = GPIO8   (实验四编程练习 (2) 状态指示; 接口在 drv_rgb.h,
 *                                已列入本汇总头, 但 MQTT 工程暂不使用/不编译 drv_rgb.c)
 *    (2026-11-09 用户确认定稿, 电路不再改动; 改引脚必须同步改本表)
 *    DHT11=2 与 SPI2 MISO 宏复用, 但 rt_pin_mode 会把 IO_MUX 切回 GPIO, 本实验不用 SPI 设备
 *    LEDC TIMER_0/CH_0 = BSP "pwm"(GPIO22, 固定)
 *    LEDC TIMER_1/CH_1 = "servo" 50Hz
 *    LEDC TIMER_2/CH_2 = "fan" 25kHz
 *    同一 LEDC 定时器的通道共享频率, 三者不可混用
 *
 *  本文件只做汇总, 不含任何实现; 各驱动的详细说明见各自 .h 头部的注释。
 *****************************************************************************/
#ifndef __WSN_DRIVERS_H__
#define __WSN_DRIVERS_H__

#include <rtthread.h>
#include <rtdevice.h>

/* ============================ 传感器 / 输入 ============================ */

/* HC-SR501 人体红外 (GPIO21, 双边沿中断 + 信号量) */
#include "drv_hcsr501.h"
/*  rt_err_t     hcsr501_init(void)
 *  int          hcsr501_get_level(void)              1=有人 0=无人
 *  rt_uint32_t  hcsr501_edge_count(void)
 *  rt_uint32_t  hcsr501_last_rise_ms(void)
 *  rt_uint32_t  hcsr501_last_fall_ms(void)
 *  rt_uint32_t  hcsr501_last_edge_ms(void)
 *  rt_err_t     hcsr501_wait_event(rt_int32_t ms)    ms<0 永久阻塞等事件
 */

/* 光敏电阻 GL5516 (GPIO5 / ADC1_CH5, 8 次平均换算 Lux) */
#include "drv_ldr.h"
/*  数据结构 ldr_data_t: raw / mv / r_ohm / lux / valid
 *  rt_err_t ldr_init(void)
 *  rt_err_t ldr_read(ldr_data_t *out)
 *  rt_err_t ldr_reconfigure(void)   重新下发 ADC 通道配置(WiFi 模式切换后调用)
 */

/* DHT11 温湿度 (GPIO2, 单总线; 读数最坏约 3s, 勿放高优先级线程) */
#include "drv_dht11.h"
/*  数据结构 dht11_data_t: temp / humi / raw[5] / valid
 *  rt_err_t dht11_init(void)
 *  rt_err_t dht11_read(dht11_data_t *out)
 */

/* ESP32-C6 片内温度传感器 (测结温, 非环境温度; 量程 -10~80℃ ±1℃) */
#include "drv_chip_temp.h"
/*  rt_err_t chip_temp_init(void)
 *  rt_err_t chip_temp_read(float *celsius)
 */

/* ============================ 执行器 / 输出 ============================ */

/* SG90 舵机 (GPIO15, 官方 PWM 设备 "servo", LEDC TIMER_1, 50Hz) */
#include "drv_servo.h"
/*  rt_err_t     servo_init(void)                     上电定位 90°
 *  rt_err_t     servo_set_angle(int angle)           0~180
 *  int          servo_get_angle(void)
 *  rt_uint32_t  servo_get_pulse(void)                当前脉宽 ns
 */

/* 5V 继电器 (GPIO10, 低电平吸合; RELAY_ACTIVE_LEVEL 可改, 需实测模块极性) */
#include "drv_relay.h"
/*  rt_err_t  relay_init(void)                       上电默认断开
 *  rt_err_t  relay_set(rt_bool_t on)
 *  rt_bool_t relay_get(void)
 */

/* 风扇 Fan-4020-PWM-5V (GPIO20, 官方 PWM 设备 "fan", LEDC TIMER_2, 25kHz) */
#include "drv_fan.h"
/*  rt_err_t    fan_init(void)                       接管引脚并输出 0%
 *  rt_err_t    fan_set_duty(rt_uint8_t percent)     0~100, 1~11 自动抬到 12
 *  rt_uint8_t  fan_get_duty(void)
 *  rt_err_t    fan_off(void)
 */

/* IR05T / YS-IR05F 红外编解码模块 (官方 serial 设备 "uart1", 9600-8N1) */
#include "drv_irtrans.h"
/*  rt_err_t irtrans_init(void)
 *  rt_err_t irtrans_send(const rt_uint8_t *frame, rt_size_t len)   变长透传
 *  rt_err_t irtrans_send_frame(const rt_uint8_t frame[236])         固定 236 字节
 *  注意: 驱动只写不读, 模块回的 F1/F8 收不到; sent OK 仅代表串口写出
 */

/* 板载 RGB LED (GPIO8, WS2812B; 接口已汇总, MQTT 工程暂不使用) */
#include "drv_rgb.h"
/*  rt_err_t rgb_init(void)
 *  void rgb_off(void)
 *  void rgb_show_client_count(int clients)
 *  void rgb_show_rssi(int rssi)
 */

/* ============================ 网络接口 ============================ */
/* 2026-11-21 阶段 4：本总表不再导出 WiFi 接口。
 *
 * 改造前的 wifi_if.h 是"实验四 WiFi 状态机"的薄包装，AP/STA/NEXT 三种模式
 * 共存于一份固件，任何调用方都会被动获得全部模式。现在网络能力拆成三个
 * 独立组件，接口在 common/iface/dev_net.h：
 *     net_sta   —— STA：关联 + DHCP + ARP（装配 net_port）
 *     net_ap    —— AP：热点 + 帧级 DHCP/ARP 服务器
 *     net_prov  —— 配网 HTTP 表单
 * 应用侧统一写 #include "dev.h"，用 net_init/net_open/net_status 操作 dev_sta 或 dev_ap。
 *
 * 为什么 dev_*.c 仍留在这个目录而不搬进组件：
 * 它们是实验二/实验三也在用的公共驱动（Sensor_main.c、exp3_core.c、exp3_cmd.c
 * 直接 include drv_*.h）。物理搬进 components/sensor_ldr/ 会让它们变成
 * "实验五专属"，反而制造新的跨实验依赖。组件包装驱动是正确的分层，
 * 不需要把两者合并到同一目录。
 */

/* ============================ 数据文件(非驱动) ============================ */
/* 格力空调 16 帧红外码表在 common/ac_codes.h(由 编码.txt + 2026-11-07 新录制冷帧生成)。
 * 内含 static 定义, 每个固件只应由一个 .c 包含; 测试台与实验三共用这份数据。 */

#endif /* __WSN_DRIVERS_H__ */
