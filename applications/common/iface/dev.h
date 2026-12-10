/*****************************************************************************
 *  设备类型接口 —— 总入口
 *
 *  一、这一层存在的理由
 *  改造前每个外设对外都是一套散装函数：ldr_read() / dht11_read() /
 *  hcsr501_get_level() / rgb_show_client_count()。调用方必须知道
 *  "我用的是哪个具体器件"，因此每换一个器件就要改调用方；缺一个器件就得
 *  塞一个空实现骗过链接。设备类型接口把"是什么器件"关在实现里，对外只留
 *  "这是一类设备，能做什么"。
 *
 *  二、两族接口的分界（全工程唯一的分类方式）
 *  - 设备类型接口（本文件及其子头）：回答"有什么东西、能干什么"。
 *    禁止出现线程、IPC、调度、延时、msh 命令。
 *  - 运行接口（run.h）：回答"东西怎么跑"。
 *    禁止出现任何具体外设、引脚、ADC、PWM。
 *  违反这条分界的代码一律视为分层错误，不是风格问题。
 *
 *  三、设备怎么被调用
 *  具体实现只提供一个只读实例：extern const dev_t dev_xxx;
 *  app 通过它选择设备，再走本文件的统一入口：
 *      sensor_sample_t s;
 *      sensor_read(&dev_dht11, &s);
 *  ops 表放在 .rodata，不占静态 RAM；不做运行时注册表（DRAM 只剩 5 KB 级，
 *  且装配清单本身就在编译期决定，运行时查找没有收益）。
 *
 *  四、本头文件不含任何芯片私有类型
 *  ESP-IDF / HAL / LL 类型禁止出现在这里，破例只允许留在组件的 .c 内。
 *****************************************************************************/
#ifndef __DEV_H__
#define __DEV_H__

#include <rtthread.h>

/* 所有设备的公共基类型。
 * name 只用于日志与诊断，业务逻辑禁止按名字分支——那等于换了个地方写 if 器件。
 *
 * 名字用 dev_handle_t 而不是 dev_t：POSIX 兼容层的 sys/types.h 已经占用了
 * dev_t（设备号），同名会直接编译失败。这一条是实测撞出来的，不是预防性命名。 */
typedef struct dev dev_handle_t;

struct dev
{
    const char *name;
    const void *ops;    /* 指向该类设备的 ops 表，位于 .rodata */
    void       *priv;   /* 实例私有数据，无则 RT_NULL */
};

/* 统一的设备有效性检查，供各组件实现内部复用。
 * 只判断"实例与 ops 是否就位"，不判断设备是否已初始化——后者由各组件自己管，
 * 因为不同设备的初始化前提不同（ADC 要 enable、PWM 要 open 设备）。
 *
 * 必须定义在下面 include 子头之前：子头里的 static inline 入口函数都要用它，
 * C 不允许先使用后声明（实测会报 implicit declaration 并连带整串编译失败）。 */
static inline rt_bool_t dev_valid(const dev_handle_t *d)
{
    return (d != RT_NULL && d->ops != RT_NULL) ? RT_TRUE : RT_FALSE;
}

/* 四类设备接口。顺序无依赖，各自只依赖上面的 dev_handle_t 与 dev_valid。 */
#include "dev_sensor.h"
#include "dev_actuator.h"
#include "dev_net.h"
#include "dev_indicator.h"

#endif /* __DEV_H__ */
