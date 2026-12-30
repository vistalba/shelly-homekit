/* Internal interface between the event loop and the network backend. */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Prepare the backend. Must be called before any connection is created. */
void mgos_mongoose_net_init(void);

/*
 * Returns true if the last mg_mgr_poll() did something and there may be more
 * to do right away.
 */
bool mgos_mongoose_net_was_active(void);

#ifdef __cplusplus
}
#endif
