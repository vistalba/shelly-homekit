/*
 * Copyright (c) 2014-2016 Cesanta Software Limited
 * All rights reserved
 */

#ifndef CS_FW_SRC_MGOS_TIMERS_INTERNAL_H_
#define CS_FW_SRC_MGOS_TIMERS_INTERNAL_H_

#include <stdbool.h>

#include "mgos_timers.h"

#include "mgos_init.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

enum mgos_init_result mgos_timers_init(void);

/* Fire a timer, if one is due. Returns true if it did. */
bool mgos_timers_poll(void);

/* Milliseconds until the next timer is due, -1 if there are no timers. */
int mgos_timers_get_next_ms(void);

/* Initialize uptime */
void mgos_uptime_init(void);

#ifdef __cplusplus
}
#endif /* __cplusplus */

#endif /* CS_FW_SRC_MGOS_TIMERS_INTERNAL_H_ */
