#ifndef RT_CONFIG_H__
#define RT_CONFIG_H__

/* RT-Thread Kernel */

/* klibc options */

/* rt_vsnprintf options */

/* end of rt_vsnprintf options */

/* rt_vsscanf options */

/* end of rt_vsscanf options */

/* rt_memset options */

/* end of rt_memset options */

/* rt_memcpy options */

/* end of rt_memcpy options */

/* rt_memmove options */

/* end of rt_memmove options */

/* rt_memcmp options */

/* end of rt_memcmp options */

/* rt_strstr options */

/* end of rt_strstr options */

/* rt_strcasecmp options */

/* end of rt_strcasecmp options */

/* rt_strncpy options */

/* end of rt_strncpy options */

/* rt_strcpy options */

/* end of rt_strcpy options */

/* rt_strncmp options */

/* end of rt_strncmp options */

/* rt_strcmp options */

/* end of rt_strcmp options */

/* rt_strlen options */

/* end of rt_strlen options */

/* rt_strnlen options */

/* end of rt_strnlen options */
/* end of klibc options */
#define RT_NAME_MAX 8
#define RT_CPUS_NR 1
#define RT_ALIGN_SIZE 8
#define RT_THREAD_PRIORITY_32
#define RT_THREAD_PRIORITY_MAX 32
#define RT_TICK_PER_SECOND 1000
#define RT_USING_OVERFLOW_CHECK
#define RT_USING_HOOK
#define RT_HOOK_USING_FUNC_PTR
#define RT_USING_IDLE_HOOK
#define RT_IDLE_HOOK_LIST_SIZE 4
#define IDLE_THREAD_STACK_SIZE 256
#define RT_USING_TIMER_SOFT
#define RT_TIMER_THREAD_PRIO 4
#define RT_TIMER_THREAD_STACK_SIZE 8192   /* 第63轮恢复：menuconfig 重置回 512；WiFi 初始化需要大栈（README 10.5） */

/* kservice options */

/* end of kservice options */
#define RT_USING_DEBUG
#define RT_DEBUGING_ASSERT
#define RT_DEBUGING_COLOR
#define RT_DEBUGING_CONTEXT

/* Inter-Thread communication */

#define RT_USING_SEMAPHORE
#define RT_USING_MUTEX
#define RT_USING_EVENT
#define RT_USING_MAILBOX
#define RT_USING_MESSAGEQUEUE
/* end of Inter-Thread communication */

/* Memory Management */

#define RT_USING_MEMPOOL
#define RT_USING_SMALL_MEM
#define RT_USING_SMALL_MEM_AS_HEAP
#define RT_USING_HEAP
/* end of Memory Management */
#define RT_USING_DEVICE
#define RT_USING_CONSOLE
#define RT_CONSOLEBUF_SIZE 128
#define RT_CONSOLE_DEVICE_NAME "uart0"
#define RT_VER_NUM 0x50201
#define RT_BACKTRACE_LEVEL_MAX_NR 32
/* end of RT-Thread Kernel */

/* RT-Thread Components */

#define RT_USING_COMPONENTS_INIT
#define RT_USING_USER_MAIN
#define RT_MAIN_THREAD_STACK_SIZE 16384  /* 第63轮恢复：menuconfig 重置回 2048；main 跑完整 WiFi/NVS 初始化需大栈（README 10.5） */
#define RT_MAIN_THREAD_PRIORITY 10
#define RT_USING_MSH
#define RT_USING_FINSH
#define FINSH_USING_MSH
#define FINSH_THREAD_NAME "tshell"
#define FINSH_THREAD_PRIORITY 20
#define FINSH_THREAD_STACK_SIZE 4096
#define FINSH_USING_HISTORY
#define FINSH_HISTORY_LINES 5
#define FINSH_USING_SYMTAB
#define FINSH_CMD_SIZE 80
#define MSH_USING_BUILT_IN_COMMANDS
#define FINSH_USING_DESCRIPTION
#define FINSH_ARG_MAX 10
#define FINSH_USING_OPTION_COMPLETION

/* DFS: device virtual file system */

#define RT_USING_DFS
#define DFS_USING_POSIX
#define DFS_USING_WORKDIR
#define DFS_FD_MAX 16
#define RT_USING_DFS_V1
#define DFS_FILESYSTEMS_MAX 4
#define DFS_FILESYSTEM_TYPES_MAX 4
#define RT_USING_DFS_DEVFS
/* end of DFS: device virtual file system */

/* Device Drivers */

#define RT_USING_DEVICE_IPC
#define RT_UNAMED_PIPE_NUMBER 64
#define RT_USING_SERIAL
#define RT_USING_SERIAL_V1
#define RT_SERIAL_USING_DMA
#define RT_SERIAL_RB_BUFSZ 64
#define RT_USING_SPI
#define RT_USING_WIFI
#define RT_WLAN_DEVICE_STA_NAME "wlan0"
#define RT_WLAN_DEVICE_AP_NAME "wlan1"
#define RT_WLAN_SSID_MAX_LENGTH 32
#define RT_WLAN_PASSWORD_MAX_LENGTH 32
#define RT_WLAN_DEV_EVENT_NUM 2
#define RT_WLAN_MANAGE_ENABLE
#define RT_WLAN_SCAN_WAIT_MS 10000
#define RT_WLAN_CONNECT_WAIT_MS 10000
#define RT_WLAN_SCAN_SORT
#define RT_WLAN_MSH_CMD_ENABLE
#define RT_WLAN_JOIN_SCAN_BY_MGNT
/* 第63轮恢复：RT_WLAN_AUTO_CONNECT_ENABLE 使 dev_wlan_mgnt.c 引用 rt_work_submit（auto connect
   定时任务），而 RT_USING_SYSTEM_WORKQUEUE 未开 → 链接失败。恢复为不编译（第74节状态）。 */
// #define RT_WLAN_AUTO_CONNECT_ENABLE
// #define AUTO_CONNECTION_PERIOD_MS 2000
#define RT_WLAN_CFG_ENABLE
#define RT_WLAN_CFG_INFO_MAX 3
#define RT_WLAN_PROT_ENABLE
#define RT_WLAN_PROT_NAME_LEN 8
#define RT_WLAN_PROT_MAX 2
#define RT_WLAN_DEFAULT_PROT "lwip"
/* 第63轮恢复（menuconfig 回退）：RT_WLAN_PROT_LWIP_ENABLE 使 dev_wlan_lwip.c 进入构建，
   它引用 lwip 的 ipaddr_ntoa 等符号；menuconfig 后 lwip 配置不完整 → 链接失败。
   恢复为不编译（第74节状态）。 */
// #define RT_WLAN_PROT_LWIP_ENABLE
// #define RT_WLAN_PROT_LWIP_NAME "lwip"
/* 第63轮恢复：RT_WLAN_WORK_THREAD_ENABLE 使 dev_wlan_mgnt.c 引用 rt_work_submit，
   而 RT_USING_SYSTEM_WORKQUEUE 未开（workqueue.c 不提供该符号）→ 链接失败。
   恢复为不编译（第74节状态）。 */
// #define RT_WLAN_WORK_THREAD_ENABLE
// #define RT_WLAN_WORKQUEUE_THREAD_NAME "wlan"
// #define RT_WLAN_WORKQUEUE_THREAD_SIZE 2048
// #define RT_WLAN_WORKQUEUE_THREAD_PRIO 15
#define RT_USING_PIN
/* 第206轮：启用 ADC 设备框架——drv_adc.c 编译（adc1 设备注册），
   mqtt 应用采集 RP-C18.3 压力传感器（ADC1 通道 0，GPIO0） */
#define RT_USING_ADC
/* IoT_wsn_02 传感器实验：启用官方 PWM 设备框架——官方 rt_pwm_* 接口本体
   （components/drivers/misc/rt_drv_pwm.c）参与编译；舵机驱动在应用目录
   IoT_wsn_02 内经官方 rt_device_pwm_register() 注册 "servo" 设备（GPIO15），
   BSP 的 drv_pwm.c（"pwm" 设备，GPIO22）闲置不用、一字未改 */
#define RT_USING_PWM
/* end of Device Drivers */

/* C/C++ and POSIX layer */

/* ISO-ANSI C layer */

/* Timezone and Daylight Saving Time */

#define RT_LIBC_USING_LIGHT_TZ_DST
#define RT_LIBC_TZ_DEFAULT_HOUR 8
#define RT_LIBC_TZ_DEFAULT_MIN 0
#define RT_LIBC_TZ_DEFAULT_SEC 0
/* end of Timezone and Daylight Saving Time */
/* end of ISO-ANSI C layer */

/* POSIX (Portable Operating System Interface) layer */

#define RT_USING_POSIX_FS

/* Interprocess Communication (IPC) */


/* Socket is in the 'Network' category */

/* end of Interprocess Communication (IPC) */
/* end of POSIX (Portable Operating System Interface) layer */
/* end of C/C++ and POSIX layer */

/* Network */

/* 第63轮恢复（menuconfig 回退）：以下 Network 段由 menuconfig 开启 RT_USING_LWIP 引入。
   RT-Thread lwip 组件 + esp_netif(ESP-IDF lwIP API) 均按 ESP-IDF lwIP 编写，与工程不兼容，
   且当前 PHY 未通、WiFi 未连接，网络层无用。注释恢复第74节可编译状态。
   待 WiFi 连通后再经 menuconfig 开启并适配。 */
// #define NETDEV_USING_PING
// #define RT_USING_LWIP
// #define RT_USING_LWIP212
// #define RT_USING_LWIP_VER_NUM 0x20102
// #define RT_LWIP_MEM_ALIGNMENT 4
// #define RT_LWIP_IGMP
// #define RT_LWIP_ICMP
// #define RT_LWIP_DNS
// #define RT_LWIP_DHCP
// #define IP_SOF_BROADCAST 1
// #define IP_SOF_BROADCAST_RECV 1

/* Static IPv4 Address */

// #define RT_LWIP_IPADDR "192.168.1.30"
// #define RT_LWIP_GWADDR "192.168.1.1"
// #define RT_LWIP_MSKADDR "255.255.255.0"
/* end of Static IPv4 Address */
// #define RT_LWIP_UDP
// #define RT_LWIP_TCP
// #define RT_LWIP_RAW
// #define RT_MEMP_NUM_NETCONN 8
// #define RT_LWIP_PBUF_NUM 16
// #define RT_LWIP_RAW_PCB_NUM 4
// #define RT_LWIP_UDP_PCB_NUM 4
// #define RT_LWIP_TCP_PCB_NUM 4
// #define RT_LWIP_TCP_SEG_NUM 40
// #define RT_LWIP_TCP_SND_BUF 8196
// #define RT_LWIP_TCP_WND 8196
// #define RT_LWIP_TCPTHREAD_PRIORITY 10
// #define RT_LWIP_TCPTHREAD_MBOX_SIZE 8
// #define RT_LWIP_TCPTHREAD_STACKSIZE 1024
// #define RT_LWIP_ETHTHREAD_PRIORITY 12
// #define RT_LWIP_ETHTHREAD_STACKSIZE 1024
// #define RT_LWIP_ETHTHREAD_MBOX_SIZE 8
// #define LWIP_NETIF_STATUS_CALLBACK 1
// #define LWIP_NETIF_LINK_CALLBACK 1
// #define RT_LWIP_NETIF_NAMESIZE 6
// #define SO_REUSE 1
// #define LWIP_SO_RCVTIMEO 1
// #define LWIP_SO_SNDTIMEO 1
// #define LWIP_SO_RCVBUF 1
// #define LWIP_SO_LINGER 0
// #define LWIP_NETIF_LOOPBACK 0
// #define RT_LWIP_USING_PING
/* end of Network */

/* Memory protection */

/* end of Memory protection */

/* Utilities */

/* end of Utilities */

/* Using USB legacy version */

/* end of Using USB legacy version */
/* end of RT-Thread Components */

/* RT-Thread Utestcases */

/* end of RT-Thread Utestcases */

/* RT-Thread online packages */

/* IoT - internet of things */


/* Wi-Fi */

/* Marvell WiFi */

/* end of Marvell WiFi */

/* Wiced WiFi */

/* end of Wiced WiFi */

/* CYW43012 WiFi */

/* end of CYW43012 WiFi */

/* BL808 WiFi */

/* end of BL808 WiFi */

/* CYW43439 WiFi */

/* end of CYW43439 WiFi */
/* end of Wi-Fi */

/* IoT Cloud */

/* end of IoT Cloud */
/* end of IoT - internet of things */

/* security packages */

/* end of security packages */

/* language packages */

/* JSON: JavaScript Object Notation, a lightweight data-interchange format */

/* end of JSON: JavaScript Object Notation, a lightweight data-interchange format */

/* XML: Extensible Markup Language */

/* end of XML: Extensible Markup Language */
/* end of language packages */

/* multimedia packages */

/* LVGL: powerful and easy-to-use embedded GUI library */

/* end of LVGL: powerful and easy-to-use embedded GUI library */

/* u8g2: a monochrome graphic library */

/* end of u8g2: a monochrome graphic library */
/* end of multimedia packages */

/* tools packages */

/* end of tools packages */

/* system packages */

/* enhanced kernel services */

/* end of enhanced kernel services */

/* acceleration: Assembly language or algorithmic acceleration packages */

/* end of acceleration: Assembly language or algorithmic acceleration packages */

/* CMSIS: ARM Cortex-M Microcontroller Software Interface Standard */

/* end of CMSIS: ARM Cortex-M Microcontroller Software Interface Standard */

/* Micrium: Micrium software products porting for RT-Thread */

/* end of Micrium: Micrium software products porting for RT-Thread */
#define PKG_USING_FREERTOS_WRAPPER
#define PKG_FREERTOS_USING_CONFIG_H
#define PKG_USING_FREERTOS_WRAPPER_LATEST_VERSION
/* end of system packages */

/* peripheral libraries and drivers */

/* HAL & SDK Drivers */

/* STM32 HAL & SDK Drivers */

/* end of STM32 HAL & SDK Drivers */

/* Infineon HAL Packages */

/* end of Infineon HAL Packages */
#define PKG_USING_ESP_IDF
#define PKG_USING_ESP_IDF_LATEST_VERSION

/* Kendryte SDK */

/* end of Kendryte SDK */

/* WCH HAL & SDK Drivers */

/* end of WCH HAL & SDK Drivers */

/* AT32 HAL & SDK Drivers */

/* end of AT32 HAL & SDK Drivers */

/* HC32 DDL Drivers */

/* end of HC32 DDL Drivers */

/* NXP HAL & SDK Drivers */

/* end of NXP HAL & SDK Drivers */

/* NUVOTON Drivers */

/* end of NUVOTON Drivers */

/* GD32 Drivers */

/* end of GD32 Drivers */
/* end of HAL & SDK Drivers */

/* sensors drivers */

/* end of sensors drivers */

/* touch drivers */

/* end of touch drivers */
/* end of peripheral libraries and drivers */

/* AI packages */

/* end of AI packages */

/* Signal Processing and Control Algorithm Packages */

/* end of Signal Processing and Control Algorithm Packages */

/* miscellaneous packages */

/* project laboratory */

/* end of project laboratory */

/* samples: kernel and components samples */

/* end of samples: kernel and components samples */

/* entertainment: terminal games and other interesting software packages */

/* end of entertainment: terminal games and other interesting software packages */
/* end of miscellaneous packages */

/* Arduino libraries */


/* Projects and Demos */

/* end of Projects and Demos */

/* Sensors */

/* end of Sensors */

/* Display */

/* end of Display */

/* Timing */

/* end of Timing */

/* Data Processing */

/* end of Data Processing */

/* Data Storage */

/* Communication */

/* end of Communication */

/* Device Control */

/* end of Device Control */

/* Other */

/* end of Other */

/* Signal IO */

/* end of Signal IO */

/* Uncategorized */

/* end of Arduino libraries */
/* end of RT-Thread online packages */
#define SOC_ESPRESSIF
#define SOC_ESP32_C6

/* Hardware Drivers Config */

#define BSP_BOARD_LUATOS_ESP32C6

/* Onboard Peripheral Drivers */

#define RT_BSP_LED_PIN 1
#define RT_BSP_UART_PORT 0
#define RT_BSP_UART_TX_PIN 16
#define RT_BSP_UART_RX_PIN 17
/* end of Onboard Peripheral Drivers */

/* SPI Drivers */

#define RT_BSP_SPI_BUS 1
#define RT_BSP_SPI_MOSI 7
#define RT_BSP_SPI_MISO 2
#define RT_BSP_SPI_CLK 6
#define RT_BSP_SPI_CS 3
#define RT_BSP_SPI_DC 11
#define RT_BSP_SPI_RES 10
/* end of SPI Drivers */

/* SPI1 Drivers */

#define RT_BSP_SPI1_BUS 2
#define RT_BSP_SPI1_MOSI 7
#define RT_BSP_SPI1_MISO 2
#define RT_BSP_SPI1_CLK 6
#define RT_BSP_SPI1_CS 3
/* end of SPI1 Drivers */

/* On-chip Peripheral Drivers */

#define BSP_USING_GPIO
#define BSP_USING_UART
#define BSP_USING_SPI
#define BSP_USING_SPI1
#define BSP_USING_SPI2
/* end of On-chip Peripheral Drivers */

/* Blink_example */

#define BLINK_LED_GPIO
#define BLINK_STRIP_GPIO 8
#define BLINK_PERIOD 1000
/* end of Blink_example */

/* IR05T 红外模块: 启用第二路串口, 由 RT-Thread 官方 serial 框架注册为 "uart1"。
   手改配置, 勿跑 menuconfig(会覆盖手改项, 见 EXPERIMENT_NOTES 三.1)。
   - RT_BSP_UART1_TX/RX_PIN: 覆盖 BSP 默认 GPIO5/8, 与红外模块实际接线一致
   - UART1_BRIDGE_ENABLE=0: 关闭 BSP 内置的 uart1_sh 命令桥, 否则它会向
     uart1 写入 "msh >" 提示符, 污染发给红外模块的 236 字节数据流 */
#define RT_USING_UART1
#define UART1_BRIDGE_ENABLE   0
#define RT_BSP_UART1_TX_PIN   18
#define RT_BSP_UART1_RX_PIN   19
/* end of IR05T UART1 */

/* end of Hardware Drivers Config */

#endif
