# IoT_wsn_02 —— 传感器综合实验(PC 串口获取/控制)

PC 通过串口助手与开发板(ESP32-C6 + RT-Thread 5.2.1)通信:
读取 HC-SR501 人体红外与光敏电阻数据, 并可下发命令控制 SG90 舵机。

## 接线(ESP32-C6, 均为 3.3V 逻辑)

| 模块 | 接线 | 说明 |
|---|---|---|
| HC-SR501 人体红外 | VCC→3.3V, GND→GND, **OUT→GPIO4** | 双边沿外部中断 |
| 光敏电阻模块(5516) | VCC→3.3V, GND→GND, **AO→GPIO5** | GPIO5 = ADC1 通道5; DO 悬空 |
| SG90 舵机 | 信号→**GPIO15**; 电源→外部 5V(建议); 地→GND | **必须与开发板共地** |
| PC 串口 | USB 线(板载 CH343) | 115200-8N1, 即 FinSH 控制台 |

> HC-SR501 触发模式建议选 H(可重复触发), 灵敏度/延时电位器按需调。
> 舵机用 3.3V 供电时扭矩不足, 建议外部 5V; 信号线 3.3V 电平可直接驱动。

## msh 命令(串口助手直接输入)

| 命令 | 功能 | 示例 |
|---|---|---|
| `sensor` | 打印全部传感器状态 | `sensor` |
| `pir` | 人体红外详细状态 | `pir` |
| `lux` | 光照详细状态(adc/mv/ohm/Lux) | `lux` |
| `servo <0-180>` | 舵机转到整数角度 | `servo 90` |
| `rpt <on\|off> [ms]` | 自动上报开关/周期 | `rpt on 1000` |
| `help` | 查看全部命令 | `help` |

## 输出格式(单行, 便于上位机解析)

- `[INIT] ...` 初始化结果(开机自动打印)
- `[RPT] pir=1 lux=123 adc=2048 mv=1556 servo=90` —— 周期上报(默认 2000ms, 可 `rpt` 调整)
- `[PIE] pir=1 @123456ms edges=7` —— 人体事件(中断触发即时上报)
- `[SNR]` / `[CMD]` —— 查询应答 / 命令应答

## 架构(解耦)

- `drv_hcsr501.c/.h`:PIR 驱动, 官方接口 `rt_pin_mode / rt_pin_read /
  rt_pin_attach_irq / rt_pin_irq_enable`; 中断里仅记录时间戳+释放信号量。
- `drv_ldr.c/.h`:光敏驱动, 官方接口 `rt_device_find("adc") / rt_adc_enable /
  rt_adc_read`; 8 次采样平均后换算电压→阻值→Lux(公式 40000·R^-0.6021)。
- `drv_servo.c/.h`:舵机驱动, **方案 B** —— 在应用目录内经官方
  `rt_device_pwm_register()` 注册 `"servo"` PWM 设备, 应用层只调官方
  `rt_pwm_set_period / rt_pwm_set_pulse / rt_pwm_enable`;
  底层用工程自带乐鑫 LEDC 库(TIMER_1/CHANNEL_1), 与 `drv_pwm.c` 的
  TIMER_0/CHANNEL_0/GPIO22 完全隔离, **BSP 驱动一字未改且闲置不用**。
- `Sensor_main.c`:仅做初始化编排 + 两条后台线程(`pirevt` 事件 /
  `snr_rpt` 上报)+ msh 命令解析。
- 事件链路: GPIO 中断(记录时间戳) → 信号量 → 事件线程打印, 实时性与输出解耦。

## 关键配置

- `rtconfig.h` 已新增 `#define RT_USING_PWM`(官方 PWM 组件开关,
  与此前手加的 `RT_USING_ADC` 同类做法; 勿再跑 menuconfig, 会覆盖手改项)。
- 引脚可改: `drv_hcsr501.h` 的 `HCSR501_PIN`、`drv_ldr.h` 的 `LDR_PIN`、
  `drv_servo.h` 的 `SERVO_PIN`。
- 光照接法自检: 遮住光敏电阻, 若 ADC 值**变大** → 接法正确(默认);
  若**变小** → 把 `drv_ldr.h` 的 `LDR_LDR_TO_GND` 改为 `0`。
- 舵机脉宽按 SG90 常规 0.5~2.5ms; 个体行程差异可微调
  `SERVO_PULSE_MIN_NS / SERVO_PULSE_MAX_NS`。

## 编译与烧录

```sh
cd bsp/A__TDY_C6_master   # WSL 内
scons -j8                  # 生成 rtthread.bin
```

烧录偏移: `bootloader.bin @ 0x0`, `partition-table.bin @ 0x8000`,
`rtthread.bin @ 0x10000`(flash_download_tool 或惯用流程)。

## 旧实验

原 DHT11 温湿度实验代码已完整保留在 `Sensor_DHT11_old.c`(未参与编译),
如需恢复: 改回 `Sensor_main.c` 并还原 SConscript 的 IoT_wsn_02 条目。
