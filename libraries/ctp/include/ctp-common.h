#ifndef CTP_COMMON_H
#define CTP_COMMON_H

#include <stdint.h>

// Constants
#define FALSE 0
#define TRUE 1

// 消息类型定义
typedef uint16_t am_addr_t;
typedef uint8_t ctp_options_t;

// 错误码定义
typedef enum
{
  SUCCESS = 0,
  FAIL = 1,
  EABUSY = 2,
  EAINVAL = 3,
  EANOMEM = 4,
  EQUEUE_FULL = 5,
  EQUEUE_EMPTY = 6
} error_t;

// CTP协议常量定义
#define CTP_OPT_PULL 0x80 // P field
#define CTP_OPT_ECN 0x40  // C field
#define CTP_OPT_UAV_MODE 0x20 // 1=无人机数据流量，0=常规CTP流量
#define CTP_OPT_UAV_CMD	 0x10 //1=节点上行临时数据，0=常规ctp数据


#define DATA_LENGTH 64 //payload最大长度

typedef struct message_t
{
  uint8_t data[DATA_LENGTH];
} message_t;

// Queue entry structure
typedef struct
{
  message_t *msg; // 指向消息缓冲区的指针
  uint8_t payloadlen;
  uint8_t retries; // 已重试次数
} fe_queue_entry_t;

enum
{
  CLIENT_COUNT = 4,
  FORWARD_COUNT = 12,
  QUEUE_SIZE = CLIENT_COUNT + FORWARD_COUNT,
  CACHE_SIZE = 4,
};

// Data structures
typedef struct
{
  ctp_options_t options;
  uint8_t thl; // 已存活时间
  uint16_t etx;
  am_addr_t origin;     // 包的源地址
  uint8_t originSeqNo;  // 源序列号
  uint8_t data[0];      // Flexible array member
} ctp_data_header_t;

// typedef struct
// {
//   ctp_options_t options;
//   am_addr_t parent;
//   uint16_t etx;
// } ctp_routing_header_t;

// 增加临时数据收集任务后，广播帧需要修改为下面的格式
typedef struct {
    ctp_options_t options;        // 标志位
       am_addr_t parent;
       uint16_t etx;
      uint8_t hopcount; //跳数
      uint16_t tasktime; //任务时长。几分钟
      uint16_t frequency; //发送频率 几秒一次
} ctp_routing_header_t;

#endif // CTP_TYPE_H
