/*********************************
 * IoT_wsn_06 —— 云平台数据处理和控制（ThingsCloud）设备侧固件
 *
 * 基于 IoT_wsn_05/mqtt_main.c（帧级 MQTT 客户端，实测接入 ThingsCloud）
 * 扩展反向控制业务层（实验指导见 IoT_wsn_06/README.md）：
 *   1. 属性上报：周期向主题 "attributes" 发布 JSON
 *      {"temperature":xx,"humidity":xx,"led":x,"privacy":x}；
 *   2. 命令下发：订阅 "command/send/+"；payload 含 "cmd":"..." 字段或为
 *      纯文本时作为 msh 终端命令执行（远程终端，与 IoT_wsn_05 相同）；
 *   3. 属性下发（反向控制闭环）：订阅 "attributes/push"，解析
 *      {"led":0/1} / {"report_period":秒} / {"privacy_mode":0/1/2}，
 *      执行后立即回执最新状态——平台仪表板开关/状态组件随回执回显，
 *      形成"下发→执行→回执"的闭环；
 *   4. 隐私与合规演示（README 第 5 节）：privacy_mode=1 数据最小化
 *      （降频上报）；=2 停止采集上报（撤回同意演示，随后设备被平台
 *      判离线——联动离线告警实验）。
 *
 * 烧录前准备（三处 TODO 宏，见下方配置区）：
 *   1. MQTT_SERVER_IP：ThingsCloud 设备详情【连接】页的接入点为域名
 *      （形如 xxx.iot-api.com），本工程无 DNS——用 nslookup/ping 解析出
 *      IP 后按 0xAABBCCDD 填写；
 *   2. MQTT_BROKER_USERNAME：设备的 AccessToken（平台"点此复制"）；
 *   3. MQTT_BROKER_PASSWORD：项目的 ProjectKey（平台"点此复制"）。
 * 链路机制（AP 缓存刷新/长连接/发布重试/PSH+FIN 修复）与 mqtt_main.c 一致。
 *********************************/

#include <rtthread.h>
#include <rtdevice.h>
#include <string.h>
#include "esp_wifi.h"
#include "esp_private/wifi.h"   /* esp_wifi_internal_tx */
#include "driver/gpio.h"        /* DHT11 one-wire 电平读取 */
#include "rom/ets_sys.h"        /* ets_delay_us 微秒延时（唯一可用且不崩的千级延时源） */

/* ====== 配置（用户可修改） ====== */
/* 目标热点（烧录前填写自己的外部热点） */
#define MQTT_SSID            "your_wifi_ssid"     /* 目标热点 SSID（烧录前填写） */
#define MQTT_PASSWORD        "your_wifi_password" /* 目标热点密码（烧录前填写） */
#define MQTT_SERVER_IP       0x00000000u        /* TODO: 填 ThingsCloud 接入点 IP（endpoint 域名 nslookup 解析，0xAABBCCDD 格式） */
#define MQTT_SERVER_PORT     1883               /* ThingsCloud MQTT 端口 */
#define MQTT_TOPIC           "attributes"       /* ThingsCloud 属性上报主题 */
#define MQTT_CMD_TOPIC       "command/send/+"   /* 命令下发主题（通配符订阅） */
#define MQTT_CLIENT_ID       "esp32c6"          /* clientId 任意 */
/* broker 认证（与服务器 /etc/mosquitto/passwd 一致；
   注意与上方 MQTT_PASSWORD（WiFi 密码）区分命名） */
#define MQTT_BROKER_USERNAME ""                 /* TODO: 填 AccessToken */                 /* TODO: 填 AccessToken */
#define MQTT_BROKER_PASSWORD ""                 /* TODO: 填 ProjectKey */                 /* TODO: 填 ProjectKey */
/* DHT11 温湿度（one-wire，替换RP-C18.3 压力 ADC）——
   DATA 线接 GPIO8（按实际接线修改），外接 10K 上拉到 3.3V */
#define DHT11_PIN            8
#define DHT11_RETRY          3
/* ===== IoT_wsn_06 反向控制执行器 =====
   LED 长脚接 CTRL_LED_PIN、短脚接 GND（低电平点亮，同 IoT_wsn_01 接线）。
   注意：DHT11 DATA 也接 GPIO8——两者共用一脚会冲突。本固件默认用仿真
   数据（MQTT_DHT11_ENABLED=0）+ LED 独占 GPIO8 开箱即用；要接 DHT11
   真实采集时，把 LED 换到其它空闲脚并修改此宏。 */
#define CTRL_LED_PIN         8
/* DHT11 采集使能——0=跳过采集，直接发布测试数据
   "30,50"（验证 MQTT PUBLISH 全链路）；传感链路已验证，
   改回 1=正常采集（窗口采集+帧重构+严格校验和） */
/* IoT_wsn_06 默认 0=仿真数据(30,50) + LED 执行器独占 GPIO8（与 DHT11
   共脚冲突）；接 DHT11 真实采集时改 1 并把 LED 换脚（见 CTRL_LED_PIN） */
#define MQTT_DHT11_ENABLED   0
/* keepalive 保活周期（秒）与
   发布周期（毫秒）、断线判定余量 */
#define MQTT_KEEPALIVE_SEC   30
/* 数据发送周期 1000→5000（5 秒一次，用户要求）。DHT11 采样
   间隔 ≥1s，5s 周期余量充足且读数更稳定；长连接模式下连接建立后持续复用
   ——每会话 5 条 × 5s = 约 25 秒才建连一次（0.04 次/秒，远低于 CC 阈值） */
#define PUBLISH_PERIOD_MS    5000
#define ACTIVITY_TIMEOUT_MS  ((MQTT_KEEPALIVE_SEC * 1000) + 10000)
/* 连接成功后【不主动断联】——数据按
   PUBLISH_PERIOD_MS 周期在同一连接上持续发布，keepalive PINGREQ 保活；
   仅连接/发布失败时才断开，走指数退避（1s→30s 封顶，不刷连接）重连。
   背景：短会话（发完即断）在服务器侧多次表现为"第一次连接成功、后续
   SYN 不再到达 broker"（接入方向整包丢弃/防火墙拉黑），长连接一次建连
   持续使用，既减少建连频率也规避该断流窗口 */
/* 0x0A0A0001 = 10.10.0.1，仅适用于
   "板 A AP（TDY_C6_WiFi）"测试网段；连外部真实路由器等
   时该地址不存在——DHCP 失败后 ARP 该地址必然无应答，会被误读为
   "数据面未发出"。外部网络请改为实际网关；置 0 = DHCP 失败即停止。 */
#define MQTT_FALLBACK_GW_IP   0

/* ====== 工具：大端读写 ====== */
static uint16_t rd16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t rd32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)v;
}

/* ====== 网络状态（sta_netif_rx 回调写入） ====== */
static uint8_t  s_our_mac[6];
static uint32_t s_our_ip = 0;          /* DHCP 分配的本机 IP */
static uint32_t s_gw_ip = 0;           /* 网关 IP */
static uint8_t  s_gw_mac[6];           /* 网关 MAC（ARP 解析） */
static uint32_t s_server_ip = MQTT_SERVER_IP;
static uint16_t s_local_port = 0x9C40; /* 本地端口 40000 */

/* 接收事件标志（sta_netif_rx 置位，主流程轮询） */
static volatile uint8_t s_dhcp_offer = 0;   /* 收到 OFFER */
static volatile uint8_t s_dhcp_ack   = 0;   /* 收到 ACK */
static volatile uint8_t s_arp_reply  = 0;   /* 收到 ARP 应答 */
static volatile uint8_t s_tcp_synack = 0;   /* 收到 SYN-ACK */
static volatile uint8_t s_mqtt_connack = 0; /* 收到 CONNACK */
static volatile uint8_t s_tcp_ack    = 0;   /* 收到 TCP ACK（数据确认） */
static volatile uint8_t s_ping_resp  = 0;   /* 收到 PINGRESP */
static volatile uint8_t s_mqtt_suback = 0;  /* 收到 SUBACK（命令主题订阅确认） */
static volatile uint8_t s_cmd_flag = 0;     /* 收到下行命令待执行 */
static char s_cmd_buf[128];                 /* 下行命令内容 */
static char s_pub_topic[64];                /* 下行 PUBLISH 的主题 */
static volatile uint8_t s_puback = 0;       /* 收到 PUBACK（QoS1 上报确认） */
static uint16_t s_pkt_id = 1;               /* MQTT 报文 packet id */
static uint32_t s_offer_yiaddr = 0;
/* DHCP server identifier（option 54）——REQUEST
   必须原样回填 OFFER 的 server id（RFC 2131），不能拿网关 IP 代替 */
static uint32_t s_dhcp_server_ip = 0;
static uint32_t s_server_seq = 0;           /* 服务器 TCP seq */
static uint32_t s_server_ack = 0;           /* 服务器确认号 */

/* 连接状态机与保活状态 */
typedef enum {
    MQTT_STATE_DISCONNECTED = 0,    /* 未连接/待重连 */
    MQTT_STATE_CONNECTING,          /* TCP+CONNECT 进行中 */
    MQTT_STATE_CONNECTED,           /* 已连接（CONNACK OK） */
} mqtt_state_t;
static mqtt_state_t s_mqtt_state = MQTT_STATE_DISCONNECTED;
static uint32_t s_my_seq = 0x10000000u;     /* 本地 TCP 发送序号 */
static uint32_t s_last_activity_ms = 0;     /* 最近收到服务器数据时刻（rt_tick） */
static uint32_t s_last_pub_ms = 0;          /* 最近发布时刻 */
/* ===== IoT_wsn_06 反向控制/隐私状态 ===== */
static uint32_t s_pub_period_ms = PUBLISH_PERIOD_MS;  /* 上报周期（可远程下发调整） */
static volatile uint8_t s_led_state = 0;    /* LED 执行器状态（回执字段） */
static volatile uint8_t s_privacy_mode = 0; /* 隐私模式：0=正常 1=脱敏 2=停止 */
static volatile uint8_t s_force_pub = 0;    /* 命令执行后强制立即回执一次 */
/* （短会话计数器已随长连接模式移除） */
static uint16_t s_connect_backoff_ms = 0;   /* 连接失败退避（1s→30s 封顶） */
static uint8_t  s_session_msgs = 0;         /* 当前会话已成功发送条数（>=2 主动重引导） */
static uint32_t s_next_connect_ms = 0;      /* 退避到期时刻（禁止提前建连） */
static uint8_t  s_pub_fails = 0;            /* 连续无确认发布计数（>=2=断连重引导） */
static volatile uint8_t s_need_bootstrap = 0;  /* 置位后从 DHCP 阶段重跑网络流程 */
static uint8_t s_bootstrap_fails = 0;          /* 重引导失败计数（>=3 则重连 WiFi） */
static uint32_t s_rx_ack_pending = 0;       /* 待发 TCP 累积 ACK（收到服务器数据后置位） */

/* 固件库导出符号——g_hmac_cnt+44（[11]）=STA 接口
   output_do TX 计数（反汇编 4080593c——STA 路径 s2==0 时递增）；
   s_tx_cacheq[0/1]=固件 TX 缓存队列头尾（post_hmac_tx 入队处）——
   观测 DISCOVER 是否真正进入固件主链、是否被 pp 消费。 */
extern uint32_t g_hmac_cnt;
extern uint32_t s_tx_cacheq;

/* ====== 校验和 ====== */
static uint16_t ip_checksum(const uint8_t *data, int len)
{
    uint32_t sum = 0;
    for (int i = 0; i + 1 < len; i += 2)
    {
        sum += (uint16_t)((data[i] << 8) | data[i + 1]);
    }
    if (len & 1)
    {
        sum += (uint16_t)(data[len - 1] << 8);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

static uint16_t tcp_checksum(const uint8_t *ip, const uint8_t *tcp, int tcp_len)
{
    uint32_t sum = 0;
    sum += rd16(ip + 12); sum += rd16(ip + 14);   /* src IP */
    sum += rd16(ip + 16); sum += rd16(ip + 18);   /* dst IP */
    sum += 6;                                      /* protocol TCP */
    sum += (uint32_t)tcp_len;
    for (int i = 0; i + 1 < tcp_len; i += 2)
    {
        sum += (uint16_t)((tcp[i] << 8) | tcp[i + 1]);
    }
    if (tcp_len & 1)
    {
        sum += (uint16_t)(tcp[tcp_len - 1] << 8);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

/* UDP checksum（含伪头）——补充：部分路由器/网关校验 UDP
   checksum，checksum=0 的 DHCP DISCOVER 可能被丢弃（RFC 允许 0，
   但实测部分家用路由器拒绝） */
static uint16_t udp_checksum(const uint8_t *ip, const uint8_t *udp, int udp_len)
{
    uint32_t sum = 0;
    sum += rd16(ip + 12); sum += rd16(ip + 14);   /* src IP */
    sum += rd16(ip + 16); sum += rd16(ip + 18);   /* dst IP */
    sum += 17;                                     /* protocol UDP */
    sum += (uint32_t)udp_len;
    for (int i = 0; i + 1 < udp_len; i += 2)
    {
        sum += (uint16_t)((udp[i] << 8) | udp[i + 1]);
    }
    if (udp_len & 1)
    {
        sum += (uint16_t)(udp[udp_len - 1] << 8);
    }
    while (sum >> 16)
    {
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    uint16_t c = (uint16_t)~sum;
    return c ? c : 0xFFFF;                         /* 计算结果 0 填 0xFFFF（RFC 768） */
}

/* ====== 传感器采集（RP-C18.3 压力 ADC → DHT11 温湿度；
   采集部分整体替换为 applications/DHT11 已验证实现——
   多窗口采集 + 通用帧重构 + 严格校验和选帧） ====== */
/* DHT11 one-wire 时序：主机拉低 >18ms 起始 → DHT 应答（本传感器实测
   应答段仅 80us 低电平、无标准 80us 高应答，"应答高"实际等待到的是真实
   第 1 位数据高电平 → 帧头缺 1 位）；数据 40 bit（每 bit 起始低 50us；
   高电平 <40us=0、>=40us=1），帧末为 ~110-140us 长低电平结束标记。
   DATA 线需 10K 上拉到 3.3V（代码已加 45K 内部上拉兜底）。 */

/* ets_delay_us(1) 单次调用量子实测 ~190us（失败等待 100 次
   实测 ~19ms），28/70us 位宽完全无法采样（第一版 0,0 即由此造成）；C6 无
   cycle CSR（csrr 0xc00 非法指令 panic）、rt_hw_us_delay 仅 weak 空实现、
   esp_timer 未链接——改为【纯忙等迭代 + rt_tick 运行时校准】：启动时用
   100ms 忙等窗口测"每 us 迭代数"（自适应 CPU 频率），wait_level/位宽测量
   全部按迭代计数（粒度 ~100ns）；ets_delay_us 仅保留 20ms 起始等粗延时。
   各失败阶段打印定位信息（resp-low=传感器未应答→检查接线/上拉/供电） */
#define DHT11_BIT_1_US        40        /* 位 1 阈值：高电平 >=40us */

static uint32_t s_loops_per_us = 0;     /* 校准值：忙等循环每 us 迭代数 */

/* 窗口数据（通用帧重构选帧用） */
#define DHT11_WINDOWS        42
static uint32_t s_win_hi[DHT11_WINDOWS];
static uint8_t  s_win_idle[DHT11_WINDOWS];   /* 1=高电平未在 max_hi 内落低 */

static void dht11_calibrate(void)
{
    volatile uint32_t c = 0;
    uint32_t t0 = rt_tick_get();
    uint32_t deadline = t0 + (100 * RT_TICK_PER_SECOND) / 1000;   /* 100ms */
    /* 校准循环必须与 wait/测量循环【同构】——内层只做
       gpio 轮询+计数；rt_tick_get() 每 1000 次迭代才查一次（do-while 条件
       每轮执行一次仍会把校准值压成 ~1-3 loops/us——16:53 日志 calib: 1
       loops/us 即此缺陷），且严禁放在内层 */
    uint32_t tic = 0;
    do
    {
        for (int i = 0; i < 1000; i++)
        {
            (void)gpio_get_level((gpio_num_t)DHT11_PIN);
            c++;
        }
        tic = rt_tick_get();
    } while (tic < deadline);
    uint32_t elapsed_ms = rt_tick_get() - t0;
    s_loops_per_us = (elapsed_ms != 0) ? (uint32_t)(c / (elapsed_ms * 1000)) : 1;
    if (s_loops_per_us == 0)
    {
        s_loops_per_us = 1;
    }
    /* 校准值打印移除 */
}

static void dht11_delay_us(uint32_t us)
{
    ets_delay_us(us);                   /* 仅用于粗延时（20ms 起始/重试间隔） */
}

/* 忙等指定电平；超时us按校准迭代数计 */
static int dht11_wait_level(uint32_t level, uint32_t timeout_us)
{
    uint32_t n = timeout_us * s_loops_per_us;
    while ((uint32_t)gpio_get_level((gpio_num_t)DHT11_PIN) != level)
    {
        if (n-- == 0)
        {
            return -1;
        }
    }
    return 0;
}

/* 窗口采集 + 通用帧重构 + 严格
   校验和。背景（DHT11 应用实测）：固定 40 位即时解码存在
   三个阶段问题——①bit 起始低电平窗口内"测高电平"（40 位全 0）；②最后
   一位无下降沿（传输结束空闲）；③本传感器应答段吞掉真实第 1 位、帧末
   长低电平结束标记（仅测得 39 个窗口、帧头缺 1 位，旧解码数值×2）。
   每阶段皆以"1/256 严格校验和"为准绳选帧，最终精确解出真实帧
   0x3B 00 1B 06 5C（59%RH / 27℃）。 */
static int dht11_read(int *temp, int *humi)
{
    rt_pin_mode(DHT11_PIN, PIN_MODE_OUTPUT);
    rt_pin_write(DHT11_PIN, PIN_LOW);
    dht11_delay_us(20000);            /* 起始：拉低 >18ms */
    rt_pin_write(DHT11_PIN, PIN_HIGH);
    dht11_delay_us(20);
    rt_pin_mode(DHT11_PIN, PIN_MODE_INPUT);
    /* 兜底：使能内部上拉（约 45K）——drv_gpio 的 PIN_MODE_INPUT 分支
       pull_up_en=0，不会自动开上拉 */
    gpio_set_pull_mode((gpio_num_t)DHT11_PIN, GPIO_PULLUP_ONLY);

    if (dht11_wait_level(0, 150) != 0)    /* DHT 应答低（release 后 ~20-40us 出现） */
    {
        rt_kprintf("[MQTT] DHT11 fail: resp-low - check wiring/power/10K pull-up\r\n");
        return -1;
    }
    if (dht11_wait_level(1, 150) != 0)    /* 应答高电平 */
    {
        rt_kprintf("[MQTT] DHT11 fail: resp-high\r\n");
        return -1;
    }
    uint32_t th = DHT11_BIT_1_US * s_loops_per_us;
    uint32_t max_hi = 110 * s_loops_per_us;
    /* 采集最多 DHT11_WINDOWS 个窗口（每窗口：bit 起始低电平 → 上升沿 →
       高电平宽度或空闲标记）——不再固定 40 位即解码 */
    int n = 0;
    for (n = 0; n < DHT11_WINDOWS; n++)
    {
        if (dht11_wait_level(0, 100) != 0)  /* bit 起始低电平；无 → 传输结束 */
        {
            break;
        }
        if (dht11_wait_level(1, 100) != 0)  /* 上升沿 */
        {
            break;
        }
        uint32_t hi = 0;
        int idle = 1;
        while ((uint32_t)gpio_get_level((gpio_num_t)DHT11_PIN) == 1)
        {
            if (++hi > max_hi)
            {
                idle = 1;
                break;
            }
            idle = 0;
        }
        s_win_hi[n] = hi;
        s_win_idle[n] = (uint8_t)idle;
        if (idle)
        {
            break;                          /* 帧结束后的空闲高电平，无后续窗口 */
        }
    }
    /* 通用帧重构：实测 n 个窗口是 40 位帧的连续片段，缺口在帧头或帧尾。
       帧 = [丢失头部 o 窗口后] + 帧头补 pad_low 位 + 实测位 +
       帧尾补 pad_high 位；补位值 0/1 枚举（各 ≤2 位），严格校验和
       （sum==b4，标准 DHT11 定义）唯一选帧 */
    uint8_t bits[5] = {0};
    uint32_t ones = 0;
    uint32_t o_used = 99;
    int found = 0;
    int wv[DHT11_WINDOWS];
    for (int i = 0; i < n; i++)
    {
        wv[i] = s_win_idle[i] ? 1 : (s_win_hi[i] >= th ? 1 : 0);
    }
    for (uint32_t o = 0; o <= 2 && o < (uint32_t)n && !found; o++)
    {
        int len = n - (int)o;
        for (int pad_low = 0; pad_low <= 2 && pad_low <= 40 - len; pad_low++)
        {
            int pad_high = 40 - len - pad_low;
            if (pad_high > 2)
            {
                continue;
            }
            for (int lv = 0; lv < (1 << pad_low); lv++)
            {
                for (int hv = 0; hv < (1 << pad_high); hv++)
                {
                    uint8_t cand[5] = {0};
                    uint32_t c_ones = 0;
                    int k = 0;
                    for (int p = 0; p < pad_low; p++, k++)   /* 帧头补位 */
                    {
                        if ((lv >> (pad_low - 1 - p)) & 1)
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    for (int i = 0; i < len; i++, k++)        /* 实测窗口 */
                    {
                        if (wv[o + i])
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    for (int p = 0; p < pad_high; p++, k++)   /* 帧尾补位 */
                    {
                        if ((hv >> (pad_high - 1 - p)) & 1)
                        {
                            cand[k / 8] |= (uint8_t)(1 << (7 - (k & 7)));
                            c_ones++;
                        }
                    }
                    uint8_t sum = (uint8_t)(cand[0] + cand[1] + cand[2] + cand[3]);
                    if (sum == cand[4])                       /* 严格校验和 */
                    {
                        for (int i = 0; i < 5; i++)
                        {
                            bits[i] = cand[i];
                        }
                        ones = c_ones;
                        o_used = o;
                        found = 1;
                        break;
                    }
                }
                if (found)
                {
                    break;
                }
            }
            if (found)
            {
                break;
            }
        }
    }
    if (!found)
    {
        rt_kprintf("[MQTT] DHT11 fail: no aligned frame passes strict checksum "
                   "(windows=%d)\r\n", n);
        rt_kprintf("[MQTT] DHT11 win-hi:");
        for (int i = 0; i < n; i++)
        {
            rt_kprintf(" %u", s_win_hi[i]);
        }
        rt_kprintf("\r\n[MQTT] DHT11 win-bit:");
        for (int i = 0; i < n; i++)
        {
            rt_kprintf(" %c", s_win_idle[i] ? 'I' : (s_win_hi[i] >= th ? '1' : '0'));
        }
        rt_kprintf("\r\n");
        return -1;
    }
    if (bits[0] == 0)                     /* 湿度 0 判为无效（未接/总线抖动特征） */
    {
        rt_kprintf("[MQTT] DHT11 fail: zero data raw=%02x %02x %02x %02x %02x "
                   "ones=%u loops/us=%u\r\n",
                   bits[0], bits[1], bits[2], bits[3], bits[4],
                   ones, s_loops_per_us);
        return -1;
    }
    *humi = bits[0] / 2;
    *temp = bits[2] / 2;
    return 0;
}

/* 采样封装：3 次重试（定时器中断可能打坏个别 bit，校验和兜底）。
   重试间隔 500us → 1000ms——DHT11 两次采样间隔须 >=1s，
   快速重试会使传感器进入沉默期（实测：成功应答后 1 次，随后的 500us 档
   重试必报 resp-low，下个 1s 周期才恢复应答） */
static int dht11_sample(int *temp, int *humi)
{
    for (int i = 0; i < DHT11_RETRY; i++)
    {
        if (dht11_read(temp, humi) == 0)
        {
            return 0;
        }
        rt_thread_mdelay(1000);
    }
    return -1;
}

/* ====== 发送封装：STA 接口发送以太网帧 ====== */
static void sta_send(const uint8_t *frame, uint16_t len)
{
    /* 打印 esp_wifi_internal_tx 返回值——确认 DISCOVER
       等数据帧是否真正进入固件 TX 链（连真实路由器后数据面未验证，
       ret!=0 则帧被固件拒——如 v5.4.1 的 0x3006 类接口状态检查）。 */

    esp_wifi_get_mac(WIFI_IF_STA, s_our_mac);   /* 现取：连接后接口 MAC 才有效 */

    /* 帧级 TX 打印移除，只保留发送动作 */
    esp_wifi_internal_tx(WIFI_IF_STA, (void *)frame, len);
}

/* ====== DHCP 报文构造（UDP 67 载荷，msg_type 1=DISCOVER 3=REQUEST） ====== */
static int build_dhcp(uint8_t *dhcp, uint8_t msg_type, uint32_t xid,
                      uint32_t req_ip, uint32_t server_ip)
{
    dhcp[0] = 1;                        /* BOOTREQUEST */
    dhcp[1] = 1; dhcp[2] = 6; dhcp[3] = 0;
    wr32(dhcp + 4, xid);
    wr16(dhcp + 8, 0);                  /* secs */
    wr16(dhcp + 10, 0);                 /* flags=单播 */
    wr32(dhcp + 12, 0);                 /* ciaddr */
    wr32(dhcp + 16, 0);                 /* yiaddr */
    wr32(dhcp + 20, 0);                 /* siaddr */
    wr32(dhcp + 24, 0);                 /* giaddr */
    memcpy(dhcp + 28, s_our_mac, 6);    /* chaddr */
    memset(dhcp + 34, 0, 16 + 64 + 128);
    wr32(dhcp + 236, 0x63825363);       /* magic cookie */
    uint8_t *o = dhcp + 240;
    *o++ = 53; *o++ = 1; *o++ = msg_type;              /* msg type */
    if (msg_type == 3)                                  /* REQUEST */
    {
        *o++ = 50; *o++ = 4; wr32(o, req_ip); o += 4;   /* requested IP */
        *o++ = 54; *o++ = 4; wr32(o, server_ip); o += 4;/* server id */
    }
    else
    {
        *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 15;
    }
    *o++ = 255;
    return (int)(o - dhcp);
}

/* 封装 IP+UDP 帧发送（DHCP：sport 68 → dport 67，DA 广播） */
static void send_dhcp_pkt(uint8_t msg_type, uint32_t xid,
                          uint32_t req_ip, uint32_t server_ip)
{
    uint8_t f[320];
    uint8_t dhcp[300];
    int plen = build_dhcp(dhcp, msg_type, xid, req_ip, server_ip);
    int udp_len = 8 + plen;
    int total = 14 + 20 + udp_len;

    memset(f, 0xFF, 6);                 /* DA = 广播 */
    memcpy(f + 6, s_our_mac, 6);
    wr16(f + 12, 0x0800);
    uint8_t *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, (uint16_t)(20 + udp_len));
    wr16(ip + 4, 0); wr16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 17;
    wr16(ip + 10, 0);
    wr32(ip + 12, 0);                   /* src 0.0.0.0 */
    wr32(ip + 16, 0xFFFFFFFF);          /* dst 255.255.255.255 */
    wr16(ip + 10, ip_checksum(ip, 20));
    uint8_t *udp = ip + 20;
    wr16(udp + 0, 68); wr16(udp + 2, 67);
    wr16(udp + 4, (uint16_t)udp_len);
    /* UDP checksum 补全（原 0——部分路由器丢弃）——先置 0
       再计算写入 */
    wr16(udp + 6, 0);
    memcpy(udp + 8, dhcp, (size_t)plen);
    wr16(udp + 6, udp_checksum(ip, udp, udp_len));
    sta_send(f, (uint16_t)total);
}

/* ARP 请求（解析网关 MAC） */
static void send_arp_request(uint32_t target_ip)
{
    uint8_t f[42];
    memset(f, 0xFF, 6);                 /* DA = 广播 */
    memcpy(f + 6, s_our_mac, 6);
    wr16(f + 12, 0x0806);
    uint8_t *arp = f + 14;
    wr16(arp + 0, 1);                   /* htype */
    wr16(arp + 2, 0x0800);              /* ptype */
    arp[4] = 6; arp[5] = 4;             /* hlen/plen */
    wr16(arp + 6, 1);                   /* REQUEST */
    memcpy(arp + 8, s_our_mac, 6);      /* SHA */
    wr32(arp + 14, s_our_ip);           /* SPA */
    memset(arp + 18, 0, 6);             /* THA */
    wr32(arp + 24, target_ip);          /* TPA */
    sta_send(f, 42);
}

/* IP+TCP 帧封装（DST=服务器，DA=网关 MAC 转发） */
static int build_tcp_frame(uint8_t *f, uint8_t flags, uint32_t seq,
                           uint32_t ack, const uint8_t *payload, int plen)
{
    int tcp_len = 20 + plen;
    int total = 14 + 20 + tcp_len;
    memcpy(f, s_gw_mac, 6);             /* DA = 网关 */
    memcpy(f + 6, s_our_mac, 6);
    wr16(f + 12, 0x0800);
    uint8_t *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0;
    wr16(ip + 2, (uint16_t)(20 + tcp_len));
    wr16(ip + 4, 0); wr16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 6;
    wr16(ip + 10, 0);
    wr32(ip + 12, s_our_ip);
    wr32(ip + 16, s_server_ip);
    wr16(ip + 10, ip_checksum(ip, 20));
    uint8_t *tcp = ip + 20;
    wr16(tcp + 0, s_local_port);
    wr16(tcp + 2, MQTT_SERVER_PORT);
    wr32(tcp + 4, seq);
    wr32(tcp + 8, ack);
    /* TCP 8 个 flags 全部位于 tcp[13]
       （bit0=FIN bit1=SYN bit2=RST bit3=PSH bit4=ACK ...）；
       tcp[12] 高 4 位=首部长度、低 4 位为保留位——原实现把 flags
       拆到 tcp[12]/tcp[13] 导致 SYN 丢失、ACK 变 FIN——TCP 永不建立。 */
    tcp[12] = 0x50;                      /* data offset 5 */
    tcp[13] = (uint8_t)flags;            /* FIN SYN RST PSH ACK URG ECE CWR */
    wr16(tcp + 14, 0x2000);              /* window */
    wr16(tcp + 16, 0);                   /* checksum 占位 */
    wr16(tcp + 18, 0);
    if (plen > 0)
    {
        memcpy(tcp + 20, payload, (size_t)plen);
    }
    wr16(tcp + 16, tcp_checksum(ip, tcp, tcp_len));
    return total;
}

/* ====== MQTT 报文构造 ====== */
static int mqtt_build_connect(uint8_t *buf)
{
    uint8_t var[96];                              /* 64→96（加认证后 vlen=71） */
    int vlen = 0;
    var[vlen++] = 0; var[vlen++] = 4;                    /* 协议名长度 "MQTT" */
    memcpy(var + vlen, "MQTT", 4); vlen += 4;
    var[vlen++] = 4;                                      /* level 3.1.1 */
    /* 认证开启（bit7=username、bit6=password、bit1=clean session） */
    var[vlen++] = 0xC2;
    /* keepalive 用宏统一（原硬编码 60 与保活检查 30 不一致——
       客户端 PING 更频繁无害，但统一更规范） */
    wr16(var + vlen, MQTT_KEEPALIVE_SEC); vlen += 2;
    int cid = (int)strlen(MQTT_CLIENT_ID);
    var[vlen++] = (uint8_t)(cid >> 8); var[vlen++] = (uint8_t)cid;
    memcpy(var + vlen, MQTT_CLIENT_ID, (size_t)cid); vlen += cid;
    /* clientid 后追加用户名/密码（各 2 字节长度前缀 + 内容） */
    int un = (int)strlen(MQTT_BROKER_USERNAME);
    var[vlen++] = (uint8_t)(un >> 8); var[vlen++] = (uint8_t)un;
    memcpy(var + vlen, MQTT_BROKER_USERNAME, (size_t)un); vlen += un;
    int pw = (int)strlen(MQTT_BROKER_PASSWORD);
    var[vlen++] = (uint8_t)(pw >> 8); var[vlen++] = (uint8_t)pw;
    memcpy(var + vlen, MQTT_BROKER_PASSWORD, (size_t)pw); vlen += pw;
    buf[0] = 0x10;                                        /* CONNECT */
    buf[1] = (uint8_t)vlen;                               /* 剩余长度（<128） */
    memcpy(buf + 2, var, (size_t)vlen);
    return 2 + vlen;
}

static int mqtt_build_publish(uint8_t *buf, const char *topic,
                              const char *payload)
{
    uint8_t var[128];
    int vlen = 0;
    int tlen = (int)strlen(topic);
    int plen = (int)strlen(payload);
    var[vlen++] = (uint8_t)(tlen >> 8); var[vlen++] = (uint8_t)tlen;
    memcpy(var + vlen, topic, (size_t)tlen); vlen += tlen;
    memcpy(var + vlen, payload, (size_t)plen); vlen += plen;
    buf[0] = 0x30;                                        /* PUBLISH QoS0（ThingsCloud 对 QoS1 上报不回 PUBACK，回退 QoS0） */
    buf[1] = (uint8_t)vlen;
    memcpy(buf + 2, var, (size_t)vlen);
    return 2 + vlen;
}

/* ====== 接收处理（drv_wifi.c wifi_sta_receive 弱符号调用） ====== */
/* RX 计数——host 层（sta_netif_rx 收到帧数）与
   "匹配本 MQTT 连接"帧数，配合 drv_wifi.c 的 g_wifi_rx_cnt 定位下行黑洞 */
static volatile uint32_t s_rx_host_cnt = 0;
static volatile uint32_t s_rx_tcp_cnt = 0;
extern volatile uint32_t g_wifi_rx_cnt;

void sta_netif_rx(void *buffer, uint16_t len)
{
    s_rx_host_cnt++;
    const uint8_t *f = (const uint8_t *)buffer;
    if (len < 14 + 20)
    {
        return;
    }
    uint16_t type = rd16(f + 12);
    const uint8_t *ip = f + 14;
    uint32_t src_ip = rd32(ip + 12);
    uint32_t dst_ip = rd32(ip + 16);

    if (type == 0x0806 && len >= 42)      /* ARP 应答 */
    {
        const uint8_t *arp = f + 14;
        /* 校验发送方 IP 必须是网关（SPA==s_gw_ip）——
           防其他设备冒充；TPA 必须是本机 IP */
        if (rd16(arp + 6) == 2 &&
            rd32(arp + 14) == s_gw_ip &&
            rd32(arp + 24) == s_our_ip)
        {
            memcpy(s_gw_mac, arp + 8, 6); /* 发送方 MAC = 网关 */
            s_arp_reply = 1;
        }
        return;
    }
    if (type != 0x0800)
    {
        return;
    }
    /* 
       1) 原 `dst_ip == 0xFFFFFFFF` 只接受广播 OFFER——但真实路由器
          （部分路由器）对广播 DISCOVER 常回【单播 OFFER】（dst=客户端
          IP/yiaddr）→ 被过滤丢弃 → 5 轮 DISCOVER 无响应；
       2) 原 `rd16(udp + 2) == 67` 检查的是 dport——但服务器→客户端
          报文的 dport 是 68（sport 才是 67）→ 永远不匹配。
       修复：不按 dst IP 过滤（单播/广播都收），按【源端口 sport==67】
       识别 DHCP 服务器报文。 */
    if (ip[9] == 17)   /* DHCP OFFER/ACK（单播或广播） */
    {
        const uint8_t *udp = ip + (ip[0] & 0x0F) * 4;
        if (rd16(udp + 0) == 67)               /* sport 67（DHCP 服务器） */
        {
            const uint8_t *dhcp = udp + 8;
            uint32_t rcv_xid = rd32(dhcp + 4);
            uint32_t rcv_yi = rd32(dhcp + 16);
            /* 校验 xid——只处理本会话的 DHCP 报文 */
            if (rcv_xid != 0xCAFE1889u)
            {
                return;
            }
            uint8_t mt = 0;
            uint32_t router = 0;
            uint32_t server_id = 0;
            int avail = (int)(len - (uint16_t)((const uint8_t *)(dhcp)-f));
            int opt_len = avail - 240;
            const uint8_t *o = dhcp + 240;
            int i = 0;
            while (i < opt_len && o[0] != 255)
            {
                if (o[0] == 0) { o++; i++; continue; }
                if (o[0] == 53 && o[1] >= 1) { mt = o[2]; }
                /* 解析 option 3（ROUTER）——网关自动获取 */
                if (o[0] == 3 && o[1] >= 4) { router = rd32(o + 2); }
                /* 解析 option 54（server identifier） */
                if (o[0] == 54 && o[1] >= 4) { server_id = rd32(o + 2); }
                i += 2 + o[1]; o += 2 + o[1];
            }
            if (mt == 2)                         /* OFFER */
            {
                s_offer_yiaddr = rcv_yi;
                if (router != 0)
                {
                    s_gw_ip = router;            /* 网关 = option 3 */
                }
                if (server_id != 0)
                {
                    s_dhcp_server_ip = server_id;
                }
                s_dhcp_offer = 1;
            }
            else if (mt == 5)                    /* ACK */
            {
                s_our_ip = rcv_yi;
                if (router != 0)
                {
                    s_gw_ip = router;
                }
                s_dhcp_ack = 1;
            }
        }
        return;
    }
    if (ip[9] == 6 && dst_ip == s_our_ip && src_ip == s_server_ip)
    {
        const uint8_t *tcp = ip + (ip[0] & 0x0F) * 4;
        if (rd16(tcp + 0) == MQTT_SERVER_PORT && rd16(tcp + 2) == s_local_port)
        {
            s_rx_tcp_cnt++;
            /* flags 直接读 tcp[13]——原实现
               (tcp[13]<<4) 截断后 SYN+ACK/ACK 识别失败 */
            uint8_t fl = tcp[13];
            uint32_t seq = rd32(tcp + 4);
            uint32_t ack = rd32(tcp + 8);
            int hlen = (tcp[12] >> 4) * 4;

            /* 收到服务器任何 TCP 数据即刷新活动时间（保活判定） */
            s_last_activity_ms = rt_tick_get();
            if ((fl & 0x12) == 0x12)             /* SYN+ACK */
            {
                s_server_seq = seq + 1;
                s_server_ack = ack;
                s_tcp_synack = 1;
            }
            else if ((fl & 0x10) == 0x10)        /* ACK */
            {
                s_server_ack = ack;
                if ((fl & 0x08) == 0x08)         /* PSH 数据 */
                {
                    const uint8_t *data = tcp + hlen;
                    int dlen = (int)(len - (uint16_t)((const uint8_t *)(data)-f));
                    /* CONNACK 结构——data[1]=剩余长度(2)、
                       data[2]=ack flags、data[3]=return code（0=成功）——
                       原检查 data[2] 会误判失败为成功 */
                    if (dlen >= 4 && data[0] == 0x20 && data[1] == 2)
                    {
                        if (data[3] == 0)
                        {
                            s_mqtt_connack = 1;
                        }
                        else
                        {
                            rt_kprintf("[MQTT] CONNACK refused rc=%u\r\n",
                                       (unsigned)data[3]);
                        }
                    }
                    else if (dlen >= 2 && data[0] == 0xD0)   /* PINGRESP */
                    {
                        s_ping_resp = 1;
                    }
                    else if (dlen >= 4 && data[0] == 0x40)   /* PUBACK */
                    {
                        s_puback = 1;
                    }
                    else if (dlen >= 2 && data[0] == 0x90)   /* SUBACK */
                    {
                        s_mqtt_suback = 1;
                        /* 打印每个过滤器的订阅返回码（0x80=被拒） */
                        rt_kprintf("[MQTT] SUBACK rc:");
                        for (int i = 4; i < dlen && i < 8; i++)
                        {
                            rt_kprintf(" %02x", data[i]);
                        }
                        rt_kprintf("\r\n");
                    }
                    else if (dlen >= 5 && (data[0] & 0xF0) == 0x30)  /* 下行 PUBLISH */
                    {
                        /* 0x3x rem_len(varint) topic_len topic [pkt_id] payload */
                        int rl = 0, mul = 1, hdr = 1, i;
                        for (i = 1; i < 5 && i < dlen; i++)
                        {
                            rl += (data[i] & 0x7F) * mul;
                            mul *= 128;
                            if ((data[i] & 0x80) == 0) { hdr = i + 1; break; }
                        }
                        if (hdr + 2 <= dlen)
                        {
                            int tl = (data[hdr] << 8) | data[hdr + 1];
                            int plen = dlen - (hdr + 2 + tl);
                            if (tl > 0 && tl < (int)sizeof(s_pub_topic) && plen > 0 &&
                                plen < (int)sizeof(s_cmd_buf) - 1)
                            {
                                memcpy(s_pub_topic, data + hdr + 2, (size_t)tl);
                                s_pub_topic[tl] = 0;
                                memcpy(s_cmd_buf, data + hdr + 2 + tl, (size_t)plen);
                                s_cmd_buf[plen] = 0;
                                s_cmd_flag = 1;
                            }
                        }
                    }
                    /* 任何带 ACK 的包（含 PSH+ACK
                       数据包）都表示对方已收到我们的数据——统一置位
                       s_tcp_ack，避免服务器以 PSH+ACK 确认 PUBLISH 时
                       tcp_send_wait 等待超时误判失败 */
                    s_tcp_ack = 1;
                    /* 收到服务器数据 → 记录待回累积 ACK
                       （原实现从不 ACK——broker 持续重传 CONNACK，实测同
                       seq 重传 4 次；连接长期处于异常，后续 PUBLISH/重连
                       全无响应）。ACK 由主循环发送（RX 回调不做 TX）；
                       同时单调推进 s_server_seq，使后续帧确认号正确
                       PSH+ACK+FIN
                       合并帧序号消耗 = dlen + 1（FIN 占 1 字节），否则
                       服务器端 FIN 永远接不到确认（见 README_14 228.14） */
                    {
                        uint32_t endh = seq + (uint32_t)dlen;
                        if ((fl & 0x01) != 0)
                        {
                            endh += 1;
                        }
                        if (endh > s_server_seq)
                        {
                            s_server_seq = endh;
                        }
                    }
                    s_rx_ack_pending = s_server_seq;
                }
                else
                {
                    s_tcp_ack = 1;               /* 纯 ACK = 数据确认 */
                    /* 收到 FIN 时 ACK 需 +1（FIN 消耗一个
                       序号）——原实现不回 FIN 确认，服务器端持续重传 FIN
                       （实测 0.5s/1s/2s 间隔重传），会话残留影响后续建连 */
                    if ((fl & 0x01) != 0)
                    {
                        s_rx_ack_pending = seq + 1;
                    }
                }
            }
        }
    }
}

/* ====== STA 事件回调 ====== */
static void sta_connected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA CONNECTED to \"%s\" !\r\n", MQTT_SSID);
}
static void sta_connect_fail_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA CONNECT FAILED (ssid \"%s\") !\r\n", MQTT_SSID);
}
static void sta_disconnected_handler(int event, struct rt_wlan_buff *buff, void *parameter)
{
    rt_kprintf("[WIFI] STA DISCONNECTED !\r\n");
}

/* ====== 辅助：查找 WiFi 设备 ====== */
static rt_device_t wifi_find_device(const char *dev_name)
{
    rt_device_t wlan_dev = RT_NULL;
    int retry = 0;

    while (retry < 10)
    {
        wlan_dev = rt_device_find(dev_name);
        if (wlan_dev != RT_NULL)
        {
            rt_kprintf("Found WLAN device: %s\n", wlan_dev->parent.name);
            break;
        }
        retry++;
        rt_thread_mdelay(500);
    }
    return wlan_dev;
}

/* ====== 等待事件（超时返回 -1） ====== */
static int wait_flag(volatile uint8_t *flag, int timeout_ms)
{
    int waited = 0;
    while (!*flag && waited < timeout_ms)
    {
        rt_thread_mdelay(50);
        waited += 50;
    }
    return *flag ? 0 : -1;
}

/* ================================================================
 * 
 * 帧级 MQTT 客户端模块——TCP 重传、连接状态机、keepalive 保活、
 * 断线检测与自动重连（210 轮审核指出的"演示级可靠性"短板补强）。
 * ================================================================ */

/* TCP 发送并等待确认（flag 由 sta_netif_rx 置位），超时重传（最多 3 次）。
   重传必须使用【相同序号】——原实现每次循环都
   s_my_seq += plen，重传包 seq 与首次不同 → 服务器视为乱序丢弃。
   修正：循环外保存基准序号，循环内恢复，仅成功确认后才递增一次。 */
static int tcp_send_wait(uint8_t flags, const uint8_t *payload, int plen,
                         volatile uint8_t *ack_flag, int timeout_ms,
                         int attempts)
{
    uint8_t f[192];
    uint32_t seq = s_my_seq;              /* 基准序号（重传保持一致） */
    for (int retry = 0; retry < attempts; retry++)
    {
        s_my_seq = seq;                   /* 重传恢复序号 */
        int total = build_tcp_frame(f, flags, s_my_seq, s_server_seq,
                                    payload, plen);
        sta_send(f, (uint16_t)total);
        if (wait_flag(ack_flag, timeout_ms) == 0)
        {
            if (payload != NULL && plen > 0)
            {
                s_my_seq += (uint32_t)plen;   /* 仅成功确认后递增一次 */
            }
            return 0;
        }
    }
    return -1;
}

/* TCP 三次握手（SYN→SYN-ACK→ACK），失败返回 -1 */
static int mqtt_tcp_connect(void)
{
    uint8_t f[64];
    int total;

    s_tcp_synack = 0;
    /* 2s→8s 等待 + ARP 广播刷新——
       AP 省电缓存只在 STA 有上行广播时投递积压的下行单播；配合服务器
       SYN-ACK 1s/3s/6s 重传，8s 内必收到（详见 README_14 228.17） */
    total = build_tcp_frame(f, 0x02, s_my_seq, 0, NULL, 0);   /* SYN */
    sta_send(f, (uint16_t)total);
    int waited = 0;
    while (!s_tcp_synack && waited < 8000)
    {
        rt_thread_mdelay(250);
        waited += 250;
        if (waited == 1500 || waited == 3500 || waited == 6000)
        {
            send_arp_request(s_gw_ip);   /* 上行广播 → AP 投递缓存的 SYN-ACK */
        }
    }
    if (!s_tcp_synack)
    {
        return -1;
    }
    s_my_seq = s_server_ack;                   /* 本地 seq = 服务器确认号 */
    total = build_tcp_frame(f, 0x10, s_my_seq, s_server_seq, NULL, 0); /* ACK */
    sta_send(f, (uint16_t)total);
    return 0;
}

/* MQTT CONNECT（重试 3 次等 CONNACK） */
static int mqtt_connect_session(void)
{
    uint8_t mq[80];
    int mlen = mqtt_build_connect(mq);

    s_mqtt_connack = 0;
    /* 单次 CONNECT——失败下一周期重来 */
    for (int round = 0; round < 1 && !s_mqtt_connack; round++)
    {
        s_mqtt_connack = 0;
        if (tcp_send_wait(0x18, mq, mlen, &s_mqtt_connack, 5000, 1) == 0)
        {
            return 0;
        }
    }
    return -1;
}

/* 发布（PSH+ACK，等 TCP ACK 确认，失败返回 -1 触发重连）。
   长连接第 3 条发布起无 ACK——AP 省电
   缓存会扣住【长连接期间】的下行确认（HTTP 短连接版每轮新建连接在 SYN
   阶段有 ARP 刷新，故不受影响；长连接仅建连时刷一次 → 发布重传是单播、
   刷不开缓存 → 15s 重传全无确认，服务器仅入库前 2 条）。
   修复：每次发布重试前先发一次 ARP 广播（上行广播 → AP 投递积压的
   下行），3s 等待窗口内迟到的 ACK 即到达；同序号重传语义不变。 */
static int mqtt_publish_data(const char *topic, const char *payload)
{
    uint8_t mq[160];
    int plen = mqtt_build_publish(mq, topic, payload);

    /* QoS0 上报：等 broker TCP ACK（ThingsCloud 接入层不支持 QoS1
       上报——实测无 PUBACK 且最终断连，故回退 QoS0，与私有服务器同模式） */
    s_tcp_ack = 0;
    for (int retry = 0; retry < 5; retry++)
    {
        send_arp_request(s_gw_ip);        /* 上行广播刷新 AP 缓存 */
        if (tcp_send_wait(0x18, mq, plen, &s_tcp_ack, 3000, 1) == 0)
        {
            return 0;
        }
    }
    return -1;
}

/* keepalive：PINGREQ 等 PINGRESP（60s 无活动触发） */
static int mqtt_ping(void)
{
    static const uint8_t ping[2] = {0xC0, 0x00};   /* PINGREQ */
    s_ping_resp = 0;
    if (tcp_send_wait(0x18, ping, 2, &s_ping_resp, 5000, 2) != 0)
    {
        rt_kprintf("[MQTT] PING no response\r\n");
        return -1;
    }
    return 0;
}

/* 断线检测：超过 ACTIVITY_TIMEOUT_MS 无服务器数据 → PING 探活 →
   无响应 → 判定断线，状态复位（触发重连） */
static void mqtt_keepalive_check(void)
{
    if (s_mqtt_state != MQTT_STATE_CONNECTED)
    {
        return;
    }
    if ((rt_tick_get() - s_last_activity_ms) < ACTIVITY_TIMEOUT_MS)
    {
        return;
    }
    rt_kprintf("[MQTT] idle %u ms, PING\r\n",
               (unsigned)(rt_tick_get() - s_last_activity_ms));
    if (mqtt_ping() != 0)
    {
        rt_kprintf("[MQTT] link lost, reconnect...\r\n");
        s_mqtt_state = MQTT_STATE_DISCONNECTED;
    }
}

/* 建立/恢复连接（TCP + MQTT），成功返回 0 */
static int mqtt_establish(void)
{
    if (mqtt_tcp_connect() != 0)
    {
        return -1;
    }
    rt_kprintf("[MQTT] TCP connected to %u.%u.%u.%u:%u\r\n",
               (unsigned)((s_server_ip >> 24) & 0xFF),
               (unsigned)((s_server_ip >> 16) & 0xFF),
               (unsigned)((s_server_ip >> 8) & 0xFF),
               (unsigned)(s_server_ip & 0xFF),
               MQTT_SERVER_PORT);
    if (mqtt_connect_session() != 0)
    {
        return -1;
    }
    rt_kprintf("[MQTT] MQTT connected (keepalive %d s)\r\n", MQTT_KEEPALIVE_SEC);
    s_last_activity_ms = rt_tick_get();
    /* 订阅命令主题（SUBSCRIBE→SUBACK，等 broker 下发通道就绪） */
    {
        /* 一次 SUBSCRIBE 订阅两个下发主题：attributes/push + command/send/+ */
        uint8_t sp[96];
        int slen = 0;
        const char *f1 = "attributes/push";
        const char *f2 = MQTT_CMD_TOPIC;
        int l1 = (int)strlen(f1), l2 = (int)strlen(f2);
        int rem = 2 + (2 + l1 + 1) + (2 + l2 + 1);
        sp[slen++] = 0x82;                       /* SUBSCRIBE */
        sp[slen++] = (uint8_t)rem;
        sp[slen++] = 0x00; sp[slen++] = 0x01;    /* packet id */
        sp[slen++] = (uint8_t)(l1 >> 8); sp[slen++] = (uint8_t)l1;
        memcpy(sp + slen, f1, (size_t)l1); slen += l1;
        sp[slen++] = 0x00;                       /* QoS0 */
        sp[slen++] = (uint8_t)(l2 >> 8); sp[slen++] = (uint8_t)l2;
        memcpy(sp + slen, f2, (size_t)l2); slen += l2;
        sp[slen++] = 0x00;                       /* QoS0 */
        s_mqtt_suback = 0;
        if (tcp_send_wait(0x18, sp, slen, &s_mqtt_suback, 5000, 2) == 0)
        {
            rt_kprintf("[MQTT] subscribed: \"attributes/push\" + \"%s\"\r\n", f2);
        }
        else
        {
            rt_kprintf("[MQTT] subscribe failed (no SUBACK)\r\n");
        }
    }
    return 0;
}

/* ====== 主流程 ====== */
/* ====== 网络引导（DHCP+ARP）与状态复位 ====== */

/* 复位全部网络/TCP/MQTT 状态（重引导前调用）；s_local_port 换新避免
   服务器侧旧连接 4 元组残留（复用 s_my_seq/s_local_port 独立于复位） */
static void mqtt_reset_net_state(void)
{
    s_our_ip = 0; s_gw_ip = 0;
    memset(s_gw_mac, 0, sizeof(s_gw_mac));
    s_offer_yiaddr = 0; s_dhcp_server_ip = 0;
    s_dhcp_offer = 0; s_dhcp_ack = 0; s_arp_reply = 0;
    s_tcp_synack = 0; s_mqtt_connack = 0; s_tcp_ack = 0; s_ping_resp = 0;
    s_puback = 0;
    s_mqtt_suback = 0; s_cmd_flag = 0;
    s_server_seq = 0; s_server_ack = 0;
    s_mqtt_state = MQTT_STATE_DISCONNECTED;
    s_rx_ack_pending = 0;
    s_pub_fails = 0;
    s_connect_backoff_ms = 0;
    s_next_connect_ms = 0;
    s_my_seq += 0x10000;                 /* 会话序号前进 */
    s_local_port += 0x100;
    s_last_activity_ms = 0;
    s_last_pub_ms = 0;                   /* 数据周期从头算（立即出数据） */
}

/* DHCP（DISCOVER→OFFER→REQUEST→ACK，最多 5 轮）→ 网关兜底 → ARP 解析网关
   MAC。成功返回 0；失败返回 -1（调用方决定停止或重试——重引导路径重试） */
static int mqtt_bootstrap(void)
{
    for (int round = 0; round < 5 && s_our_ip == 0; round++)
    {
        s_dhcp_offer = 0; s_dhcp_ack = 0;
        rt_thread_mdelay(3000);
        send_dhcp_pkt(1, 0xCAFE1889u, 0, 0);            /* DISCOVER */
        if (wait_flag(&s_dhcp_offer, 2000) != 0)
        {
            continue;
        }
        /* REQUEST 的 option 54 用 OFFER 的
           server identifier（RFC 2131），无则回退网关 IP */
        send_dhcp_pkt(3, 0xCAFE1889u, s_offer_yiaddr,
                      s_dhcp_server_ip ? s_dhcp_server_ip : s_gw_ip);
        if (wait_flag(&s_dhcp_ack, 2000) != 0)
        {
            continue;
        }
        rt_kprintf("[MQTT] DHCP ACK ip=%u.%u.%u.%u\r\n",
                   (unsigned)((s_our_ip >> 24) & 0xFF),
                   (unsigned)((s_our_ip >> 16) & 0xFF),
                   (unsigned)((s_our_ip >> 8) & 0xFF),
                   (unsigned)(s_our_ip & 0xFF));
    }
    /* DHCP 失败后的兜底网关宏化 + 门控——置 0 表示
       DHCP 失败即失败（返回 -1 由调用方处理，不再死循环停板） */
    if (s_our_ip == 0)
    {
        if (MQTT_FALLBACK_GW_IP == 0)
        {
            rt_kprintf("[MQTT] DHCP failed, no fallback gw\r\n");
            return -1;
        }
        rt_kprintf("[MQTT] DHCP failed, use fallback ip/gw\r\n");
        s_our_ip = 0x0A0A0065u;                    /* 10.10.0.101 兜底 */
    }
    if (s_gw_ip == 0)
    {
        if (MQTT_FALLBACK_GW_IP == 0)
        {
            rt_kprintf("[MQTT] no gateway resolved\r\n");
            return -1;
        }
        s_gw_ip = MQTT_FALLBACK_GW_IP;
    }

    /* ARP 解析网关 MAC */
    for (int round = 0; round < 5 && !s_arp_reply; round++)
    {
        s_arp_reply = 0;
        send_arp_request(s_gw_ip);
        if (wait_flag(&s_arp_reply, 1000) != 0)
        {
            continue;
        }
    }
    /* ARP 失败返回 -1——带全 0 网关 MAC 发 TCP
       （DA=00:00:00:00:00:00）必然不通 */
    if (!s_arp_reply)
    {
        rt_kprintf("[MQTT] ARP gw failed\r\n");
        return -1;
    }
    return 0;
}

/* ===== IoT_wsn_06 工具：在 JSON 文本中查找 "key":数值（教学级解析，
   支持前导空格与 true/false 布尔值；字段名大小写敏感） ===== */
static int json_find_int(const char *json, const char *key)
{
    const char *p = strstr(json, key);
    if (p == RT_NULL)
    {
        return -1;
    }
    p += strlen(key);
    while (*p == ' ')
    {
        p++;
    }
    if (strncmp(p, "true", 4) == 0)
    {
        return 1;
    }
    if (strncmp(p, "false", 5) == 0)
    {
        return 0;
    }
    int v = 0;
    int neg = 0;
    if (*p == '-')
    {
        neg = 1;
        p++;
    }
    if (*p < '0' || *p > '9')
    {
        return -1;
    }
    while (*p >= '0' && *p <= '9')
    {
        v = v * 10 + (*p - '0');
        p++;
    }
    return neg ? -v : v;
}

int main(void)
{
    rt_device_t wlan_dev;

    rt_kprintf("Initializing WiFi hardware...\n");
    rt_kprintf("IoT_wsn_06: cloud data processing & control (ThingsCloud)\n");

    /* IoT_wsn_06：反向控制执行器初始化（低电平点亮，同 01_blink 接线） */
    rt_pin_mode(CTRL_LED_PIN, PIN_MODE_OUTPUT);
    rt_pin_write(CTRL_LED_PIN, 1);          /* 上电默认熄灭 */

    /* 1. 查找 WiFi 设备 + 本机 MAC */
    wlan_dev = wifi_find_device(RT_WLAN_DEVICE_STA_NAME);
    if (wlan_dev == RT_NULL)
    {
        rt_kprintf("Error: WLAN device not found!\n");
        while (1) { rt_thread_mdelay(1000); }
    }
    // esp_wifi_get_mac(WIFI_IF_STA, s_our_mac);

    /* 2. 设置 Station 模式 + 注册回调 */
    rt_thread_mdelay(1000);
    rt_kprintf("Setting mode STATION for device: %s\n", wlan_dev->parent.name);
    rt_wlan_set_mode(wlan_dev->parent.name, RT_WLAN_STATION);
    /* 关闭 STA WiFi 省电——本项目从未调用 esp_wifi_set_ps，
       IDF 默认 WIFI_PS_MIN_MODEM（modem-sleep）。实测每次连接约 4s 后
       "下行全丢"（SYN-ACK/CONNACK/ACK 收不到；上行 esp_wifi_internal_tx
       仍正常）——省电期间 AP 缓存下行帧、TIM/PS-poll 交互处理不当即表现为
       下行黑洞，且持续时间远大于重试窗口。WIFI_PS_NONE 保证下行一直可达 */
    esp_err_t pserr = esp_wifi_set_ps(WIFI_PS_NONE);
    if (pserr != ESP_OK)
    {
        rt_kprintf("[WIFI] esp_wifi_set_ps failed: 0x%x\r\n", (unsigned)pserr);
    }
    else
    {
        rt_kprintf("[WIFI] power save disabled (WIFI_PS_NONE)\r\n");
    }
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED, sta_connected_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_CONNECTED_FAIL, sta_connect_fail_handler, RT_NULL);
    rt_wlan_register_event_handler(RT_WLAN_EVT_STA_DISCONNECTED, sta_disconnected_handler, RT_NULL);

    /* 3. 连接热点（审核修复：失败重试 5 次，仍失败则停止——
       原实现失败后仍走 DHCP/TCP，兜底地址在外部网段不可用必然失败） */
    rt_kprintf("[WIFI] Connecting to \"%s\" ...\r\n", MQTT_SSID);
    rt_err_t cerr = rt_wlan_connect(MQTT_SSID, MQTT_PASSWORD);
    if (cerr != RT_EOK)
    {
        rt_kprintf("[WIFI] rt_wlan_connect failed! error: %d, retry...\r\n", (int)cerr);
        for (int w = 0; w < 5 && cerr != RT_EOK; w++)
        {
            rt_thread_mdelay(3000);
            cerr = rt_wlan_connect(MQTT_SSID, MQTT_PASSWORD);
            rt_kprintf("[WIFI] retry %d -> %d\r\n", w + 1, (int)cerr);
        }
        if (cerr != RT_EOK)
        {
            rt_kprintf("[WIFI] connect failed, stop\r\n");
            while (1) { rt_thread_mdelay(1000); }
        }
    }

    /* 4. DHCP + ARP 引导（提取为函数，停摆时可从 IP 获取阶段重跑） */
    if (mqtt_bootstrap() != 0)
    {
        rt_kprintf("[MQTT] bootstrap failed, stop\r\n");
        while (1) { rt_thread_mdelay(1000); }
    }

    /* 状态机主循环——
       DISCONNECTED → 建立连接（TCP+MQTT，失败 3s 重试）
       → CONNECTED：周期发布 + keepalive 保活 + 断线检测重连 */
    /* 初始本地端口随启动时刻变化——复位后端口回到
       初始值会复用服务器遗留连接的 4 元组（实测重启后的 SYN 收到
       的是 fl=0x10 纯 ACK 而非 SYN-ACK） */
    s_local_port = (uint16_t)(0x4000 + ((uint16_t)rt_tick_get() & 0x2FFF));
    dht11_calibrate();                  /* DHT11 忙等校准（启动时一次） */
    rt_kprintf("[MQTT] engine start (ThingsCloud, report=\"%s\")\r\n", MQTT_TOPIC);
    while (1)
    {
        /* STA TX 停摆（2 次发布无确认）后置位——
           从 DHCP 获取 IP 开始重跑网络流程（保留 WiFi 关联；连续 3 次
           引导失败自动重连 WiFi 再试） */
        if (s_need_bootstrap)
        {
            rt_kprintf("[MQTT] re-bootstrap: reset net state, DHCP->ARP flow\r\n");
            mqtt_reset_net_state();
            if (mqtt_bootstrap() != 0)
            {
                s_bootstrap_fails++;
                if (s_bootstrap_fails >= 3)
                {
                    rt_kprintf("[MQTT] bootstrap fail %u, reconnect WiFi and retry\r\n",
                               (unsigned)s_bootstrap_fails);
                    rt_wlan_disconnect();
                    rt_thread_mdelay(1000);
                    rt_wlan_connect(MQTT_SSID, MQTT_PASSWORD);
                    rt_thread_mdelay(3000);
                    s_bootstrap_fails = 0;
                }
                else
                {
                    rt_thread_mdelay(3000);
                }
                continue;
            }
            s_need_bootstrap = 0;
            s_bootstrap_fails = 0;
            rt_kprintf("[MQTT] re-bootstrap OK, resume publishing\r\n");
        }

        /* ①每周期(5s)生成数据（DHT11 采集或
           诊断模式固定 30,50）→ ②有数据才建立连接（单次 SYN+CONNECT）
           → ③发送 → 保持长连接；失败/停摆走重引导或退避重连 */
        char payload[64] = {0};   /* JSON 约 33 字节——32 字节缓冲曾截断导致平台解析失败 */
        int have_data = 0;

        /* ① 数据生成（采集到数据才是连接/发送的触发条件） */
        /* IoT_wsn_06：上报周期运行时可调（s_pub_period_ms）；privacy=2
           撤回同意后停止采集上报（s_force_pub 保证最后一条回执仍发出） */
        if ((s_privacy_mode != 2u || s_force_pub) &&
            (s_force_pub || (rt_tick_get() - s_last_pub_ms) >= s_pub_period_ms))
        {
#if MQTT_DHT11_ENABLED
            int temp = 0, humi = 0;
            if (dht11_sample(&temp, &humi) == 0)
            {
                rt_kprintf("[MQTT] DHT11 ok: temp=%d humi=%d%%\r\n", temp, humi);
                /* DHT11 规格为湿度 20-90%、温度 0-50℃，超出即提示
                   （裸值原样发布，不缩放） */
                if (humi < 20 || humi > 90 || temp < 0 || temp > 50)
                {
                    rt_kprintf("[MQTT] DHT11 WARN: out of spec (20-90%%, 0-50C) "
                               "h=%d%% t=%dC\r\n", humi, temp);
                }
                rt_snprintf(payload, sizeof(payload),
                            "{\"temperature\":%d,\"humidity\":%d,\"led\":%d,\"privacy\":%d}",
                            temp, humi, (int)s_led_state, (int)s_privacy_mode);
                have_data = 1;
            }
            else
            {
                rt_kprintf("[MQTT] DHT11 read fail\r\n");
            }
#else
            rt_snprintf(payload, sizeof(payload),
                        "{\"temperature\":30,\"humidity\":50,\"led\":%d,\"privacy\":%d}",
                        (int)s_led_state, (int)s_privacy_mode);
            have_data = 1;
#endif
            s_last_pub_ms = rt_tick_get();
            s_force_pub = 0;    /* 强制回执消费一次即清除 */
        }

        /* ② 有采集数据且空闲 → 建立短会话连接（单次尝试；失败按指数退避，
           避免"1 秒 1 连"把 CC/防火墙计数器打爆、也留时间给黑名单过期） */
        if (have_data && s_mqtt_state == MQTT_STATE_DISCONNECTED)
        {
            if ((int32_t)(rt_tick_get() - s_next_connect_ms) >= 0)
            {
                s_local_port += 0x100;
                s_my_seq += 0x100;
                rt_kprintf("[MQTT] data ready, connecting (port %u)...\r\n",
                           (unsigned)s_local_port);
                if (mqtt_establish() == 0)
                {
                    s_mqtt_state = MQTT_STATE_CONNECTED;
                    s_connect_backoff_ms = 0;
                    s_session_msgs = 0;
                }
                else
                {
                    s_connect_backoff_ms = (s_connect_backoff_ms == 0) ? 1000
                                          : ((s_connect_backoff_ms >= 30000) ? 30000
                                             : (uint16_t)(s_connect_backoff_ms * 2));
                    s_next_connect_ms = rt_tick_get() + s_connect_backoff_ms;
                    rt_kprintf("[MQTT] connect fail, backoff %u ms\r\n",
                               (unsigned)s_connect_backoff_ms);
                    s_mqtt_state = MQTT_STATE_DISCONNECTED;
                    continue;
                }
            }
        }

        /* ③ 已连接且有数据 → 发布一条 */
        if (have_data && s_mqtt_state == MQTT_STATE_CONNECTED)
        {
            int pres = mqtt_publish_data(MQTT_TOPIC, payload);
            if (pres != 0)
            {
                /* 注释掉"断开重连"
                   ——AP 缓存问题的根治（228.17：8s 等待 + ARP 广播刷缓存）后
                   "2 条后停摆/无确认"已基本消失（19:06 HTTPS 实测 8/8 一次成
                   功、零停摆），主动断开重引导不再需要。保留失败打印，连接
                   持续使用、失败由下方退出机制与退避重试兜底 */
                s_pub_fails++;
                /* 连续 2 次发布无确认 →
                   断开 TCP/MQTT 连接并重引导（从 DHCP 重新开始）——
                   注释掉断开重连
                if (s_pub_fails >= 2)
                {
                    rt_kprintf("[MQTT] STA TX stall (%u no-ACK), disconnect & re-bootstrap\r\n",
                               (unsigned)s_pub_fails);
                    s_pub_fails = 0;
                    s_mqtt_state = MQTT_STATE_DISCONNECTED;
                    s_need_bootstrap = 1;
                    continue;
                }
                */
                rt_kprintf("[MQTT] publish no-ACK(%u), keep connection (data likely lost)\r\n",
                           (unsigned)s_pub_fails);
            }
            else
            {
                s_pub_fails = 0;
                s_session_msgs++;
                rt_kprintf("[MQTT] sent \"%s\" payload=%s\r\n", MQTT_TOPIC, payload);
                /* 发满 2 条主动断开并
                   重引导（规避固件 TX 停摆窗口）——注释掉断开重连
                if (s_session_msgs >= 2)
                {
                    rt_kprintf("[MQTT] session 2 msgs done, re-bootstrap\r\n");
                    s_mqtt_state = MQTT_STATE_DISCONNECTED;
                    s_need_bootstrap = 1;
                    continue;
                }
                */
            }
        }

        /* keepalive——【停用】：下行黑洞场景下 PING 判死会误触发重连死循环
           （10:53 实证：数据全送达、仅 ACK 丢失时 keepalive 却判线死）；
           broker 侧 keepalive 由每 5s 的 PUBLISH 满足，不会踢连接 */
        /* mqtt_keepalive_check(); */

        /* 下行命令：服务器 PUBLISH 到 MQTT_CMD_TOPIC 的内容 → msh 执行 */
        if (s_cmd_flag)
        {
            s_cmd_flag = 0;
            rt_kprintf("[TC-DOWN] topic=\"%s\" payload=\"%s\"\r\n",
                       s_pub_topic, s_cmd_buf);
            {
                extern int msh_exec(char *cmd, rt_size_t length);
                char cmd[100];
                char *p = strstr(s_cmd_buf, "\"cmd\":\"");
                int n = 0;
                if (p)
                {
                    /* 命令下发 JSON：提取 "cmd":"..." 字段内容执行 */
                    p += 7;
                    while (*p && *p != '\"' && n < (int)sizeof(cmd) - 1)
                    {
                        cmd[n++] = *p++;
                    }
                    cmd[n] = 0;
                    rt_kprintf("[TC-DOWN] exec cmd: \"%s\"\r\n", cmd);
                    msh_exec(cmd, (rt_size_t)n);
                }
                else if (s_cmd_buf[0] != '{')
                {
                    /* 纯文本 payload：整条作为 msh 命令执行 */
                    msh_exec(s_cmd_buf, (rt_size_t)strlen(s_cmd_buf));
                }
                else
                {
                    /* ===== IoT_wsn_06 反向控制业务层（attributes/push 属性下发）=====
                     * 解析 {"led":0/1} / {"report_period":秒} / {"privacy_mode":0/1/2}
                     * 执行 → 置 s_force_pub 立即回执（下发→执行→回执闭环） */
                    int led = json_find_int(s_cmd_buf, "\"led\":");
                    if (led >= 0)
                    {
                        s_led_state = (uint8_t)(led ? 1 : 0);
                        rt_pin_write(CTRL_LED_PIN, s_led_state ? 0 : 1);  /* 低电平点亮 */
                        rt_kprintf("[CTRL] led -> %d (GPIO%d)\r\n",
                                   (int)s_led_state, CTRL_LED_PIN);
                        s_force_pub = 1;
                    }

                    int period = json_find_int(s_cmd_buf, "\"report_period\":");
                    if (period > 0)
                    {
                        if (period > 60) { period = 60; }   /* 1~60s 限幅 */
                        s_pub_period_ms = (uint32_t)period * 1000u;
                        rt_kprintf("[CTRL] report period -> %us\r\n", (unsigned)period);
                        s_force_pub = 1;
                    }

                    int priv = json_find_int(s_cmd_buf, "\"privacy_mode\":");
                    if (priv >= 0)
                    {
                        s_privacy_mode = (uint8_t)((priv > 2) ? 2 : priv);
                        if (s_privacy_mode == 1 && s_pub_period_ms < 30000u)
                        {
                            s_pub_period_ms = 30000u;      /* 脱敏：至少 30s 一报 */
                        }
                        rt_kprintf("[CTRL] privacy mode -> %d (0=normal 1=minimize 2=stop)\r\n",
                                   (int)s_privacy_mode);
                        s_force_pub = 1;
                    }
                }
            }
        }

        /* 回 TCP ACK（收到服务器数据后置位） */
        if (s_rx_ack_pending != 0)
        {
            uint8_t af[54];
            sta_send(af, (uint16_t)build_tcp_frame(
                        af, 0x10, s_my_seq, s_rx_ack_pending, NULL, 0));
            s_rx_ack_pending = 0;
        }

        rt_thread_mdelay(20);
    }

    return 0;
}
