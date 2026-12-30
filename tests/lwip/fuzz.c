/*
 * Sends valid, slightly wrong and very wrong packets to LwIP of the ESP8266.
 * Errors are detected by the address and undefined behavior sanitizers.
 *
 * Usage: fuzz [seed [number of packets]]
 * Types of packets can be limited by the variable KINDS, see send_packet().
 */

#include "osapi.h"

#include "lwip/ip_addr.h"
#include "user_interface.h"

#include "lwip/app/dhcpserver.h"
#include "lwip/dhcp.h"
#include "lwip/igmp.h"
#include "lwip/inet_chksum.h"
#include "lwip/init.h"
#include "lwip/ip.h"
#include "lwip/tcp.h"
#include "lwip/tcp_impl.h"
#include "lwip/timers.h"
#include "lwip/udp.h"
#include "netif/etharp.h"

#define IP(a, b, c, d) \
  ((uint32_t) (a) | ((uint32_t) (b) << 8) | ((uint32_t) (c) << 16) | \
   ((uint32_t) (d) << 24))
#define NUM_CONNS 4

struct wdevctl {
  int num_free_bufs;
} wDevCtrl;

static struct netif s_sta, s_ap;
static uint64_t s_rnd;
static size_t s_allocs, s_tx, s_established, s_tcp_rx, s_udp_rx, s_bound,
    s_dhcps_tx;
static bool s_fail_allocs;

/* Remote ends of connections. */
static struct conn {
  uint16_t port;
  uint32_t seq, ack;
  bool synack;
} s_conns[NUM_CONNS];

static uint32_t s_dhcp_xid;

static uint32_t rnd(void) { /* xorshift64* */
  s_rnd ^= s_rnd >> 12;
  s_rnd ^= s_rnd << 25;
  s_rnd ^= s_rnd >> 27;
  return (uint32_t) ((s_rnd * 2685821657736338717ULL) >> 32);
}

static bool one_in(uint32_t n) {
  return rnd() % n == 0;
}

/* SDK functions. */
uint32_t os_random(void) {
  return rnd();
}

void *test_alloc(size_t n) {
  if (s_fail_allocs && one_in(20)) return NULL;
  s_allocs++;
  return calloc(1, n);
}

void system_get_string_from_flash(const void *src, void *dst, uint8_t len) {
  memcpy(dst, src, len);
}

uint32_t system_get_time(void) {
  static uint32_t t;
  return t += 1000;
}

uint32_t system_relative_time(uint32_t t) {
  return system_get_time() - t;
}

int system_pp_recycle_rx_pkt(void *eb) {
  free(eb);
  return 0;
}

struct netif *eagle_lwip_getif(uint8 i) {
  return (i == SOFTAP_IF ? &s_ap : &s_sta);
}

bool wifi_get_ip_info(uint8 i, struct ip_info *info) {
  struct netif *n = eagle_lwip_getif(i);
  info->ip = n->ip_addr;
  info->netmask = n->netmask;
  info->gw = n->gw;
  return true;
}

uint8 wifi_get_opmode(void) {
  return 3;
}

uint8 wifi_softap_dhcps_status(void) {
  return DHCP_STARTED;
}

int wifi_softap_set_station_info(uint8 *mac, struct ip_addr *ip) {
  return 0;
}

int8_t RxNodeNum(void) {
  return 5;
}

uint8_t system_get_data_of_array_8(const uint8_t *arr, uint8_t i) {
  return arr[i];
}

void system_station_got_ip_set(void) {
}

bool timer2_ms_flag = true;

/* Received frames are external to LwIP, in the device they are WiFi buffers. */
static void input(struct netif *n, const uint8_t *data, size_t len) {
  /* Own allocation, to detect reads past the end. */
  uint8_t *buf = malloc(len);
  memcpy(buf, data, len);
  const bool fa = s_fail_allocs;
  s_fail_allocs = false;
  struct pbuf *p = pbuf_alloc(PBUF_RAW, len, PBUF_REF);
  s_fail_allocs = fa;
  p->payload = buf;
  p->eb = buf;
  wDevCtrl.num_free_bufs = 1 + rnd() % 5;
  n->input(p, n);
}

static err_t linkoutput(struct netif *n, struct pbuf *p) {
  uint8_t b[2000];
  if (p == NULL) return ERR_BUF;
  size_t len = pbuf_copy_partial(p, b, sizeof(b), 0);
  s_tx++;
  if (len < 34 || b[12] != 8 || b[13] != 0) return ERR_OK;
  const struct ip_hdr *ih = (const struct ip_hdr *) (b + 14);
  const uint8_t *d = b + 14 + IPH_HL(ih) * 4;
  if (IPH_PROTO(ih) == IP_PROTO_TCP) {
    struct tcp_hdr th;
    memcpy(&th, d, sizeof(th));
    const size_t dl =
        ntohs(IPH_LEN(ih)) - IPH_HL(ih) * 4 - TCPH_HDRLEN(&th) * 4;
    const int fl = TCPH_FLAGS(&th);
    for (int i = 0; i < NUM_CONNS; i++) {
      struct conn *c = &s_conns[i];
      if (ntohs(th.dest) != c->port) continue;
      if (fl & TCP_RST) {
        c->port = 0;
        continue;
      }
      if (fl & TCP_SYN) {
        c->synack = true;
        s_established++;
      }
      c->ack = ntohl(th.seqno) + dl + ((fl & (TCP_SYN | TCP_FIN)) != 0);
    }
  } else if (IPH_PROTO(ih) == IP_PROTO_UDP) {
    if (d[2] == 0 && d[3] == 67) memcpy(&s_dhcp_xid, d + 8 + 4, 4);
    if (d[2] == 0 && d[3] == 68) s_dhcps_tx++;
  }
  return ERR_OK;
}

static err_t netif_init_cb(struct netif *n) {
  static uint8_t num;
  n->name[0] = 'e';
  n->name[1] = 'w';
  n->output = etharp_output;
  n->linkoutput = linkoutput;
  n->mtu = 1500;
  n->hwaddr_len = 6;
  memcpy(n->hwaddr, "\x02\x00\x00\x00\x00", 5);
  n->hwaddr[5] = ++num;
  n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP |
             NETIF_FLAG_IGMP;
  return ERR_OK;
}

static err_t tcp_recv_cb(void *arg, struct tcp_pcb *pcb, struct pbuf *p,
                         err_t err) {
  if (p == NULL) {
    if (tcp_close(pcb) != ERR_OK) {
      tcp_abort(pcb);
      return ERR_ABRT;
    }
    return ERR_OK;
  }
  if (one_in(20)) return ERR_MEM; /* Will be delivered again. */
  s_tcp_rx++;
  char buf[4000];
  const size_t n = pbuf_copy_partial(p, buf, sizeof(buf), 0);
  tcp_recved(pcb, p->tot_len);
  pbuf_free(p);
  tcp_write(pcb, buf, LWIP_MIN(n, tcp_sndbuf(pcb)), TCP_WRITE_FLAG_COPY);
  tcp_output(pcb);
  if (one_in(50)) {
    tcp_abort(pcb);
    return ERR_ABRT;
  }
  return ERR_OK;
}

static err_t accept_cb(void *arg, struct tcp_pcb *pcb, err_t err) {
  tcp_recv(pcb, tcp_recv_cb);
  return ERR_OK;
}

static void udp_recv_cb(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                        ip_addr_t *addr, u16_t port) {
  s_udp_rx++;
  udp_sendto(pcb, p, addr, port);
  pbuf_free(p);
}

/* Changes some bytes. */
static void mutate(uint8_t *d, size_t len, int n) {
  static const uint8_t v[] = {0, 1, 2, 4, 5, 0x7f, 0x80, 0xfe, 0xff};
  while (len > 0 && n-- > 0) {
    uint8_t *b = &d[rnd() % len];
    switch (rnd() % 3) {
      case 0: *b = v[rnd() % sizeof(v)]; break;
      case 1: *b ^= 1 << (rnd() % 8); break;
      case 2: *b = rnd(); break;
    }
  }
}

static size_t add_dhcp_options(uint8_t *d, size_t max, bool server) {
  static const uint8_t ops[] = {0,  1,  3,  6,  15, 42, 50, 51,
                                52, 53, 54, 55, 58, 59, 61, 255};
  size_t n = 0;
  const uint8_t type = (server ? (one_in(2) ? 2 : 5 + rnd() % 2) : 1 + rnd() % 8);
  const uint8_t basic[] = {53, 1, type, 54, 4, 10, 0, 0, 1, 51, 4, 0, 0, 1, 0,
                           1,  4, 255,  255, 255, 0, 3, 4, 10, 0, 0, 1};
  if (!one_in(8)) {
    memcpy(d, basic, sizeof(basic));
    n = (server ? sizeof(basic) : 3);
  }
  for (int i = rnd() % 8; i > 0 && n + 2 < max; i--) {
    const uint8_t op = (one_in(10) ? rnd() : ops[rnd() % sizeof(ops)]);
    uint8_t len = (one_in(3) ? rnd() : (one_in(4) ? 1 : 4 * (rnd() % 4)));
    if (op == 255 && !one_in(4)) continue;
    d[n++] = op;
    if (op == 0) continue;
    d[n++] = len;
    if (len > max - n) len = max - n;
    for (int j = 0; j < len; j++) d[n++] = rnd();
  }
  if (n < max && !one_in(4)) d[n++] = 255;
  return n;
}

static void send_packet(void) {
  uint8_t b[1514] = {0};
  struct netif *n = (one_in(3) ? &s_ap : &s_sta);
  const uint32_t my_ip = (n == &s_ap ? IP(192, 168, 33, 1) : IP(10, 0, 0, 2));
  uint32_t src = (n == &s_ap ? IP(192, 168, 33, 2) : IP(10, 0, 0, 1));
  uint32_t dst = my_ip;
  uint8_t *d = b + 34;
  uint8_t proto = 0;
  size_t dl = 0, opt = 0;
  bool arp = false;
  uint16_t *ck = NULL;
  memcpy(b, n->hwaddr, 6);
  memcpy(b + 6, "\x02\x00\x00\x00\x01", 5);
  b[11] = rnd() % 16;
  if (one_in(8)) { /* IP options */
    opt = 4 * (rnd() % 11);
    for (size_t i = 0; i < opt; i++) d[i] = rnd();
    d += opt;
  }
  const size_t max = b + sizeof(b) - d;
  const char *kinds = getenv("KINDS");
  const int kind = (kinds ? kinds[rnd() % strlen(kinds)] - '0' : rnd() % 10);
  if (kind == 0) {
    arp = true;
    b[12] = 8, b[13] = 6;
    const uint8_t a[] = {0, 1, 8, 0, 6, 4, 0, 1 + rnd() % 3};
    memcpy(b + 14, a, sizeof(a));
    memcpy(b + 22, b + 6, 6);
    memcpy(b + 28, &src, 4);
    memcpy(b + 38, &dst, 4);
    dl = 28;
  } else if (kind <= 5) {
    struct conn *c = &s_conns[rnd() % NUM_CONNS];
    struct tcp_hdr *th = (struct tcp_hdr *) d;
    n = &s_sta;
    memcpy(b, n->hwaddr, 6);
    src = IP(10, 0, 0, 1), dst = IP(10, 0, 0, 2);
    proto = IP_PROTO_TCP;
    int fl = 0, ol = 0;
    if (c->port == 0 || one_in(200)) {
      memset(c, 0, sizeof(*c));
      c->port = 1024 + rnd() % 60000;
      c->seq = rnd();
    }
    if (!c->synack) {
      fl = TCP_SYN;
    } else {
      fl = TCP_ACK | (one_in(2) ? TCP_PSH : 0) | (one_in(20) ? TCP_FIN : 0) |
           (one_in(40) ? TCP_RST : 0) | (one_in(40) ? TCP_SYN : 0) |
           (one_in(40) ? TCP_URG : 0);
      if (one_in(2)) dl = rnd() % (one_in(3) ? 1400 : 50);
    }
    if (one_in(4) || (fl & TCP_SYN)) {
      ol = 4 * (rnd() % 11);
      for (int i = 0; i < ol; i++) d[20 + i] = (one_in(2) ? rnd() : rnd() % 5);
      if (ol >= 4 && one_in(2)) {
        memcpy(d + 20, "\x02\x04", 2);
        d[22] = rnd() % 6;
        d[23] = rnd();
      }
    }
    if (dl > max - 20 - ol) dl = max - 20 - ol;
    uint32_t seq = c->seq, ack = c->ack;
    if (one_in(8)) seq += rnd() % 4000 - 2000; /* out of order, retransmit */
    if (one_in(16)) ack += rnd() % 4000 - 2000;
    th->src = htons(c->port);
    th->dest = PP_HTONS(80);
    th->seqno = htonl(seq);
    th->ackno = htonl(ack);
    TCPH_HDRLEN_FLAGS_SET(th, (5 + ol / 4), fl);
    th->wnd = htons(one_in(8) ? rnd() % 100 : rnd());
    if (seq == c->seq) {
      c->seq += dl + ((fl & (TCP_SYN | TCP_FIN)) != 0);
    }
    dl += 20 + ol;
    ck = &th->chksum;
  } else if (kind == 6) {
    const uint8_t types[] = {8, 0, 3, 5, 11};
    proto = IP_PROTO_ICMP;
    dl = 8 + rnd() % (one_in(4) ? 1400 : 60);
    if (dl > max) dl = max;
    d[0] = types[rnd() % sizeof(types)];
    if (d[0] == 3) d[1] = 4, d[6] = rnd() % 6, d[7] = rnd();
    ck = (uint16_t *) (d + 2);
  } else if (kind == 7) {
    const uint32_t groups[] = {IP(224, 0, 0, 1), IP(224, 0, 0, 251),
                               IP(239, 1, 2, 3)};
    proto = IP_PROTO_IGMP;
    dl = 8;
    d[0] = (one_in(2) ? 0x11 : 0x16);
    d[1] = rnd();
    memcpy(d + 4, &groups[rnd() % 3], 4);
    dst = groups[rnd() % 3];
    ck = (uint16_t *) (d + 2);
  } else {
    struct udp_hdr *uh = (struct udp_hdr *) d;
    proto = IP_PROTO_UDP;
    uh->src = htons(rnd());
    uh->dest = PP_HTONS(5353);
    dl = rnd() % (one_in(4) ? 1400 : 60);
    if (one_in(4)) dst = (one_in(2) ? IP(224, 0, 0, 251) : 0xffffffff);
    if (kind == 9) { /* DHCP */
      uint8_t *m = d + 8;
      const bool server = (n == &s_sta);
      uh->src = (server ? PP_HTONS(67) : PP_HTONS(68));
      uh->dest = (server ? PP_HTONS(68) : PP_HTONS(67));
      if (one_in(2)) dst = 0xffffffff;
      if (!server && one_in(2)) src = 0;
      m[0] = (server ? 2 : 1), m[1] = 1, m[2] = 6;
      if (server) memcpy(m + 4, &s_dhcp_xid, 4);
      const uint32_t yi = (one_in(4) ? rnd() : IP(10, 0, 0, 2));
      memcpy(m + 16, &yi, 4);
      memcpy(m + 28, (server ? n->hwaddr : b + 6), 6);
      if (one_in(4)) {
        for (int i = 0; i < 192; i++) m[44 + i] = (one_in(2) ? rnd() : rnd() % 60);
      }
      memcpy(m + 236, "\x63\x82\x53\x63", 4);
      dl = 240 + add_dhcp_options(m + 240, max - 8 - 240, server);
      if (one_in(6)) dl = rnd() % dl;
      if (one_in(6)) dl = 240 + rnd() % (max - 8 - 240);
    }
    if (dl > max - 8) dl = max - 8;
    dl += 8;
    uh->len = htons(dl);
    ck = &uh->chksum;
  }
  const bool bad = one_in(4);
  if (bad) mutate(arp ? b + 14 : d, LWIP_MIN(dl, 80), 1 + rnd() % 3);
  size_t len = 14 + dl;
  if (!arp) {
    struct ip_hdr *ih = (struct ip_hdr *) (b + 14);
    b[12] = 8, b[13] = 0;
    len += 20 + opt;
    IPH_VHLTOS_SET(ih, 4, (20 + opt) / 4, 0);
    IPH_LEN_SET(ih, htons(20 + opt + dl));
    IPH_TTL_SET(ih, 64);
    IPH_PROTO_SET(ih, proto);
    memcpy(&ih->src, &src, 4);
    memcpy(&ih->dest, &dst, 4);
    /* Use correct checksums so that packets are not just dropped. */
    if (!one_in(20)) {
      uint32_t sum = 0;
      *ck = 0;
      if (dl & 1) d[dl] = 0;
      if (proto == IP_PROTO_TCP || proto == IP_PROTO_UDP) {
        sum = htons(proto) + htons(dl);
        sum += (src & 0xffff) + (src >> 16) + (dst & 0xffff) + (dst >> 16);
      }
      for (size_t i = 0; i < dl; i += 2) {
        uint16_t w;
        memcpy(&w, d + i, 2);
        sum += w;
      }
      while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
      *ck = ~sum;
    }
    if (one_in(12)) mutate(b + 14, 20, 1 + rnd() % 2);
    IPH_CHKSUM_SET(ih, 0);
    size_t hl = IPH_HL(ih) * 4;
    IPH_CHKSUM_SET(ih, inet_chksum(ih, LWIP_MIN(hl, len - 14)));
  }
  if (one_in(20)) len = 1 + rnd() % len; /* truncated */
  input(n, b, len);
}

static struct tcp_pcb *s_window_pcb;

static err_t window_recv_cb(void *arg, struct tcp_pcb *pcb, struct pbuf *p,
                            err_t err) {
  if (p != NULL) pbuf_free(p); /* Window remains closed, no tcp_recved(). */
  return ERR_OK;
}

static err_t window_accept_cb(void *arg, struct tcp_pcb *pcb, err_t err) {
  s_window_pcb = pcb;
  tcp_recv(pcb, window_recv_cb);
  return ERR_OK;
}

static void send_segment(uint32_t seq, uint32_t ack, int fl, size_t dl) {
  uint8_t b[1514] = {0};
  struct ip_hdr *ih = (struct ip_hdr *) (b + 14);
  struct tcp_hdr *th = (struct tcp_hdr *) (b + 34);
  struct ip_addr src = {IP(10, 0, 0, 1)}, dst = {IP(10, 0, 0, 2)};
  memcpy(b, s_sta.hwaddr, 6);
  b[6] = 2, b[12] = 8;
  IPH_VHLTOS_SET(ih, 4, 5, 0);
  IPH_LEN_SET(ih, htons(40 + dl));
  IPH_TTL_SET(ih, 64);
  IPH_PROTO_SET(ih, IP_PROTO_TCP);
  memcpy(&ih->src, &src, 4);
  memcpy(&ih->dest, &dst, 4);
  IPH_CHKSUM_SET(ih, inet_chksum(ih, 20));
  th->src = PP_HTONS(999);
  th->dest = PP_HTONS(81);
  th->seqno = htonl(seq);
  th->ackno = htonl(ack);
  TCPH_HDRLEN_FLAGS_SET(th, 5, fl);
  th->wnd = 0xffff;
  struct pbuf *p = pbuf_alloc(PBUF_RAW, 20 + dl, PBUF_RAM);
  memcpy(p->payload, th, 20 + dl);
  th->chksum = inet_chksum_pseudo(p, &src, &dst, IP_PROTO_TCP, 20 + dl);
  pbuf_free(p);
  input(&s_sta, b, 54 + dl);
}

/* CVE-2026-147166: segments out of order that end outside of the window. */
static bool test_window(int extra, int fin) {
  const uint32_t seq = 1000;
  struct tcp_pcb *l = tcp_new();
  tcp_bind(l, IP_ADDR_ANY, 81);
  l = tcp_listen(l);
  tcp_accept(l, window_accept_cb);
  s_window_pcb = NULL;
  send_segment(seq, 0, TCP_SYN, 0);
  const uint32_t ack = tcp_active_pcbs->snd_nxt;
  send_segment(seq + 1, ack, TCP_ACK, 0);
  struct tcp_pcb *pcb = s_window_pcb;
  bool ok = false;
  if (pcb != NULL) {
    const uint32_t start = pcb->rcv_nxt, wnd = pcb->rcv_wnd;
    const uint32_t len = 1000;
    uint32_t pos = 0;
    /* Leave some space at the beginning, then fill the window and more. */
    const uint32_t first = wnd + extra - len;
    send_segment(start + first, ack, TCP_ACK | (fin ? TCP_FIN : 0), len);
    while (pos < first) {
      const uint32_t n = LWIP_MIN(first - pos, 1400);
      send_segment(start + pos, ack, TCP_ACK, n);
      pos += n;
    }
    ok = (pcb->rcv_wnd <= wnd && pcb->rcv_nxt - start <= wnd);
    printf("Window %u, %d more%s: received %u, window now %u\n", wnd, extra,
           (fin ? " and FIN" : ""), pcb->rcv_nxt - start, pcb->rcv_wnd);
    tcp_abort(pcb);
  }
  tcp_close(l);
  return ok;
}

int main(int argc, char **argv) {
  const uint64_t seed = (argc > 1 ? strtoull(argv[1], NULL, 0) : 1);
  const long num = (argc > 2 ? atol(argv[2]) : 1000000);
  struct ip_addr ip, mask, gw;
  setvbuf(stdout, NULL, _IOLBF, 0);
  s_rnd = seed * 0x9E3779B97F4A7C15ULL + 1;
  lwip_init();
  mask.addr = IP(255, 255, 255, 0);
  ip.addr = IP(192, 168, 33, 1);
  gw = ip;
  netif_add(&s_ap, &ip, &mask, &gw, NULL, netif_init_cb, ethernet_input);
  netif_set_up(&s_ap);
  struct ip_info info = {.ip = ip, .netmask = mask, .gw = gw};
  dhcps_start(&info);
  ip.addr = IP(10, 0, 0, 2);
  gw.addr = IP(10, 0, 0, 1);
  netif_add(&s_sta, &ip, &mask, &gw, NULL, netif_init_cb, ethernet_input);
  netif_set_default(&s_sta);
  netif_set_up(&s_sta);
  igmp_start(&s_sta);
  ip.addr = IP(224, 0, 0, 251);
  igmp_joingroup(IP_ADDR_ANY, &ip);

  struct tcp_pcb *l = tcp_new();
  tcp_bind(l, IP_ADDR_ANY, 80);
  l = tcp_listen(l);
  tcp_accept(l, accept_cb);
  for (int extra = 0; extra < 4; extra++) {
    if (!test_window(extra * extra * 100, 0) || !test_window(extra, 1)) {
      printf("FAIL: data outside of the TCP window is accepted\n");
      return 1;
    }
  }

  struct udp_pcb *u = udp_new();
  udp_bind(u, IP_ADDR_ANY, 5353);
  udp_recv(u, udp_recv_cb, NULL);

  for (long i = 0; i < num; i++) {
    /* Periods with DHCP client in various states and lack of memory. */
    if (i % 5000 == 1000) dhcp_start(&s_sta);
    if (i % 5000 == 2000) {
      if (s_sta.dhcp != NULL && s_sta.dhcp->state == DHCP_BOUND) s_bound++;
      s_fail_allocs = false;
      dhcp_stop(&s_sta);
      ip.addr = IP(10, 0, 0, 2);
      gw.addr = IP(10, 0, 0, 1);
      netif_set_addr(&s_sta, &ip, &mask, &gw);
      netif_set_up(&s_sta);
    }
    s_fail_allocs = (i % 20000 > 15000);
    send_packet();
    if (one_in(20)) tcp_tmr();
    if (one_in(100)) etharp_tmr();
    if (one_in(50)) igmp_tmr();
    if (one_in(50)) dhcp_fine_tmr();
    if (one_in(5000)) dhcp_coarse_tmr();
    if (one_in(5000)) dhcps_coarse_tmr();
    if (s_sta.mtu < 576) {
      printf("FAIL: MTU has been set to %d\n", s_sta.mtu);
      return 1;
    }
  }
  printf(
      "seed %llu: %ld packets in, %zu out; TCP conns %zu segs %zu; UDP %zu; "
      "DHCP bound %zu, served %zu; %zu allocations\n",
      (unsigned long long) seed, num, s_tx, s_established, s_tcp_rx, s_udp_rx,
      s_bound, s_dhcps_tx, s_allocs);
  if (!s_established || !s_tcp_rx || !s_udp_rx || !s_bound || !s_dhcps_tx) {
    printf("FAIL: not everything has been tested\n");
    return 1;
  }
  printf("PASS\n");
  return 0;
}
