/*
 * Extensions of the network backend, for multicast.
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "mongoose.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Send a datagram through the interface that has the given local address.
 * Zero means that the interface is chosen by the routing table.
 */
bool mgos_mongoose_udp_send_from(struct mg_connection *c,
                                 const struct mg_addr *dst, uint32_t local_ip,
                                 const void *buf, size_t len);

/* Join a multicast group on all interfaces. */
bool mgos_mongoose_join_group(struct mg_connection *c, uint32_t group);

#ifdef __cplusplus
}
#endif
