#include "ctp-routing-engine.h"
#include "ctp-temp-task.h"
#include <string.h>
#include <rtthread.h>

// Global state variables
static bool ECNOff = TRUE; // 关闭了ECN（显式拥塞通知）功能
bool sending = FALSE;
static bool justEvicted = FALSE;

static bool state_is_root = FALSE;
static uint16_t parentChanges = 0;

static am_addr_t my_ll_addr = 0;
static route_info_t routeInfo = {0};                                  // 初始化为0
static ctp_routing_header_t beaconMsg = {0};                          // 初始化为0
static routing_table_entry_t routing_table[ROUTING_TABLE_SIZE] = {0}; // 初始化为0
static uint8_t routingTableActive = 0;

static rt_timer_t beacon_timer = RT_NULL; // 初始化为NULL
static rt_timer_t route_timer = RT_NULL;  // 初始化为NULL
static rt_sem_t beacon_sem = RT_NULL;
static rt_thread_t beacon_thread = RT_NULL;

// Timer management
rt_tick_t current_interval = MIN_INTERVAL;
rt_tick_t t;
static bool tHasPassed = FALSE;


// --- Trickle算法相关逻辑 ---
void chooseAdvertiseTime(void)
{
    t = current_interval / 2;
    srand(rt_tick_get());
    t += random() % t;
    tHasPassed = FALSE;
    rt_kprintf("[chooseAdvertiseTime] t=%d, current_interval=%d, tHasPassed=%d\n", t, current_interval, tHasPassed);
    rt_timer_control(beacon_timer, RT_TIMER_CTRL_SET_TIME, &t);
    rt_timer_start(beacon_timer);
}

// Reset interval
void resetInterval(void)
{
    current_interval = MIN_INTERVAL;
    chooseAdvertiseTime();
}
// 倍增当前间隔（上限为 maxInterval），进入稳定阶段。
static void decayInterval(void)
{
    rt_kprintf("decayInterval!\n");
    current_interval *= 2;
    if (current_interval > MAX_INTERVAL)
    {
        current_interval = MAX_INTERVAL;
    }
    // rt_kprintf("[decayInterval] current_interval=%d\n", current_interval);
    chooseAdvertiseTime();
}
static void remainingInterval(void)
{
    rt_tick_t remaining = current_interval - t;
    tHasPassed = TRUE;
    rt_kprintf("[remainingInterval] remaining=%d, current_interval=%d, t=%d, tHasPassed=%d\n", remaining, current_interval, t, tHasPassed);
    rt_timer_control(beacon_timer, RT_TIMER_CTRL_SET_TIME, &remaining);
    rt_timer_start(beacon_timer);
}

// --- 信标定时器回调，只发信号量 ---
static void send_beacon_callback(void *parameter)
{
    rt_sem_release(beacon_sem);
}

// --- 专用线程，负责Trickle算法递归 ---
static void beacon_timer_thread_entry(void *parameter)
{
    while (1)
    {
        rt_sem_take(beacon_sem, RT_WAITING_FOREVER);
        if (!tHasPassed)
        {
            update_route_task();
            send_beacon_task();
            remainingInterval();
        }
        else
        {
            decayInterval();
        }
    }
}

// 初始化信标定时器、信号量和线程
void beacon_timer_system_init(rt_tick_t delay)
{
    if (beacon_sem == RT_NULL)
        beacon_sem = rt_sem_create("beacon_sem", 0, RT_IPC_FLAG_FIFO);
    if (beacon_timer == RT_NULL)
        beacon_timer = rt_timer_create(
            "beacon_timer",
            send_beacon_callback,
            RT_NULL,
            delay,
            RT_TIMER_FLAG_ONE_SHOT | RT_TIMER_FLAG_SOFT_TIMER);
    if (beacon_thread == RT_NULL)
    {
        beacon_thread = rt_thread_create(
            "beacon_thread",
            beacon_timer_thread_entry,
            RT_NULL,
            2048,
            20,
            10);
        if (beacon_thread != RT_NULL)
            rt_thread_startup(beacon_thread);
    }
}

// Initialize routing engine
int ctp_routing_engine_init(am_addr_t node_addr)
{
    rt_kprintf("CTP Routing Engine initialized for node 0x%04x...\n", node_addr);
    parentChanges = 0;
    state_is_root = FALSE;
    // 初始化路由表
    routingTableInit();
    route_info_init(&routeInfo);
    my_ll_addr = node_addr;
    return 0;
}

void send_beacon_task(void)
{
    // 检查是否在临时收集时间
    if (!is_normal_ctp_active()) {
        rt_kprintf("CTP: Beacon broadcasting suspended due to temp task\n");
        return;
    }
  
    if (sending)
    {
        rt_kprintf("CTP: Beacon already being sent, skipping\n");
        return;
    }
    // Initialize beacon message
    beaconMsg.options = 0;

    beaconMsg.parent = routeInfo.parent;
    if (state_is_root)
    {
        beaconMsg.etx = routeInfo.etx;
    }
    else if (routeInfo.parent == INVALID_ADDR)
    {
        beaconMsg.etx = routeInfo.etx;
        beaconMsg.options |= CTP_OPT_PULL; // 请求路由发现
    }
    else
    {
        // 计算总ETX = 本地ETX + 到父节点的链路ETX
        beaconMsg.etx = routeInfo.etx + get_link_quality(routeInfo.parent);
    }

    rt_kprintf("CTP: Sending routing beacon - parent: 0x%04x, ETX: %d, options: 0x%02X\n",
               beaconMsg.parent, beaconMsg.etx, beaconMsg.options);
    uint8_t len = sizeof(ctp_routing_header_t);
    sending = TRUE;
    addLinkEstHeaderAndFooter(&beaconMsg, len);
}
//这是一个路由决策函数，负责为节点选择最优父节点
void update_route_task(void)
{
    // 检查是否在临时收集时间
    if (!is_normal_ctp_active()) {
        rt_kprintf("CTP: Route table update suspended due to temp task\n");
        return;
    }
    uint8_t i;
    routing_table_entry_t *entry;
    routing_table_entry_t *best = NULL; // 最优路由条目指针
    uint16_t minEtx = MAX_METRIC;       // 最小ETX值，初始设为最大值
    uint16_t currentEtx = MAX_METRIC;   // 当前父节点的ETX值
    uint16_t linkEtx, pathEtx;          // 链路ETX和路径ETX
    if (state_is_root)
    {
        return; // 根节点不需要路由
    }

    // 扫描路由表寻找最优路径
    for (i = 0; i < routingTableActive && i < ROUTING_TABLE_SIZE; i++)
    {
        entry = &routing_table[i];
        // 跳过无效条目和1跳环路
        if (entry->info.parent == INVALID_ADDR || entry->info.parent == my_ll_addr)
        {
            continue;
        }

        linkEtx = get_link_quality(entry->neighbor);
        pathEtx = linkEtx + entry->info.etx;

        // 处理当前父节点
        if (entry->neighbor == routeInfo.parent)
        {
            rt_kprintf("TreeRouting:  already parent.\n");
            currentEtx = pathEtx;
            routeInfo.etx = entry->info.etx;
            routeInfo.congested = entry->info.congested;
            continue;
        }

        // 跳过拥塞和低质量链路
        if (entry->info.congested)
        {
            continue;
        }
        if (!pass_link_etx_threshold(linkEtx))
        {
            rt_kprintf("TreeRouting: did not pass threshold.\n");
            continue;
        }

        // 更新最优路径
        if (pathEtx < minEtx)
        {
            rt_kprintf("TreeRouting: best is %d, setting to 0x%04x\n", pathEtx, entry->neighbor);
            minEtx = pathEtx;
            best = entry;
        }
    }
    // 选择是否切换父节点
    if (minEtx != MAX_METRIC && best != NULL)
    {
        // 当前父节点拥塞且新路径ETX比当前小至少10
        if (currentEtx == MAX_METRIC ||
            (routeInfo.congested && (minEtx < (routeInfo.etx + 10))) ||
            minEtx + PARENT_SWITCH_THRESHOLD < currentEtx)
        {
            parentChanges++;                  // 增加父节点切换计数器
            unpin_neighbor(routeInfo.parent); // 取消对旧父节点的固定
            pin_neighbor(best->neighbor);     // 固定新父节点
            clear_dlq(best->neighbor);        // 清除新父节点的DLQ(可能是指数据链路质量)信息
            routeInfo.parent = best->neighbor;
            routeInfo.etx = best->info.etx;
            routeInfo.congested = best->info.congested;
            if (currentEtx - minEtx > 20) // 如果ETX改善显著(>20)，重置某些间隔
            {
                resetInterval();
            }
        }
    }
}
/* 路由定时器回调函数  */
static void route_timer_callback(void *parameter)
{
    rt_kprintf("Route timer fired!\n");
    update_route_task();
}
/* 初始化路由定时器 */
void route_timer_init(void)
{
    route_timer = rt_timer_create(
        "route_timer",
        route_timer_callback,
        RT_NULL,
        BEACON_INTERVAL,
        RT_TIMER_FLAG_PERIODIC | RT_TIMER_FLAG_SOFT_TIMER);

    if (route_timer != RT_NULL)
    {
        rt_timer_start(route_timer);
    }
    else
    {
        rt_kprintf("ERROR: Failed to create route timer!\n");
    }
}
// 路由引擎相关函数
int routing_engine_start(void)
{
    rt_kprintf("CTP: Starting routing engine...\n");
    beacon_timer_system_init(current_interval);
    resetInterval();
    route_timer_init();
    return 0;
}
// Initialize route info
void route_info_init(route_info_t *ri)
{
    ri->parent = INVALID_ADDR; // 初始化父节点地址为无效地址
    ri->etx = 0xff;            //
    ri->haveHeard = FALSE;     // 初始化为未曾听到父节点消息
    ri->congested = FALSE;     // 初始化为未拥塞状态
}

/* Is this quality measure better than the minimum threshold? */
// Implemented assuming quality is EETX
bool pass_link_etx_threshold(uint16_t etx)
{
    return (etx < ETX_THRESHOLD);
}
// 设置为根节点
error_t ctp_set_root(void)
{
    state_is_root = 1;
    routeInfo.parent = my_ll_addr; // myself
    routeInfo.etx = 0;
    return SUCCESS;
}
// 判断当前节点是否是root
bool ctp_is_root(void)
{
    return state_is_root;
}

// 获取当前父节点地址
am_addr_t ctp_get_parent(void)
{
    return routeInfo.parent;
}
/* Signals that a neighbor is no longer reachable. need special care if
 * that neighbor is our parent */
void evicted(am_addr_t neighbor)
{
    if (neighbor == INVALID_ADDR)
        return;

    routingTableEvict(neighbor);
    if (routeInfo.parent == neighbor)
    {
        route_info_init(&routeInfo);
        justEvicted = TRUE;
        update_route_task();
    }
}

am_addr_t Routing_nextHop(void)
{
    return routeInfo.parent;
}

bool Routing_hasRoute(void)
{
    return (routeInfo.parent != INVALID_ADDR);
}
// 获取当前节点的 ETX
error_t CtpInfo_getEtx(uint16_t *etx)
{
    // 1. 检查输入参数是否有效
    if (etx == NULL)
        return FAIL;
    // 2. 检查是否存在有效父节点（若无父节点，无法计算ETX）
    if (routeInfo.parent == INVALID_ADDR)
        return FAIL;
    // 3. 判断当前节点是否为根节点（根节点的ETX固定为0）
    if (state_is_root == 1)
    {
        *etx = 0;
    }
    // 4. 非根节点：ETX = 父节点的ETX + 当前节点到父节点的链路质量
    else
    {
        *etx = routeInfo.etx + get_link_quality(routeInfo.parent);
    }
    return SUCCESS;
}
void setNeighborCongested(am_addr_t n, bool congested)
{
    uint8_t idx;
    if (ECNOff)
        return;
    idx = routingTableFind(n);
    if (idx < routingTableActive && idx < ROUTING_TABLE_SIZE)
    {
        routing_table[idx].info.congested = congested;
    }
    if (routeInfo.congested && !congested)
        update_route_task();
    else if (routeInfo.parent == n && congested)
        update_route_task();
}
/************************************************************/
/* Routing Table Functions                                  */

/* The routing table keeps info about neighbor's route_info,
 * and is used when choosing a parent.
 * The table is simple:
 *   - not fragmented (all entries in 0..routingTableActive)
 *   - not ordered
 *   - no replacement: eviction follows the LinkEstimator table
 */
void routingTableInit()
{
    routingTableActive = 0;
    // 确保路由表完全清零
    memset(routing_table, 0, sizeof(routing_table));
}
/* if this gets expensive, introduce indirection through an array of pointers */
error_t routingTableEvict(am_addr_t neighbor)
{
    uint8_t idx, i;
    idx = routingTableFind(neighbor);
    if (idx >= routingTableActive || idx >= ROUTING_TABLE_SIZE)
        return FAIL;
    routingTableActive--;
    for (i = idx; i < routingTableActive && i < ROUTING_TABLE_SIZE - 1; i++)
    {
        routing_table[i] = routing_table[i + 1];
    }
    return SUCCESS;
}
/* 在路由表中查找特定邻居节点的索引位置 */
uint8_t routingTableFind(am_addr_t neighbor)
{
    uint8_t i;
    if (neighbor == INVALID_ADDR)
        return routingTableActive;
    for (i = 0; i < routingTableActive && i < ROUTING_TABLE_SIZE; i++)
    {
        if (routing_table[i].neighbor == neighbor)
            break;
    }
    return i;
}
// receive beacon中会调用 路由表更新,负责维护节点的邻居信息
error_t routingTableUpdateEntry(am_addr_t from, am_addr_t parent, uint16_t etx)
{
    uint8_t idx;
    uint16_t linkEtx;

    // 参数验证
    if (from == INVALID_ADDR)
    {
        rt_kprintf("FAIL, invalid from address\n");
        return FAIL;
    }

    linkEtx = get_link_quality(from);

    idx = routingTableFind(from);
    if (idx >= ROUTING_TABLE_SIZE)
    {
        // 路由表已满，无法添加新条目 → 返回失败。
        rt_kprintf("FAIL, table full\n");
        return FAIL;
    }
    else if (idx >= routingTableActive)
    {
        // 表未满且链路质量达标 → 添加新条目。
        // 对于根节点（ETX=0），跳过链路质量检查
        // bool should_add = false;
        // if (etx == 0) {
        //     rt_kprintf("Root node detected (ETX=0), bypassing link quality check\n");
        //     should_add = true;
        // } else if (pass_link_etx_threshold(linkEtx)) {
        //     should_add = true;
        // }
        //  if (should_add) // 检查单跳 ETX 是否满足质量阈值。
        if (pass_link_etx_threshold(linkEtx))
        {
            routing_table[idx].neighbor = from;
            routing_table[idx].info.parent = parent;
            routing_table[idx].info.etx = etx;
            routing_table[idx].info.haveHeard = 1;
            routing_table[idx].info.congested = FALSE;
            routingTableActive++;
            rt_kprintf("OK, new entry\n");
        }
        else
        {
            rt_kprintf("Fail, link quality below threshold\n");
        }
    }
    else
    {
        // 条目已存在 → 更新信息。
        routing_table[idx].neighbor = from;
        routing_table[idx].info.parent = parent;
        routing_table[idx].info.etx = etx;
        routing_table[idx].info.haveHeard = 1;
        rt_kprintf("OK, updated entry\n");
    }
    return SUCCESS;
}
/*********** end routing table functions ***************/
// 检查是否设置了某个选项
bool getOption(void *header, uint8_t opt)
{
    if (header == NULL)
    {
        return false;
    }
    ctp_routing_header_t *msg = (ctp_routing_header_t *)header;
    return (msg->options & opt) == opt;
}
// 广播帧处理函数
void handle_routing_frame(uint8_t *frame, uint8_t *payload, uint8_t len)
{
    if (len > DATA_LENGTH) { 
    rt_kprintf("ERROR: beacon too long (%u), drop\n", len);
    return;
    }

    uint16_t from;
    ctp_routing_header_t *rcvBeacon;

    // 如果是临时收集节点，那么不对接收到的广播帧做处理，直接丢弃
    if (ctp_is_temp_root())
    {
        rt_kprintf("ctp_is_temp_root\n");
        return;
    }

    // 获取源地址
    from = (frame[11] << 8) | frame[10];
    rcvBeacon = (ctp_routing_header_t *)payload;
    // 如果是临时无人机收集数据
    if (rcvBeacon->options & CTP_OPT_UAV_MODE)
    {
        uint8_t task_id = (rcvBeacon->options >> 3) & 0x03; // 右移3位后取2bit
        
        if (state_is_root == 1)
        {
            return;
        }
        // 过滤重复任务广播；
        if (is_duplicate_task(task_id))
        {
            rt_kprintf("Duplicate task, ignoring\n");
            return; // 丢弃重复广播
        }
       
         // 如果当前已有临时任务在运行，忽略新任务
        if (is_temp_task_active()) {
            rt_kprintf("Another temp task is running, ignoring new task\n");
            return;
        }
        am_addr_t temp_parent = from; // 取广播帧的源地址
    
        // 处理新任务
        if (rcvBeacon->hopcount > 1)
        {
            rcvBeacon->hopcount--;
           // 分配消息缓冲区
            message_t msg ;
            memset(&msg, 0, sizeof(msg));
            memcpy(msg.data, rcvBeacon, len);
            rt_kprintf("Forwarding temp collection broadcast, remaining hops: %d\n", rcvBeacon->hopcount);
            ctp_beacon_send(&msg, len); // 继续广播
            rt_thread_mdelay(10 + (random() % 20));
        }
        // 启动临时任务（回传）
        start_temp_task(task_id, temp_parent, rcvBeacon->tasktime, rcvBeacon->frequency);
        
    }
    else // 否则按照正常路由行程走
    {
        // 1. 解析链路估计头部
        if (len < sizeof(linkest_header_t))
        {
            rt_kprintf("ERROR: Frame too short for linkest header\n");
            return;
        }

        linkest_header_t *link_hdr = (linkest_header_t *)payload;
        uint8_t num_entries = link_hdr->flags & NUM_ENTRIES_FLAG;

        // 2. 计算路由信标的实际位置（跳过链路头部）
        uint8_t *beacon_start = (uint8_t *)payload + sizeof(linkest_header_t);
        uint8_t beacon_len = len - sizeof(linkest_header_t) - num_entries * sizeof(neighbor_stat_entry_t);

        // 检查信标消息长度是否正确
        if (beacon_len != sizeof(ctp_routing_header_t))
        {
            rt_kprintf("Received beacon of size %u, expected %u\n",
                       beacon_len, sizeof(ctp_routing_header_t));
            return;
        }

        rcvBeacon = (ctp_routing_header_t *)beacon_start;

        processReceivedMessage(from, payload, rcvBeacon, len, beacon_len);

        // 检查是否拥塞
        bool congested = getOption(rcvBeacon, CTP_OPT_ECN);

        // 更新邻居表
        if (rcvBeacon->parent != INVALID_ADDR)
        {
            // 如果是根节点，强制插入链路估计表并固定邻居
            if (rcvBeacon->etx == 0)
            {
                rt_kprintf("From a root, inserting if not in table\n");
                insertNeighbor(from);
                pin_neighbor(from);
            }

            // 更新路由表条目
            routingTableUpdateEntry(from, rcvBeacon->parent, rcvBeacon->etx);
            setNeighborCongested(from, congested);
        }

        // 如果收到PULL选项，重置间隔
        if (rcvBeacon->options & CTP_OPT_PULL)
        {
            rt_kprintf("Received beacon PULL\n");
            resetInterval();
        }
    }
}