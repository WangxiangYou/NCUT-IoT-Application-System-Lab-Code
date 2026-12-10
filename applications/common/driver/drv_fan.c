/*****************************************************************************
 *  Fan-4020-PWM-5V 风扇模块驱动 —— 实现文件
 *
 *  设计说明(与 drv_servo.c 同构, 但硬件资源完全隔离):
 *    1. 上层 100% 走 RT-Thread 官方 PWM 设备接口: 用 rt_device_pwm_register()
 *       注册名为 "fan" 的设备, 之后通过官方 rt_pwm_* 操作它。
 *       BSP 的 "pwm"(TIMER_0/GPIO22) 与实验二的 "servo"(TIMER_1/GPIO15) 均不受影响。
 *    2. 底层用工程自带乐鑫 LEDC 库, 独占 TIMER_2 / CHANNEL_2。
 *    3. 引脚由 drv_fan.h 的 FAN_PWM_PIN 指定, 自由可配。
 *
 *  === 为什么用 10bit 分辨率而不是照抄舵机的 13bit ===
 *  LEDC 所需时钟约等于 频率 × 2^分辨率。25kHz × 2^13(8192) ≈ 205MHz,
 *  超过 ESP32-C6 的 80MHz LEDC 时钟源, 配置会失败或被降频;
 *  改用 10bit(1024) 后约 25.6MHz, 余量充足, 且 1% 占空比仍有约 10 级精度,
 *  对调速风扇完全够用。
 *
 *  占空比映射: percent(0~100) -> pulse_ns = percent * period_ns / 100
 *              pulse_ns -> 10bit LEDC duty(四舍五入)
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>                        /* 官方 PWM 设备接口(dev_pwm.h) */
#include "driver/ledc.h"                      /* 乐鑫 LEDC 底层(工程自带, 已参与编译) */
#include "esp_err.h"
#include "drv_fan.h"

/* ---------------- LEDC 硬件参数(与 TIMER_0 / TIMER_1 隔离) ---------------- */
#define FAN_LEDC_TIMER      LEDC_TIMER_2
#define FAN_LEDC_CHANNEL    LEDC_CHANNEL_2
#define FAN_LEDC_RES        LEDC_TIMER_10_BIT
#define FAN_LEDC_MAX_DUTY   ((1u << 10) - 1)   /* 10bit -> 1023 级占空比 */

/* ---------------- 模块状态(仅本文件可见) ---------------- */
static struct rt_device_pwm s_pwm_dev;
static rt_bool_t   s_inited    = RT_FALSE;
static rt_bool_t   s_running   = RT_FALSE;
static rt_uint32_t s_period_ns = FAN_PWM_PERIOD_NS;
static rt_uint32_t s_pulse_ns  = 0;
static rt_uint8_t  s_duty      = 0;

/* LEDC 定时器配置: 25kHz / 10bit */
static ledc_timer_config_t s_timer_cfg =
{
    .speed_mode      = LEDC_LOW_SPEED_MODE,
    .duty_resolution = FAN_LEDC_RES,
    .timer_num       = FAN_LEDC_TIMER,
    .freq_hz         = FAN_PWM_HZ,
    .clk_cfg         = LEDC_AUTO_CLK,
};

/* LEDC 通道配置: 输出引脚 = FAN_PWM_PIN */
static ledc_channel_config_t s_chan_cfg =
{
    .gpio_num   = FAN_PWM_PIN,
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .channel    = FAN_LEDC_CHANNEL,
    .intr_type  = LEDC_INTR_DISABLE,
    .timer_sel  = FAN_LEDC_TIMER,
    .duty       = 0,
    .hpoint     = 0,
};

/* 脉宽(ns) -> 10bit 占空比(四舍五入, 防溢出) */
static rt_uint32_t fan_pulse_to_duty(rt_uint32_t pulse_ns, rt_uint32_t period_ns)
{
    rt_uint64_t duty;

    if (period_ns == 0)
    {
        return 0;
    }
    if (pulse_ns > period_ns)
    {
        pulse_ns = period_ns;
    }
    duty = ((rt_uint64_t)pulse_ns * FAN_LEDC_MAX_DUTY + period_ns / 2) / period_ns;
    return (rt_uint32_t)duty;
}

/* 运行中更新占空比(立即生效) */
static void fan_apply_duty(void)
{
    (void)ledc_set_duty(LEDC_LOW_SPEED_MODE, FAN_LEDC_CHANNEL,
                        fan_pulse_to_duty(s_pulse_ns, s_period_ns));
    (void)ledc_update_duty(LEDC_LOW_SPEED_MODE, FAN_LEDC_CHANNEL);
}

/*****************************************************************************
 * 官方 rt_pwm_ops 设备操作集实现
 * 命令语义与官方框架(components/drivers/misc/rt_drv_pwm.c)约定一致。
 * 本风扇只支持 使能/停止/设置周期/设置脉宽/查询, 其余(死区/相位等)返回 -RT_EINVAL。
 *****************************************************************************/
static rt_err_t fan_pwm_control(struct rt_device_pwm *device, int cmd, void *arg)
{
    struct rt_pwm_configuration *cfg = (struct rt_pwm_configuration *)arg;

    (void)device;                            /* 单风扇设备, 无需私有数据 */

    switch (cmd)
    {
    case PWM_CMD_ENABLE:
        if (ledc_timer_config(&s_timer_cfg) != ESP_OK)
        {
            return -RT_ERROR;
        }
        s_chan_cfg.duty = fan_pulse_to_duty(s_pulse_ns, s_period_ns);
        if (ledc_channel_config(&s_chan_cfg) != ESP_OK)
        {
            return -RT_ERROR;
        }
        s_running = RT_TRUE;
        break;

    case PWM_CMD_DISABLE:
        (void)ledc_stop(LEDC_LOW_SPEED_MODE, FAN_LEDC_CHANNEL, 0);
        s_running = RT_FALSE;
        break;

    case PWM_CMD_SET_PERIOD:
        if (cfg->period == 0)
        {
            return -RT_EINVAL;
        }
        s_period_ns = cfg->period;
        s_timer_cfg.freq_hz = (rt_uint32_t)(1000000000ull / cfg->period);
        if (s_running)
        {
            (void)ledc_timer_config(&s_timer_cfg);  /* 频率变化需重配定时器 */
            fan_apply_duty();
        }
        break;

    case PWM_CMD_SET_PULSE:
        s_pulse_ns = cfg->pulse;
        if (s_running)
        {
            fan_apply_duty();
        }
        break;

    case PWM_CMD_SET:                        /* 周期 + 脉宽一步设置 */
        if (cfg->period == 0)
        {
            return -RT_EINVAL;
        }
        s_period_ns = cfg->period;
        s_timer_cfg.freq_hz = (rt_uint32_t)(1000000000ull / cfg->period);
        s_pulse_ns  = cfg->pulse;
        if (s_running)
        {
            (void)ledc_timer_config(&s_timer_cfg);
            fan_apply_duty();
        }
        break;

    case PWM_CMD_GET:
        cfg->period = s_period_ns;
        cfg->pulse  = s_pulse_ns;
        break;

    default:
        return -RT_EINVAL;
    }
    return RT_EOK;
}

static const struct rt_pwm_ops s_pwm_ops = { fan_pwm_control };

/*****************************************************************************
 * 初始化: 注册 "fan" 设备, 接管 PWM 引脚并输出 0% 占空比(停转)。
 * 注意: 规格书第 5 条说明控制线断开时风扇全速, 所以在 fan_init() 完成之前
 *       风扇本来就处于全速状态; 应用应尽早调用本函数, 而不是指望"上电即停转"。
 *****************************************************************************/
rt_err_t fan_init(void)
{
    rt_err_t err;

    if (s_inited)
    {
        return RT_EOK;
    }

    /* 1. 官方接口注册 PWM 设备 "fan"(按名字注册, 与 "servo"/"pwm" 并存不冲突) */
    err = rt_device_pwm_register(&s_pwm_dev, FAN_DEV_NAME, &s_pwm_ops, RT_NULL);
    if (err != RT_EOK)
    {
        return err;
    }

    /* 2. 之后全部通过官方 rt_pwm_* 接口操作本设备 */
    err = rt_pwm_set_period(&s_pwm_dev, FAN_CHANNEL, FAN_PWM_PERIOD_NS);
    if (err != RT_EOK)
    {
        return err;
    }

    err = rt_pwm_set_pulse(&s_pwm_dev, FAN_CHANNEL, 0);
    if (err != RT_EOK)
    {
        return err;
    }

    err = rt_pwm_enable(&s_pwm_dev, FAN_CHANNEL);
    if (err != RT_EOK)
    {
        return err;
    }

    s_pulse_ns = 0;
    s_duty     = 0;
    s_inited   = RT_TRUE;
    return RT_EOK;
}

/*****************************************************************************
 * 设置占空比(0~100)。规格书第 6 条: 风扇停转后需 >10% 占空比才能重新起转,
 * 故 FAN_MIN_DUTY_PERCENT 取 12; 传入 1~11 会被抬到 12, 传 0 仍为停止。
 * 转速与占空比非线性(见 drv_fan.h 的实测对照表), 这里只输出占空比, 不换算转速。
 *****************************************************************************/
rt_err_t fan_set_duty(rt_uint8_t percent)
{
    rt_uint32_t pulse;
    rt_err_t    err;

    if (!s_inited)
    {
        return -RT_ERROR;
    }
    if (percent > 100)
    {
        return -RT_EINVAL;
    }
    if (percent > 0 && percent < FAN_MIN_DUTY_PERCENT)
    {
        percent = (rt_uint8_t)FAN_MIN_DUTY_PERCENT;
    }

    /* 64 位中间量避免 percent * period_ns 在 32 位下溢出 */
    pulse = (rt_uint32_t)(((rt_uint64_t)percent * s_period_ns) / 100u);

    err = rt_pwm_set_pulse(&s_pwm_dev, FAN_CHANNEL, pulse);
    if (err == RT_EOK)
    {
        s_duty     = percent;
        s_pulse_ns = pulse;
    }
    return err;
}

rt_uint8_t fan_get_duty(void)
{
    return s_duty;
}

rt_err_t fan_off(void)
{
    return fan_set_duty(0);
}
