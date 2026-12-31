/*
 * Copyright (c) Shelly-HomeKit Contributors
 * All rights reserved
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * QEMU does not emulate WiFi but it does provide an Ethernet controller.
 * This presents it as a WiFi station that is always able to connect.
 * Only used for testing (see tests/device).
 */

#ifdef MGOS_QEMU

#include <stdlib.h>
#include <string.h>

#include "mgos_wifi_hal.h"

#include "esp_eth.h"
#include "esp_event.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_net_stack.h"
#include "esp_private/startup_internal.h"
#include "esp_sntp.h"
#include "soc/soc.h"
#if CONFIG_IDF_TARGET_ESP32
#include "soc/dport_reg.h"
#include "soc/timer_group_reg.h"
#endif

#include "common/cs_dbg.h"

#include "mgos_lwip.h"
#include "mgos_net_hal.h"
#include "mgos_sys_config.h"
#include "mgos_system.h"

static esp_netif_t *s_netif = NULL;
static esp_eth_handle_t s_eth = NULL;
static bool s_started = false;
/*
 * The driver of this controller does not work properly after stop and start
 * (packets are handled late), so it keeps running, only the IP layer is stopped.
 */
static bool s_eth_running = false;

static void send_ev(enum mgos_wifi_event ev) {
  struct mgos_wifi_dev_event_info dei = {.ev = ev};
  if (ev == MGOS_WIFI_EV_STA_CONNECTED) dei.sta_connected.rssi = -50;
  mgos_wifi_dev_event_cb(&dei);
}

static void eth_ev_handler(void *arg, esp_event_base_t base, int32_t id,
                           void *data) {
  if (base == ETH_EVENT && id == ETHERNET_EVENT_CONNECTED) {
    send_ev(MGOS_WIFI_EV_STA_CONNECTED);
  } else if (base == IP_EVENT && id == IP_EVENT_ETH_GOT_IP) {
    send_ev(MGOS_WIFI_EV_STA_IP_ACQUIRED);
  }
  (void) arg;
  (void) data;
}

#if CONFIG_IDF_TARGET_ESP32
/*
 * In QEMU up to 9.2.2-20260417, a CPU interrupt line that is active when the
 * device restarts (e.g. a packet has been received) remains so even though
 * nothing is connected to it anymore. Whoever gets that line then receives an
 * interrupt before being ready for it. Connect an inactive source to every
 * line in turn to clear them.
 */
ESP_SYSTEM_INIT_FN(qemu_clear_interrupts, SECONDARY, BIT(0), 50) {
  for (int i = 0; i < 32; i++) {
    REG_WRITE(DPORT_PRO_TG_LACT_LEVEL_INT_MAP_REG, i);
    REG_WRITE(TIMG_INT_CLR_TIMERS_REG(0), UINT32_MAX);
  }
  REG_WRITE(DPORT_PRO_TG_LACT_LEVEL_INT_MAP_REG, ETS_INVALID_INUM);
  return ESP_OK;
}
#endif

void mgos_wifi_dev_init(void) {
#ifdef MGOS_QEMU_CRASH
  abort();
#endif
  uint8_t mac[6] = {0x02, 0x00, 0x00, 0x11, 0x22, 0x33};
  esp_base_mac_addr_set(mac);
}

void mgos_wifi_dev_deinit(void) {
}

bool mgos_wifi_dev_ap_setup(const struct mgos_config_wifi_ap *cfg) {
  LOG(LL_INFO, ("AP enable? %d", cfg->enable));
  return true;
}

bool mgos_wifi_dev_sta_setup(const struct mgos_config_wifi_sta *cfg) {
  if (!cfg->enable) return mgos_wifi_dev_sta_disconnect();
  if (s_eth != NULL) return true;
  esp_netif_config_t ncfg = ESP_NETIF_DEFAULT_ETH();
  s_netif = esp_netif_new(&ncfg);
  eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
  eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
  phy_cfg.phy_addr = 1;
  phy_cfg.reset_gpio_num = -1;
  phy_cfg.autonego_timeout_ms = 100;
  esp_eth_config_t cfg2 = ETH_DEFAULT_CONFIG(esp_eth_mac_new_openeth(&mac_cfg),
                                             esp_eth_phy_new_dp83848(&phy_cfg));
  ESP_ERROR_CHECK(esp_eth_driver_install(&cfg2, &s_eth));
  ESP_ERROR_CHECK(esp_netif_attach(s_netif, esp_eth_new_netif_glue(s_eth)));
  esp_event_handler_register(ETH_EVENT, ESP_EVENT_ANY_ID, eth_ev_handler, NULL);
  esp_event_handler_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, eth_ev_handler,
                             NULL);
  esp_sntp_servermode_dhcp(true);
  return true;
}

bool mgos_wifi_dev_sta_connect(void) {
  if (s_eth == NULL || s_started) return false;
  s_started = true;
  if (!s_eth_running) {
    s_eth_running = s_started = (esp_eth_start(s_eth) == ESP_OK);
  } else {
    send_ev(MGOS_WIFI_EV_STA_CONNECTED);
    esp_netif_dhcpc_start(s_netif);
  }
  return s_started;
}

bool mgos_wifi_dev_sta_disconnect(void) {
  if (s_eth != NULL && s_started) {
    esp_netif_dhcpc_stop(s_netif);
    send_ev(MGOS_WIFI_EV_STA_DISCONNECTED);
  }
  s_started = false;
  return true;
}

bool mgos_wifi_dev_get_ip_info(int if_instance,
                               struct mgos_net_ip_info *ip_info) {
  if (if_instance != 0 || s_netif == NULL) return false;
  if (!mgos_lwip_if_get_ip_info(esp_netif_get_netif_impl(s_netif), NULL,
                                ip_info)) {
    return false;
  }
  esp_netif_dns_info_t dns = {0};
  if (esp_netif_get_dns_info(s_netif, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK) {
    ip_info->dns.sin_addr.s_addr = dns.ip.u_addr.ip4.addr;
  }
  const ip_addr_t *ntp = esp_sntp_getserver(0);
  if (ntp != NULL) ip_info->ntp.sin_addr.s_addr = ip_addr_get_ip4_u32(ntp);
  return true;
}

bool mgos_wifi_dev_start_scan(void) {
  /* Report the network we are configured to connect to. */
  struct mgos_wifi_scan_result *res =
      (struct mgos_wifi_scan_result *) calloc(1, sizeof(*res));
  if (res == NULL) return false;
  strncpy(res->ssid, mgos_sys_config_get_wifi_sta_ssid(),
          sizeof(res->ssid) - 1);
  res->bssid[0] = 2;
  res->channel = 1;
  res->rssi = -50;
  res->auth_mode = MGOS_WIFI_AUTH_MODE_WPA2_PSK;
  mgos_wifi_dev_scan_cb(1, res);
  return true;
}

bool mgos_wifi_sta_get_ap_info(struct mgos_wifi_scan_result *res) {
  memset(res, 0, sizeof(*res));
  if (!s_started) return false;
  strncpy(res->ssid, mgos_sys_config_get_wifi_sta_ssid(),
          sizeof(res->ssid) - 1);
  res->bssid[0] = 2;
  res->channel = 1;
  res->rssi = -50;
  res->auth_mode = MGOS_WIFI_AUTH_MODE_WPA2_PSK;
  return true;
}

int mgos_wifi_sta_get_rssi(void) {
  return -50;
}

#endif /* MGOS_QEMU */
