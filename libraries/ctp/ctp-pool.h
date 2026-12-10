#ifndef CTP_POOL_H_
#define CTP_POOL_H_

#include "ctp-common.h"
#include <stdint.h>
#include <stdbool.h>

error_t qentry_pool_init();
error_t message_pool_init();
bool qentry_pool_empty();
bool message_pool_empty();
uint8_t qentry_pool_size();
uint8_t message_pool_size();
uint8_t pool_max_size();
fe_queue_entry_t* qentry_Pool_get();
message_t* message_Pool_get();
error_t put_qentry_to_pool(fe_queue_entry_t * newVal);
error_t put_message_to_pool(message_t * newVal);
#endif /* __POOL_H__ */