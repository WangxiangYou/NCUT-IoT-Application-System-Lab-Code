/*****************************************************************************
 * 实验三 · 演示版配置（纯 IPC 演示，2026-11-09 重构）
 *
 * 设计目标：用最少的 5 条用户线程，让五种 IPC 每一种都有不可替代的理由。
 * 详见同目录 演示方案.md。
 *
 * 五种 IPC 的归属：
 *   信号量   PIR 中断 -> pir_evt           （中断不能打印，只能唤醒）
 *   事件集   pir_evt / env_smp -> display  （只做叫醒，按位或）
 *   消息队列 同上 -> display                （送数据本体，排队不丢）
 *   邮箱     tshell -> ctrl                （4 字节命令字，零拷贝）
 *   互斥量   快照多写单读 / 红外独占 UART1
 *****************************************************************************/
#ifndef __EXP3_CFG_H__
#define __EXP3_CFG_H__

#include <rtthread.h>
#include <rtdevice.h>

/* ---------------- 周期与阈值 ---------------- */
#ifndef EXP3_LDR_PERIOD_MS
#define EXP3_LDR_PERIOD_MS      200u    /* relay_evt 光敏采样周期 */
#endif
#ifndef EXP3_ENV_PERIOD_MS
#define EXP3_ENV_PERIOD_MS      5000u   /* env_smp DHT11 + 结温采样周期 */
#endif
#ifndef EXP3_REPORT_PERIOD_MS
#define EXP3_REPORT_PERIOD_MS   1000u   /* display 日志刷新周期 */
#endif
#ifndef EXP3_RELAY_ON_LUX
#define EXP3_RELAY_ON_LUX       35u     /* 低于此值吸合 */
#endif
#ifndef EXP3_RELAY_OFF_LUX
#define EXP3_RELAY_OFF_LUX      50u     /* 高于此值断开（滞回 15，防抖） */
#endif
#ifndef EXP3_PIR_SLICE_MS
#define EXP3_PIR_SLICE_MS       1000u   /* PIR 等待切片，仅用于统计唤醒次数 */
#endif
#ifndef EXP3_MQ_DEPTH
#define EXP3_MQ_DEPTH           8u      /* 16 B x 8 = 192 B */
#endif
#ifndef EXP3_MB_DEPTH
#define EXP3_MB_DEPTH           8u      /* 4 B x 8 */
#endif
#ifndef EXP3_RELAY_BOOT_TEST
#define EXP3_RELAY_BOOT_TEST    1       /* 上电自检翻转 3 次，验证继电器接线与极性；不想听就改 0 */
#endif

/* ---------------- 线程优先级与栈 ---------------- */
#define PRIO_PIR        8
#define PRIO_CTRL       12
#define PRIO_RELAY      20
#define PRIO_ENV        22
#define PRIO_DISPLAY    25

#define STACK_PIR       1024
#define STACK_CTRL      1024    /* 2026-11-18 瘦身：实测峰值 328 B */
#define STACK_RELAY     1024    /* 2026-11-18 瘦身：实测峰值 348 B，含 ldr_read() 的 powf */
#define STACK_ENV       1536    /* 2026-11-18 瘦身：实测峰值 1085 B */
#define STACK_DISPLAY   1024    /* 2026-11-18 瘦身：实测峰值 399 B */

/* ---------------- 事件集位（只作通知，不塞数据） ---------------- */
#define EVT_PIR         (1u << 0)
#define EVT_ENV         (1u << 1)
/* 2026-11-20：WiFi 模式已切换完成，通知 relay_evt 重新下发 ADC 通道配置。
 * WiFi 的 STA<->AP 切换会触发 PHY 校准并可能扰动共用 ADC1 的模拟前端，
 * 现场现象是切模式后光敏 raw 从 ~0x0E80 跳到满量程并保持。
 * 由 wifi_app 在 mode_start() 完成后置位；relay_evt 收到后调 ldr_reconfigure()。 */
#define EVT_WIFI_MODE   (1u << 2)

/* ---------------- 消息队列：16 B 定长 ---------------- */
#define MSG_SRC_PIR     1u
#define MSG_SRC_ENV     2u

typedef struct
{
    rt_uint8_t  src;        /* MSG_SRC_PIR / MSG_SRC_ENV */
    rt_uint8_t  level;      /* PIR 当前电平；ENV 保留 */
    rt_int16_t  temp_x10;   /* 环境温度 x10 */
    rt_uint8_t  humi;       /* 相对湿度 */
    rt_uint8_t  rsv;
    rt_uint32_t edges;      /* PIR 累计边沿数；ENV 保留 */
    rt_tick_t   tick;       /* 生产时刻，用于时延统计 */
} exp3_msg_t;               /* 16 B（含 2 B padding） */

/* ---------------- 共享快照（多写单读，互斥量保护） ---------------- */
typedef struct
{
    /* 传感器 */
    rt_uint32_t lux;
    rt_int16_t  temp_x10;
    rt_uint8_t  humi;
    rt_int16_t  chip_x10;
    rt_uint32_t pir_edges;
    rt_uint8_t  pir_level;

    /* 执行器 */
    rt_bool_t   relay_on;
    rt_uint8_t  servo_angle;
    rt_uint8_t  fan_duty;

    /* 统计 */
    rt_uint32_t wake_pir, wake_ctrl, wake_relay, wake_env, wake_display;//
    rt_uint32_t mq_batch_max;   /* 单轮排空最大条数 */
    rt_uint32_t mb_batch_max;   /* 单轮排空最大封数 */
    rt_uint32_t lat_min, lat_max, lat_sum, lat_cnt;
    rt_uint32_t pir_msg_cnt, env_msg_cnt;
    rt_uint32_t cmd_cnt, ac_cnt;
    rt_uint32_t evt_bits;
} exp3_state_t;

/* ---------------- msh 命令字：高 8 位类型，低 24 位参数 ---------------- */
#define CMD_SERVO       1u
#define CMD_FAN         2u
#define CMD_IR          3u
#define CMD_RELAY_TEST  4u
#define CMD_PACK(c, v)  (((rt_ubase_t)(c) << 24) | ((rt_ubase_t)(v) & 0xFFFFFFu))
#define CMD_TYPE(w)     ((rt_uint8_t)((w) >> 24))
#define CMD_VAL(w)      ((rt_uint32_t)((w) & 0xFFFFFFu))

/* ---------------- 码表帧索引（与 common/ac_codes.h 帧表顺序一致） ---------------- */
#define AC_IDX_ON       0
#define AC_IDX_OFF      1
#define AC_IDX_DRY      13
#define AC_IDX_COOL     15

/* ac_codes.h 含 static 定义，只在 exp3_cmd.c 里包含一次 */
const rt_uint8_t *exp3_cmd_frame(int idx);
const char       *exp3_cmd_alias(int idx);

/* ---------------- 全局对象（定义在 exp3_main.c） ---------------- */
extern struct rt_event        s_evt;
extern struct rt_messagequeue s_mq;
extern struct rt_mailbox      s_mb;
extern struct rt_mutex        s_state_mtx;
extern struct rt_mutex        s_ir_mtx;
extern struct rt_mutex        s_print_mtx;
extern exp3_state_t           g_state;
extern rt_uint32_t            g_report_period_ms;
extern volatile rt_bool_t     g_relay_test;   /* relay test 期间暂停自动控制 */

/* WiFi 模式切换通知钩子：wifi_app.c 声明为弱空实现，exp3_core.c 提供强实现
 * （发 EVT_WIFI_MODE 给 relay_evt 触发 ADC 重配）。不含 exp3_core 的固件
 * （如 MQTT）自动走弱实现，无未定义符号。 */
void wifi_mode_changed_notify(void);

/* 应用侧统一打印：多线程 rt_kprintf 会交错，全部经同一把锁串行化。
 * 只能在线程上下文使用，且必须在 ipc_init() 初始化 s_print_mtx 之后调用。 */
#define EXP3_PRINT(...) do {                                  \
    rt_mutex_take(&s_print_mtx, RT_WAITING_FOREVER);          \
    rt_kprintf(__VA_ARGS__);                                  \
    rt_mutex_release(&s_print_mtx);                           \
} while (0)

/* ---------------- 业务判定（纯函数，exp3_biz.c） ---------------- */
void      exp3_biz_reset(exp3_state_t *s);
rt_bool_t exp3_biz_relay_should_on(rt_uint32_t lux, rt_bool_t cur_on);

#endif /* __EXP3_CFG_H__ */
