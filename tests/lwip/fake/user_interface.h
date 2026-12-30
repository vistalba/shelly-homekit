#pragma once
#include "osapi.h"
#include "lwip/ip_addr.h"
#ifndef TEST_HAVE_IP_INFO
#define TEST_HAVE_IP_INFO
struct dhcps_lease { bool enable; struct ip_addr start_ip; struct ip_addr end_ip; };
enum dhcps_offer_option { OFFER_START, OFFER_ROUTER, OFFER_END };
#endif
#define SOFTAP_IF 1
#define STATION_IF 0
#define NULL_MODE 0
#define STATION_MODE 1
#define SOFTAP_MODE 2
#define DHCP_STARTED 1
#define DHCP_STOPPED 0
bool wifi_get_ip_info(uint8 i, struct ip_info *info);
uint8 wifi_get_opmode(void);
uint8 wifi_softap_dhcps_status(void);
int wifi_softap_set_station_info(uint8 *mac, struct ip_addr *ip);
uint32_t system_get_time(void);
uint32_t system_relative_time(uint32_t t);
