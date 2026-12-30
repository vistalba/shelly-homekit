/*
 * Runs Mongoose on top of LwIP of the ESP8266, as on the device, and connects
 * it to a TAP interface. HTTP server on port 80 has:
 *   GET /big       - 100 KB of data
 *   POST /echo     - returns what it has received
 *   /ws            - WebSocket, the same
 *   GET /fetch?URL - fetches the URL and returns size of the response
 *   GET /quit      - closes everything and exits, for detection of leaks
 *
 * Usage: http <TAP interface>. See test_http.py.
 */

#include <fcntl.h>
#include <linux/if.h>
#include <linux/if_tun.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "mongoose.h"

#include "osapi.h"

#include "lwip/ip_addr.h"
#include "user_interface.h"

#include "lwip/igmp.h"
#include "lwip/init.h"
#include "lwip/ip.h"
#include "lwip/tcp.h"
#include "lwip/tcp_impl.h"
#include "lwip/udp.h"
#include "netif/etharp.h"

struct wdevctl {
  int num_free_bufs;
} wDevCtrl = {.num_free_bufs = 5};

static struct netif s_sta;
static int s_tap;
static bool s_quit;
static int s_loss; /* 1 of this many packets is lost */
static char s_big[100000];

int64_t mgos_uptime_micros(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

/* SDK functions. */
uint32_t os_random(void) {
  return (uint32_t) random() ^ ((uint32_t) random() << 16);
}

int mg_ssl_if_mbed_random(void *ctx, unsigned char *buf, size_t len) {
  while (len-- > 0) *buf++ = (unsigned char) os_random();
  return 0;
}

void *test_alloc(size_t n) {
  return calloc(1, n);
}

void system_get_string_from_flash(const void *src, void *dst, uint8_t len) {
  memcpy(dst, src, len);
}

uint32_t system_get_time(void) {
  return (uint32_t) mgos_uptime_micros();
}

uint32_t system_relative_time(uint32_t t) {
  return system_get_time() - t;
}

int system_pp_recycle_rx_pkt(void *eb) {
  wDevCtrl.num_free_bufs++;
  free(eb);
  return 0;
}

struct netif *eagle_lwip_getif(uint8 i) {
  return (i == STATION_IF ? &s_sta : NULL);
}

bool wifi_get_ip_info(uint8 i, struct ip_info *info) {
  return false;
}

uint8 wifi_get_opmode(void) {
  return STATION_MODE;
}

uint8 wifi_softap_dhcps_status(void) {
  return DHCP_STOPPED;
}

int wifi_softap_set_station_info(uint8 *mac, struct ip_addr *ip) {
  return 0;
}

int8_t RxNodeNum(void) {
  return wDevCtrl.num_free_bufs;
}

uint8_t system_get_data_of_array_8(const uint8_t *arr, uint8_t i) {
  return arr[i];
}

void system_station_got_ip_set(void) {
}

bool timer2_ms_flag = true;

struct mgos_rlock_type *mgos_rlock_create(void) {
  return NULL;
}

void mgos_rlock(struct mgos_rlock_type *l) {
}

void mgos_runlock(struct mgos_rlock_type *l) {
}

void mg_lwip_mgr_schedule_poll(struct mg_mgr *mgr) {
}

static bool lost(void) {
  return s_loss > 0 && os_random() % s_loss == 0;
}

static void input(const uint8_t *data, size_t len) {
  /* The device has few receive buffers, without them packets are lost. */
  if (wDevCtrl.num_free_bufs == 0 || lost()) return;
  uint8_t *buf = malloc(len);
  memcpy(buf, data, len);
  struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_REF);
  p->payload = buf;
  p->eb = buf;
  wDevCtrl.num_free_bufs--;
  s_sta.input(p, &s_sta);
}

static err_t linkoutput(struct netif *n, struct pbuf *p) {
  uint8_t b[2000];
  const size_t len = pbuf_copy_partial(p, b, sizeof(b), 0);
  if (!lost() && write(s_tap, b, len) < 0) perror("write");
  return ERR_OK;
}

static err_t netif_init_cb(struct netif *n) {
  n->name[0] = 'e';
  n->name[1] = 'w';
  n->output = etharp_output;
  n->linkoutput = linkoutput;
  n->mtu = 1500;
  n->hwaddr_len = 6;
  memcpy(n->hwaddr, "\x02\x00\x00\x00\x00\x07", 6);
  n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP |
             NETIF_FLAG_IGMP;
  return ERR_OK;
}

/* Outgoing connection, data is the id of the connection that wants it. */
static void fetch_handler(struct mg_connection *c, int ev, void *ev_data) {
  const unsigned long id = (unsigned long) (size_t) c->fn_data;
  struct mg_connection *rc = c->mgr->conns;
  while (rc != NULL && rc->id != id) rc = rc->next;
  if (ev == MG_EV_CONNECT) {
    mg_printf(c, "GET / HTTP/1.0\r\n\r\n");
  } else if (ev == MG_EV_HTTP_MSG && rc != NULL) {
    struct mg_http_message *hm = (struct mg_http_message *) ev_data;
    mg_http_reply(rc, 200, "", "%lu", (unsigned long) hm->body.len);
    c->is_closing = 1;
  } else if (ev == MG_EV_ERROR && rc != NULL) {
    mg_http_reply(rc, 502, "", "%s", (char *) ev_data);
  }
}

static void handler(struct mg_connection *c, int ev, void *ev_data) {
  if (ev == MG_EV_HTTP_MSG) {
    struct mg_http_message *hm = (struct mg_http_message *) ev_data;
    if (mg_match(hm->uri, mg7_str("/big"), NULL)) {
      mg_printf(c, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n",
                (int) sizeof(s_big));
      mg_send(c, s_big, sizeof(s_big));
      c->pfn_data = NULL; /* Response is complete. */
    } else if (mg_match(hm->uri, mg7_str("/echo"), NULL)) {
      mg_printf(c, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n",
                (int) hm->body.len);
      mg_send(c, hm->body.buf, hm->body.len);
      c->pfn_data = NULL;
    } else if (mg_match(hm->uri, mg7_str("/ws"), NULL)) {
      mg_ws_upgrade(c, hm, NULL);
    } else if (mg_match(hm->uri, mg7_str("/fetch"), NULL)) {
      char url[100];
      mg_snprintf(url, sizeof(url), "%.*s", (int) hm->query.len, hm->query.buf);
      if (mg_http_connect(c->mgr, url, fetch_handler,
                          (void *) (size_t) c->id) == NULL) {
        mg_http_reply(c, 500, "", "connect");
      }
    } else if (mg_match(hm->uri, mg7_str("/quit"), NULL)) {
      mg_http_reply(c, 200, "", "ok");
      s_quit = true;
    } else {
      mg_http_reply(c, 404, "", "not found");
    }
  } else if (ev == MG_EV_WS_MSG) {
    struct mg_ws_message *wm = (struct mg_ws_message *) ev_data;
    mg_ws_send(c, wm->data.buf, wm->data.len, WEBSOCKET_OP_BINARY);
  }
}

int main(int argc, char **argv) {
  struct ip_addr ip, mask, gw;
  struct ifreq ifr = {.ifr_flags = IFF_TAP | IFF_NO_PI};
  strncpy(ifr.ifr_name, argv[1], IFNAMSIZ - 1);
  s_loss = (getenv("LOSS") ? atoi(getenv("LOSS")) : 0);
  s_tap = open("/dev/net/tun", O_RDWR | O_NONBLOCK);
  if (s_tap < 0 || ioctl(s_tap, TUNSETIFF, &ifr) != 0) {
    perror("tap");
    return 1;
  }
  for (size_t i = 0; i < sizeof(s_big); i++) s_big[i] = (char) (i * 7 + i / 256);
  lwip_init();
  mask.addr = inet_addr("255.255.255.0");
  ip.addr = inet_addr("10.78.0.2");
  gw.addr = inet_addr("10.78.0.1");
  netif_add(&s_sta, &ip, &mask, &gw, NULL, netif_init_cb, ethernet_input);
  netif_set_default(&s_sta);
  netif_set_up(&s_sta);

  struct mg_mgr mgr;
  mg_mgr_init(&mgr);
  if (mg_http_listen(&mgr, "http://0.0.0.0:80", handler, NULL) == NULL) {
    printf("listen failed\n");
    return 1;
  }
  int64_t last_tcp = 0, last_arp = 0, quit_at = 0;
  while (quit_at == 0 || mgos_uptime_micros() < quit_at) {
    uint8_t b[2000];
    ssize_t n;
    struct pollfd pfd = {.fd = s_tap, .events = POLLIN};
    poll(&pfd, 1, 2);
    for (int i = 0; i < 4 && (n = read(s_tap, b, sizeof(b))) > 0; i++) {
      input(b, n);
    }
    const int64_t now = mgos_uptime_micros();
    if (now - last_tcp > TCP_TMR_INTERVAL * 1000) {
      tcp_tmr();
      last_tcp = now;
    }
    if (now - last_arp > ARP_TMR_INTERVAL * 1000) {
      etharp_tmr();
      last_arp = now;
    }
    mg_mgr_poll(&mgr, 0);
    if (s_quit && quit_at == 0) {
      /* Let connections finish. TIME_WAIT is 2 * TCP_MSL. */
      quit_at = now + 3 * TCP_MSL * 1000LL;
    }
  }
  mg_mgr_free(&mgr);
  int num = 0;
  for (struct tcp_pcb *p = tcp_active_pcbs; p != NULL; p = p->next) num++;
  for (struct tcp_pcb *p = tcp_tw_pcbs; p != NULL; p = p->next) num++;
  printf("%d connections left, %d buffers free\n", num, wDevCtrl.num_free_bufs);
  /* If RST is lost, connection remains until keepalive finds out. */
  return ((num == 0 || s_loss > 0) && wDevCtrl.num_free_bufs == 5) ? 0 : 1;
}
