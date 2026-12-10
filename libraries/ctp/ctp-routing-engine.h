#ifndef CTP_ROUTING_ENGINE_H_
#define CTP_ROUTING_ENGINE_H_

#include "rtthread.h"
#include "ctp-common.h"
#include "ctp-route-info.h"
#include "esp_ieee802154_types.h"
#include "ctp.h"

// Configuration parameters
#define ROUTING_TABLE_SIZE 10
#define MIN_INTERVAL 1 * RT_TICK_PER_SECOND
#define MAX_INTERVAL 5000 * RT_TICK_PER_SECOND
extern bool sending;

int ctp_routing_engine_init(am_addr_t node_addr);
void start_radio_done_routing(void);
void route_info_init(route_info_t *ri);
int routing_engine_start(void);
void chooseAdvertiseTime(void);//启动第一阶段定时器：随机选择 t
void resetInterval(void);//重置信标发送间隔,用于拓扑变化时快速响应。
static void decayInterval(void);//倍增当前间隔（上限为 maxInterval），进入稳定阶段。
static void remainingInterval(void);//启动第二阶段定时器：等待剩余时间 currentInterval - t
bool pass_link_etx_threshold(uint16_t etx);
error_t ctp_set_root(void);
bool ctp_is_root(void);
am_addr_t ctp_get_parent(void);
void evicted(am_addr_t neighbor);
am_addr_t Routing_nextHop(void);
bool Routing_hasRoute(void);
error_t CtpInfo_getEtx(uint16_t *etx);
void setNeighborCongested(am_addr_t n, bool congested);
// forward declarations
void routingTableInit();
uint8_t routingTableFind(am_addr_t neighbor);
error_t routingTableUpdateEntry(am_addr_t from, am_addr_t parent, uint16_t etx);
error_t routingTableEvict(am_addr_t neighbor);
void beacon_timer_init(rt_tick_t delay);
void start_beacon_timer(rt_uint32_t delay);//开始信标定时器
void route_timer_init(void);//路由更新定时器
void update_route_task(void);
void send_beacon_task(void);
bool getOption(void *header, uint8_t opt);
void handle_routing_frame(uint8_t *frame, uint8_t* payload, uint8_t len);//接收到信标处理函数
#endif //CTP_ROUTING_ENGINE_H_