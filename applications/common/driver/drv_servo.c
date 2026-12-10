/*****************************************************************************
 *  SG90 舵机驱动 —— 实现文件
 *
 *  设计说明(方案 B —— 完全不依赖 BSP 的 drv_pwm.c):
 *    1. 上层 100% 走 RT-Thread 官方 PWM 设备接口: 本文件用官方
 *       rt_device_pwm_register() 在应用目录内注册一个名为 "servo"
 *       的 PWM 设备; 应用层通过官方 rt_pwm_set_period / rt_pwm_set_pulse /
 *       rt_pwm_enable 操作它(见 servo_init / servo_set_angle)。
 *       —— BSP 的 drivers/drv_pwm.c(设备名 "pwm", 引脚写死 GPIO22)
 *          全程闲置不用、一字未改, 两者互不干扰。
 *    2. 本文件实现官方 rt_pwm_ops 设备操作集, 底层通过工程自带的
 *       乐鑫 LEDC 库输出 50Hz PWM; 使用 TIMER_1 / CHANNEL_1,
 *       与 drv_pwm.c 的 TIMER_0 / CHANNEL_0 完全隔离。
 *    3. 舵机引脚自由可配: 修改 drv_servo.h 的 SERVO_PIN 即可。
 *
 *  脉宽-角度映射: 0.5ms~2.5ms 线性对应 0°~180°
 *    pulse_ns = 500000 + angle * (2500000 - 500000) / 180
 *****************************************************************************/
#include <rtthread.h>
#include <rtdevice.h>                        /* 引入官方 PWM 设备接口(dev_pwm.h) */
#include "driver/ledc.h"                      /* 乐鑫 LEDC 底层(工程自带, 已参与编译) */
#include "esp_err.h"
#include "drv_servo.h"

/* ---------------- LEDC 硬件参数(与 drv_pwm.c 的 TIMER_0/CH_0 隔离) ------ */
#define SERVO_LEDC_TIMER     LEDC_TIMER_1
#define SERVO_LEDC_CHANNEL   LEDC_CHANNEL_1
#define SERVO_LEDC_RES       LEDC_TIMER_13_BIT
#define SERVO_LEDC_MAX_DUTY  ((1u << 13) - 1)  /* 13bit -> 8191 级占空比 */

/* ---------------- 模块状态 ---------------- */
static struct rt_device_pwm s_pwm_dev;        /* 官方 PWM 设备对象 */
static rt_bool_t   s_inited    = RT_FALSE;
static rt_bool_t   s_running   = RT_FALSE;
static rt_uint32_t s_period_ns = SERVO_PERIOD_NS;
static rt_uint32_t s_pulse_ns  = SERVO_PULSE_90_NS;
static int         s_angle     = 90;

/* LEDC 定时器配置(50Hz, 13bit 分辨率 -> 约 2.4us/级, 量化误差 < 0.5°) */
static ledc_timer_config_t s_timer_cfg =
{
    .speed_mode      = LEDC_LOW_SPEED_MODE,
    .duty_resolution = SERVO_LEDC_RES,
    .timer_num       = SERVO_LEDC_TIMER,
    .freq_hz         = SERVO_FREQ_HZ,
    .clk_cfg         = LEDC_AUTO_CLK,
};

/* LEDC 通道配置(输出引脚 = SERVO_PIN) */
static ledc_channel_config_t s_chan_cfg =
{
    .gpio_num   = SERVO_PIN,
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .channel    = SERVO_LEDC_CHANNEL,
    .intr_type  = LEDC_INTR_DISABLE,
    .timer_sel  = SERVO_LEDC_TIMER,
    .duty       = 0,
    .hpoint     = 0,
};

/* 脉宽(ns) -> 13bit 占空比(四舍五入, 防溢出) */
static rt_uint32_t servo_pulse_to_duty(rt_uint32_t pulse_ns, rt_uint32_t period_ns)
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
    duty = ((rt_uint64_t)pulse_ns * SERVO_LEDC_MAX_DUTY + period_ns / 2) / period_ns;
    return (rt_uint32_t)duty;
}

/* 运行中更新占空比(立即生效) */
static void servo_apply_duty(void)
{
    (void)ledc_set_duty(LEDC_LOW_SPEED_MODE, SERVO_LEDC_CHANNEL,
                        servo_pulse_to_duty(s_pulse_ns, s_period_ns));
    (void)ledc_update_duty(LEDC_LOW_SPEED_MODE, SERVO_LEDC_CHANNEL);
}

/*****************************************************************************
 * 官方 rt_pwm_ops 设备操作集实现
 * 命令语义与官方框架(components/drivers/misc/rt_drv_pwm.c)约定一致:
 *   ENABLE   : 配置 LEDC 定时器与通道, 开始输出
 *   DISABLE  : 停止输出(信号线回闲置低电平)
 *   SET_PERIOD / SET_PULSE / SET : 设置周期/脉宽(单位 ns)
 *   GET      : 查询当前周期/脉宽
 *   其他命令(死区/相位等)SG90 不支持 -> -RT_EINVAL
 *****************************************************************************/
static rt_err_t servo_pwm_control(struct rt_device_pwm *device, int cmd, void *arg)
{
    struct rt_pwm_configuration *cfg = (struct rt_pwm_configuration *)arg;

    (void)device;                            /* 单舵机设备, 无需私有数据 */

    switch (cmd)
    {
    case PWM_CMD_ENABLE:
        if (ledc_timer_config(&s_timer_cfg) != ESP_OK)
        {
            return -RT_ERROR;
        }
        s_chan_cfg.duty = servo_pulse_to_duty(s_pulse_ns, s_period_ns);
        if (ledc_channel_config(&s_chan_cfg) != ESP_OK)
        {
            return -RT_ERROR;
        }
        s_running = RT_TRUE;
        break;

    case PWM_CMD_DISABLE:
        (void)ledc_stop(LEDC_LOW_SPEED_MODE, SERVO_LEDC_CHANNEL, 0);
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
            servo_apply_duty();
        }
        break;

    case PWM_CMD_SET_PULSE:
        s_pulse_ns = cfg->pulse;
        if (s_running)
        {
            servo_apply_duty();
        }
        break;

    case PWM_CMD_SET:                        /* 周期+脉宽一步设置 */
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
            servo_apply_duty();
        }
        break;

    case PWM_CMD_GET:
        cfg->period = s_period_ns;
        cfg->pulse  = s_pulse_ns;
        break;

    default:
        return -RT_EINVAL;                   /* 死区/相位等 SG90 不支持 */
    }
    return RT_EOK;
}

static const struct rt_pwm_ops s_pwm_ops = { servo_pwm_control };

/*****************************************************************************
 * 初始化: 经官方接口注册 "servo" 设备, 并以官方 rt_pwm_* 接口完成配置
 * 上电后舵机定位到 90°
 *****************************************************************************/
rt_err_t servo_init(void)
{
    rt_err_t err;

    if (s_inited)
    {
        return RT_EOK;
    }

    /* 1. 官方接口注册 PWM 设备 "servo"(与 BSP 的 "pwm" 设备互不影响) */
    err = rt_device_pwm_register(&s_pwm_dev, SERVO_DEV_NAME, &s_pwm_ops, RT_NULL);
    if (err != RT_EOK)
    {
        return err;
    }

    /* 2. 之后全部通过官方 rt_pwm_* 接口操作本设备 */
    err = rt_pwm_set_period(&s_pwm_dev, SERVO_CHANNEL, SERVO_PERIOD_NS);
    if (err != RT_EOK)
    {
        return err;
    }

    err = rt_pwm_set_pulse(&s_pwm_dev, SERVO_CHANNEL, SERVO_PULSE_90_NS);
    if (err != RT_EOK)
    {
        return err;
    }

    err = rt_pwm_enable(&s_pwm_dev, SERVO_CHANNEL);
    if (err != RT_EOK)
    {
        return err;
    }

    s_angle  = 90;
    s_inited = RT_TRUE;
    return RT_EOK;
}

/*****************************************************************************
 * 设置舵机角度(0~180 整数): 角度线性映射为脉宽后经官方接口下发
 *****************************************************************************/
rt_err_t servo_set_angle(int angle)
{
    rt_uint32_t pulse;
    rt_err_t    err;

    if (!s_inited)
    {
        return -RT_ERROR;
    }
    if (angle < SERVO_ANGLE_MIN || angle > SERVO_ANGLE_MAX)
    {
        return -RT_EINVAL;
    }

    /* 0°->0.5ms, 180°->2.5ms 线性映射(+ 半角四舍五入) */
    pulse = SERVO_PULSE_MIN_NS + (rt_uint32_t)(
                ((rt_uint64_t)angle * (SERVO_PULSE_MAX_NS - SERVO_PULSE_MIN_NS)
                 + (SERVO_ANGLE_MAX - SERVO_ANGLE_MIN) / 2)
                / (SERVO_ANGLE_MAX - SERVO_ANGLE_MIN));

    err = rt_pwm_set_pulse(&s_pwm_dev, SERVO_CHANNEL, pulse);
    if (err == RT_EOK)
    {
        s_angle = angle;
    }
    return err;
}

int          servo_get_angle(void) { return s_angle;    }
rt_uint32_t  servo_get_pulse(void) { return s_pulse_ns; }
