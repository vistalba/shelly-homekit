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
 * HTTP server, runs on top of Mongoose 7.
 */

#ifndef CS_MOS_LIBS_HTTP_SERVER_SRC_MGOS_HTTP_SERVER_H_
#define CS_MOS_LIBS_HTTP_SERVER_SRC_MGOS_HTTP_SERVER_H_

#include <stdbool.h>

#include "mongoose.h"

#include "mgos_http_util.h"

#if defined(__cplusplus)
extern "C" {  // Make sure we have C-declarations in C++ programs
#endif

/*
 * Events that are delivered to endpoint handlers:
 *
 *  - `MG_EV_HTTP_MSG`, `struct mg_http_message *`: a complete request.
 *    When the response is complete, call `mgos_http_response_done()`
 *    (mg_http_reply() does this, too).
 *
 *  - `MGOS_HTTP_EV_PART_*`, `struct mgos_http_part *`: only for endpoints that
 *    set the `multipart` option. Parts of a multipart/form-data request, as
 *    they come. Such requests are not subject to the request size limit.
 */
#define MGOS_HTTP_EV_PART_BEGIN (MG_EV_USER + 1)
#define MGOS_HTTP_EV_PART_DATA (MG_EV_USER + 2)
/* `ok` is false if part was not received completely. */
#define MGOS_HTTP_EV_PART_END (MG_EV_USER + 3)
/*
 * All the parts were received (if `ok` is true) and it's time to respond, or
 * connection was closed prematurely.
 */
#define MGOS_HTTP_EV_MULTIPART_END (MG_EV_USER + 4)

struct mgos_http_part {
  struct mg_str var_name;
  struct mg_str file_name;
  struct mg_str data;
  bool ok;
  void *user_data; /* For use by the handler, preserved between events. */
};

typedef void (*mgos_http_handler_t)(struct mg_connection *c, int ev,
                                    void *ev_data, void *user_data);

struct mgos_http_endpoint_opts {
  void *user_data;
  /* Digest auth is performed if both domain and file are set. */
  const char *auth_domain;
  const char *auth_file;
  enum mg_auth_algo auth_algo;
  /* Accept multipart uploads. */
  bool multipart;
};

/* Return listening connection of the server or NULL if it's not running. */
struct mg_connection *mgos_get_sys_http_server(void);

/*
 * Register HTTP endpoint handler `handler` on URI prefix `uri_path`.
 * The longest matching prefix wins. Global HTTP auth settings are applied.
 */
void mgos_register_http_endpoint(const char *uri_path,
                                 mgos_http_handler_t handler, void *user_data);

/* Same as `mgos_register_http_endpoint()` but with explicit options. */
void mgos_register_http_endpoint_opt(const char *uri_path,
                                     mgos_http_handler_t handler,
                                     struct mgos_http_endpoint_opts opts);

/*
 * Change auth settings of all the endpoints, except those that `skip` returns
 * true for. NULL domain or file disables auth.
 */
void mgos_http_server_set_auth(const char *auth_domain, const char *auth_file,
                               enum mg_auth_algo auth_algo,
                               bool (*skip)(const char *uri_path));

/*
 * Returns the number of bytes of a multipart request that have not been
 * processed yet. Can only be used in the handlers of MGOS_HTTP_EV_PART_*.
 */
size_t mgos_http_get_multipart_size(const struct mg_connection *c);

/* Restart the system once this connection is closed. */
void mgos_http_server_restart_on_close(struct mg_connection *c);

#ifdef MGOS_HAVE_DNS_SD
/* (Re) publish server DNS-SD instance. */
void mgos_http_server_publish_dns_sd(const char *extra_txt);
#endif

#if defined(__cplusplus)
}
#endif

#endif /* CS_MOS_LIBS_HTTP_SERVER_SRC_MGOS_HTTP_SERVER_H_ */
