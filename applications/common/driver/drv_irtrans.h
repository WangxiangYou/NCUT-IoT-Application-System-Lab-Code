/*****************************************************************************
 *  YS-IR05F 红外编解码模块驱动 —— 头文件
 *
 *  实现文件: drv_irtrans.c
 *
 *  模块特性(来自零知实验室 YS-IR05F 资料): 自带红外发射管 + 接收头,
 *  自行完成 38kHz 调制/解调; 串口 9600-8N1 通信。主控只需把"录好的
 *  236 字节原始码"整帧写给模块, 模块还原波形并发射, 主控不再负责载波与位时序。
 *
 *  === 为什么驱动只做字节流透传, 不解析协议 ===
 *  红外码与空调品牌/型号强相关, 且资料里数据包长度描述不自洽
 *  (整帧 236 字节 vs FD FD 30 03 + 228 数据 + DF DF)。把帧内容交给上层,
 *  驱动只保证"原样送达", 换空调、换模块、换码表都不用改驱动。
 *
 *  录码在开发阶段用 USB-TTL + 串口助手完成(KEY 进学习模式, 遥控器对准
 *  接收头按键, 记录回传的 236 字节), 固化成 C 数组后由上层调用 send()。
 *
 *  本头文件只声明对外 API 与引脚/参数, 不含任何底层实现细节。
 *****************************************************************************/
#ifndef __DRV_IRTRANS_H__
#define __DRV_IRTRANS_H__

#include <rtthread.h>

/* ---------------- 设备与参数配置 ---------------- */
/* 使用 RT-Thread 官方 serial 设备 "uart1"(uart0 已被 FinSH 控制台占用)。
   引脚与串口实例由 rtconfig.h 的 RT_BSP_UART1_TX_PIN / RX_PIN 决定,
   本驱动不碰硬件寄存器, 故头文件不再暴露 GPIO 号。 */
#define IRTRANS_DEV_NAME      "uart1"
#ifndef IRTRANS_BAUDRATE
#define IRTRANS_BAUDRATE      9600    /* 模块固定 9600-8N1 */
#endif
#ifndef IRTRANS_FRAME_LEN
#define IRTRANS_FRAME_LEN     236     /* 模块要求的整帧长度 */
#endif

/* ---------------- 对外接口 ---------------- */
rt_err_t irtrans_init(void);                                      /* 配置并使能 UART1 */
rt_err_t irtrans_send(const rt_uint8_t *frame, rt_size_t len);    /* 原样下发一帧 */
rt_err_t irtrans_send_frame(const rt_uint8_t frame[IRTRANS_FRAME_LEN]); /* 便捷: 固定 236 字节 */

#endif /* __DRV_IRTRANS_H__ */
