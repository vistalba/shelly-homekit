#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Returns 0 until synced. After that, returns uptime in seconds of the
 * last sync event, as returned by `mgos_uptime()`.
 */
double mgos_sntp_get_last_synced_uptime(void);

/* Asks the server now, to be used after settings have been changed. */
void mgos_sntp_sync(void);

/*
 * Uses only this server from now on, does not change the settings. NULL or
 * empty: the one from DHCP if there is one, otherwise the one of the settings.
 */
void mgos_sntp_set_server(const char *server);

/* Server that is used at the moment. */
const char *mgos_sntp_get_server(void);

#ifdef __cplusplus
}
#endif
