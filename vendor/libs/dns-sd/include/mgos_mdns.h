/*
 * Copyright (c) 2014-2018 Cesanta Software Limited
 * All rights reserved
 *
 * Licensed under the Apache License, Version 2.0 (the ""License"");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an ""AS IS"" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * Multicast DNS API.
 *
 * See https://en.wikipedia.org/wiki/Multicast_DNS for for information
 * about the multicast DNS.
 */

#pragma once

#include <stdbool.h>

#include "common/mbuf.h"
#include "common/mg_str.h"

#include "mgos_net.h"

#ifdef __cplusplus
extern "C" {
#endif

struct mg_connection;

/* Values of `ev`. In both cases ev_data is `struct mgos_mdns_message *`. */
#define MGOS_EV_MDNS_MESSAGE 111   /* A message has been received. */
#define MGOS_EV_MDNS_CONNECTED 112 /* Interface is up, `msg` is not set. */

struct mgos_mdns_message {
  enum mgos_net_if_type if_type;
  int if_instance;
  struct sockaddr_in local_ip4;
  struct mg_str msg; /* Raw message, see mgos_dns.h */
};

typedef void (*mgos_mdns_handler_t)(struct mg_connection *nc, int ev,
                                    void *ev_data, void *user_data);

/*
 * Register a mDNS event handler `handler` with the arbitrary userdata `ud`.
 */
void mgos_mdns_add_handler(mgos_mdns_handler_t handler, void *ud);

/*
 * Unregister a previously registered event handler with the given userdata
 * `ud`.
 */
void mgos_mdns_remove_handler(mgos_mdns_handler_t handler, void *ud);

/*
 * Send an advertisement message on the specified interface.
 */
bool mgos_mdns_advertise(enum mgos_net_if_type if_type, int if_instance,
                         const struct mbuf *mb);

/*
 * Reply to the message that is being handled, unicast to the sender or
 * multicast on the interface that message came from.
 */
bool mgos_mdns_reply(struct mg_connection *nc,
                     const struct mgos_mdns_message *mm, bool unicast,
                     const struct mbuf *mb);

#ifdef __cplusplus
}
#endif
