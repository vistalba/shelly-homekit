/*
 * Network backend for Mongoose 7 on top of the raw (callback) lwIP API.
 *
 * Mongoose 7 ships backends for BSD sockets and for its own TCP/IP stack.
 * Neither suits our devices: ESP8266 has no sockets at all and on ESP32 they
 * cost too much memory. This file provides what upstream's sock.c does.
 *
 * Threading: lwIP callbacks run on the TCP/IP thread (on ESP8266 there is only
 * one), everything else runs on the Mongoose OS task. The two only share
 * struct lwip_conn:
 *  - `pcb` is only ever dereferenced on the TCP/IP thread.
 *  - receive queues are protected by s_lock.
 *  - status flags are only set by callbacks and only read by the poller.
 * A lwip_conn is freed by the Mongoose OS task, after the TCP/IP thread has
 * detached the callbacks from the pcb. So callbacks never see a stale pointer.
 */

#include "mongoose.h"

#if CS_PLATFORM == CS_P_ESP8266 || CS_PLATFORM == CS_P_ESP32

#include "mgos_mongoose_lwip.h"
#include "mgos_mongoose_net.h"

#include "common/cs_dbg.h"

#include "mgos_system.h"
#include "mgos_time.h"

#include "lwip/err.h"
#include "lwip/igmp.h"
#include "lwip/ip.h"
#include "lwip/ip_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#if CS_PLATFORM == CS_P_ESP8266
#include "lwip/tcp_impl.h"
#else
#include "lwip/priv/tcp_priv.h"
#include "lwip/priv/tcpip_priv.h"
#endif
#include "lwip/udp.h"

#include "lwip/init.h"

#ifndef LWIP_VERSION_MAJOR
#define LWIP_VERSION_MAJOR 1
#endif

#if LWIP_VERSION_MAJOR >= 2
#define ADDR_GET(a) ip_addr_get_ip4_u32(a)
#define ADDR_SET(a, v) ip_addr_set_ip4_u32_val(*(a), (v))
typedef ip4_addr_t group_addr_t;
#else
#define ADDR_GET(a) ((a)->addr)
#define ADDR_SET(a, v) ((a)->addr = (v))
typedef ip_addr_t group_addr_t;
#endif

/* Max amount of data moved to the connection's buffer in one go. */
#define RX_CHUNK 1460
/* Max number of datagrams waiting to be processed, per connection. */
#define MAX_UDP_QUEUE 6
/* Max number of accepted connections waiting to be processed, per listener. */
#define MAX_ACCEPT_QUEUE 6
/*
 * ESP8266 SDK has very few receive buffers. If we hold on to too many of them,
 * reception stops entirely. Data in excess of this is moved to the heap.
 */
#define MAX_HELD_PBUFS 3

#define KEEPALIVE_IDLE_MS 60000
#define KEEPALIVE_INTVL_MS 10000
#define KEEPALIVE_COUNT 6

struct udp_pkt {
  struct udp_pkt *next;
  struct pbuf *p;
  struct mg_addr src;
  uint32_t local_ip;
};

struct lwip_conn {
  struct lwip_conn *next; /* In the accept queue */
  struct mg_mgr *mgr;
  union {
    struct tcp_pcb *tcp;
    struct udp_pcb *udp;
  } pcb;
  union {
    struct {
      struct pbuf *head;
      size_t ofs;
    } tcp;
    struct {
      struct udp_pkt *head;
      int count;
    } udp;
    struct {
      struct lwip_conn *head;
      int count;
    } accept;
  } rx;
  struct mg_addr loc, rem;
  err_t err;
  volatile bool connected; /* Outgoing connection was established */
  volatile bool eof;       /* Remote side will not send any more data */
  volatile bool failed;    /* Connection is dead, pcb is gone */
};

void mg_lwip_mgr_schedule_poll(struct mg_mgr *mgr);

static struct mgos_rlock_type *s_lock;
static bool s_active;

void mgos_mongoose_net_init(void) {
  if (s_lock == NULL) s_lock = mgos_rlock_create();
}

bool mgos_mongoose_net_was_active(void) {
  return s_active;
}

uint64_t mg_millis(void) {
  return (uint64_t) mgos_uptime_micros() / 1000;
}

int mg_ssl_if_mbed_random(void *ctx, unsigned char *buf, size_t len);

bool mg_random(void *buf, size_t len) {
  return mg_ssl_if_mbed_random(NULL, (unsigned char *) buf, len) == 0;
}

/* Execution of code on the TCP/IP thread. */

typedef void (*tcpip_fn_t)(void *arg);

#if CS_PLATFORM == CS_P_ESP8266
static void run_on_tcpip(tcpip_fn_t fn, void *arg) {
  fn(arg);
}
#else
struct tcpip_call {
  struct tcpip_api_call_data base; /* Must be first */
  tcpip_fn_t fn;
  void *arg;
};

static err_t tcpip_call_tramp(struct tcpip_api_call_data *data) {
  struct tcpip_call *call = (struct tcpip_call *) data;
  call->fn(call->arg);
  return ERR_OK;
}

static void run_on_tcpip(tcpip_fn_t fn, void *arg) {
  struct tcpip_call call;
  memset(&call, 0, sizeof(call));
  call.fn = fn;
  call.arg = arg;
  tcpip_api_call(tcpip_call_tramp, &call.base);
}
#endif

static struct lwip_conn *get_lc(const struct mg_connection *c) {
  if (c->fd == (void *) (size_t) MG_INVALID_SOCKET) return NULL;
  return (struct lwip_conn *) c->fd;
}

static struct lwip_conn *new_lc(struct mg_mgr *mgr) {
  struct lwip_conn *lc = (struct lwip_conn *) calloc(1, sizeof(*lc));
  if (lc != NULL) lc->mgr = mgr;
  return lc;
}

static void set_addr(struct mg_addr *a, uint32_t ip, uint16_t port) {
  memset(a, 0, sizeof(*a));
  a->addr.ip4 = ip;
  a->port = mg_htons(port);
}

/* Move data to the heap, to release a buffer that belongs to the driver. */
static struct pbuf *pbuf_to_heap(struct pbuf *p) {
  struct pbuf *np = pbuf_alloc(PBUF_RAW, p->tot_len, PBUF_RAM);
  if (np == NULL) return p;
  if (pbuf_copy(np, p) != ERR_OK) {
    pbuf_free(np);
    return p;
  }
  pbuf_free(p);
  return np;
}

/* TCP callbacks, run on the TCP/IP thread. */

static void tcp_err_cb(void *arg, err_t err) {
  struct lwip_conn *lc = (struct lwip_conn *) arg;
  if (lc == NULL) return;
  lc->pcb.tcp = NULL; /* Has already been freed. */
  lc->err = err;
  lc->failed = true;
  mg_lwip_mgr_schedule_poll(lc->mgr);
}

static err_t tcp_recv_cb(void *arg, struct tcp_pcb *pcb, struct pbuf *p,
                         err_t err) {
  struct lwip_conn *lc = (struct lwip_conn *) arg;
  if (lc == NULL) {
    /* Not possible, but better safe than sorry. */
    if (p != NULL) {
      tcp_recved(pcb, p->tot_len);
      pbuf_free(p);
    }
    return ERR_OK;
  }
  if (p == NULL) {
    lc->eof = true;
  } else {
    mgos_rlock(s_lock);
    if (lc->rx.tcp.head == NULL) {
      lc->rx.tcp.head = p;
      lc->rx.tcp.ofs = 0;
    } else {
      if (pbuf_clen(lc->rx.tcp.head) >= MAX_HELD_PBUFS) p = pbuf_to_heap(p);
      pbuf_cat(lc->rx.tcp.head, p);
    }
    mgos_runlock(s_lock);
  }
  mg_lwip_mgr_schedule_poll(lc->mgr);
  (void) err;
  return ERR_OK;
}

static err_t tcp_sent_cb(void *arg, struct tcp_pcb *pcb, u16_t len) {
  struct lwip_conn *lc = (struct lwip_conn *) arg;
  if (lc != NULL) mg_lwip_mgr_schedule_poll(lc->mgr);
  (void) pcb;
  (void) len;
  return ERR_OK;
}

static void setup_tcp_pcb(struct tcp_pcb *pcb, struct lwip_conn *lc) {
  tcp_arg(pcb, lc);
  tcp_err(pcb, tcp_err_cb);
  tcp_recv(pcb, tcp_recv_cb);
  tcp_sent(pcb, tcp_sent_cb);
#if CS_PLATFORM != CS_P_ESP8266
  tcp_nagle_disable(pcb);
#endif
#if LWIP_TCP_KEEPALIVE
  pcb->keep_idle = KEEPALIVE_IDLE_MS;
  pcb->keep_intvl = KEEPALIVE_INTVL_MS;
  pcb->keep_cnt = KEEPALIVE_COUNT;
#else
#warning LWIP_TCP_KEEPALIVE is disabled
#endif
  pcb->so_options |= SOF_KEEPALIVE;
}

static err_t tcp_connected_cb(void *arg, struct tcp_pcb *pcb, err_t err) {
  struct lwip_conn *lc = (struct lwip_conn *) arg;
  if (lc == NULL) return ERR_OK;
  set_addr(&lc->loc, ADDR_GET(&pcb->local_ip), pcb->local_port);
  lc->connected = true;
  mg_lwip_mgr_schedule_poll(lc->mgr);
  (void) err;
  return ERR_OK;
}

static err_t tcp_accept_cb(void *arg, struct tcp_pcb *pcb, err_t err) {
  struct lwip_conn *llc = (struct lwip_conn *) arg, *lc = NULL;
  if (pcb == NULL) return ERR_VAL;
#if LWIP_VERSION_MAJOR < 2
  if (llc != NULL) tcp_accepted(llc->pcb.tcp);
#endif
  if (err != ERR_OK || llc == NULL || llc->rx.accept.count >= MAX_ACCEPT_QUEUE ||
      (lc = new_lc(llc->mgr)) == NULL) {
    tcp_abort(pcb);
    return ERR_ABRT;
  }
  lc->pcb.tcp = pcb;
  set_addr(&lc->loc, ADDR_GET(&pcb->local_ip), pcb->local_port);
  set_addr(&lc->rem, ADDR_GET(&pcb->remote_ip), pcb->remote_port);
  /* Data may start arriving as soon as we return. */
  setup_tcp_pcb(pcb, lc);
  mgos_rlock(s_lock);
  {
    struct lwip_conn **p = &llc->rx.accept.head;
    while (*p != NULL) p = &(*p)->next;
    *p = lc;
    llc->rx.accept.count++;
  }
  mgos_runlock(s_lock);
  mg_lwip_mgr_schedule_poll(llc->mgr);
  return ERR_OK;
}

/* UDP callbacks, run on the TCP/IP thread. */

#if LWIP_VERSION_MAJOR >= 2
static void udp_recv_cb(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                        const ip_addr_t *addr, u16_t port)
#else
static void udp_recv_cb(void *arg, struct udp_pcb *pcb, struct pbuf *p,
                        ip_addr_t *addr, u16_t port)
#endif
{
  struct lwip_conn *lc = (struct lwip_conn *) arg;
  struct udp_pkt *pkt = NULL;
  const struct netif *nif = ip_current_netif();
  if (lc == NULL || lc->rx.udp.count >= MAX_UDP_QUEUE ||
      (pkt = (struct udp_pkt *) calloc(1, sizeof(*pkt))) == NULL) {
    pbuf_free(p);
    return;
  }
  set_addr(&pkt->src, ADDR_GET(addr), port);
  if (nif != NULL) pkt->local_ip = ADDR_GET(&nif->ip_addr);
  mgos_rlock(s_lock);
  {
    if (lc->rx.udp.count > 0) p = pbuf_to_heap(p);
    pkt->p = p;
    struct udp_pkt **pp = &lc->rx.udp.head;
    while (*pp != NULL) pp = &(*pp)->next;
    *pp = pkt;
    lc->rx.udp.count++;
  }
  mgos_runlock(s_lock);
  mg_lwip_mgr_schedule_poll(lc->mgr);
  (void) pcb;
}

/* Opening of connections. */

struct open_ctx {
  struct lwip_conn *lc;
  bool is_udp;
  bool ok;
};

static void listen_tcpip(void *arg) {
  struct open_ctx *ctx = (struct open_ctx *) arg;
  struct lwip_conn *lc = ctx->lc;
  ip_addr_t ip;
  memset(&ip, 0, sizeof(ip));
  ADDR_SET(&ip, lc->loc.addr.ip4);
  const uint16_t port = mg_ntohs(lc->loc.port);
  if (ctx->is_udp) {
    struct udp_pcb *pcb = udp_new();
    if (pcb == NULL) return;
    if (udp_bind(pcb, &ip, port) != ERR_OK) {
      udp_remove(pcb);
      return;
    }
    udp_recv(pcb, udp_recv_cb, lc);
    lc->pcb.udp = pcb;
  } else {
    struct tcp_pcb *pcb = tcp_new(), *lpcb = NULL;
    if (pcb == NULL) return;
    if (tcp_bind(pcb, &ip, port) != ERR_OK ||
        (lpcb = tcp_listen(pcb)) == NULL) {
      tcp_close(pcb);
      return;
    }
    tcp_arg(lpcb, lc);
    lc->pcb.tcp = lpcb;
    tcp_accept(lpcb, tcp_accept_cb);
  }
  ctx->ok = true;
}

bool mg_open_listener(struct mg_connection *c, const char *url) {
  struct open_ctx ctx;
  memset(&ctx, 0, sizeof(ctx));
  c->loc.port = mg_htons(mg_url_port(url));
  if (!mg_aton(mg_url_host(url), &c->loc) || c->loc.is_ip6) return false;
  ctx.is_udp = (strncmp(url, "udp:", 4) == 0);
  ctx.lc = new_lc(c->mgr);
  if (ctx.lc == NULL) return false;
  ctx.lc->loc = c->loc;
  run_on_tcpip(listen_tcpip, &ctx);
  if (!ctx.ok) {
    free(ctx.lc);
    return false;
  }
  c->fd = ctx.lc;
  return true;
}

static void connect_tcpip(void *arg) {
  struct open_ctx *ctx = (struct open_ctx *) arg;
  struct lwip_conn *lc = ctx->lc;
  ip_addr_t ip;
  memset(&ip, 0, sizeof(ip));
  ADDR_SET(&ip, lc->rem.addr.ip4);
  const uint16_t port = mg_ntohs(lc->rem.port);
  if (ctx->is_udp) {
    struct udp_pcb *pcb = udp_new();
    if (pcb == NULL) return;
    /* Connecting makes lwIP drop datagrams that come from anyone else. */
    if (udp_bind(pcb, IP_ADDR_ANY, 0) != ERR_OK ||
        udp_connect(pcb, &ip, port) != ERR_OK) {
      udp_remove(pcb);
      return;
    }
    udp_recv(pcb, udp_recv_cb, lc);
    lc->pcb.udp = pcb;
    set_addr(&lc->loc, ADDR_GET(&pcb->local_ip), pcb->local_port);
  } else {
    struct tcp_pcb *pcb = tcp_new();
    if (pcb == NULL) return;
    setup_tcp_pcb(pcb, lc);
    lc->pcb.tcp = pcb;
    if (tcp_bind(pcb, IP_ADDR_ANY, 0) != ERR_OK ||
        tcp_connect(pcb, &ip, port, tcp_connected_cb) != ERR_OK) {
      lc->pcb.tcp = NULL;
      tcp_arg(pcb, NULL);
      tcp_err(pcb, NULL);
      tcp_abort(pcb);
      return;
    }
  }
  ctx->ok = true;
}

void mg_connect_resolved(struct mg_connection *c) {
  struct open_ctx ctx;
  memset(&ctx, 0, sizeof(ctx));
  c->is_resolving = 0;
  ctx.is_udp = c->is_udp;
  ctx.lc = new_lc(c->mgr);
  if (ctx.lc == NULL) {
    mg_error(c, "OOM");
    return;
  }
  ctx.lc->rem = c->rem;
  run_on_tcpip(connect_tcpip, &ctx);
  if (!ctx.ok) {
    free(ctx.lc);
    mg_error(c, "connect");
    return;
  }
  c->fd = ctx.lc;
  mg_call(c, MG_EV_RESOLVE, NULL);
  if (c->is_udp) {
    c->loc = ctx.lc->loc;
    mg_call(c, MG_EV_CONNECT, NULL);
  } else {
    c->is_connecting = 1;
  }
}

/* Closing of connections. */

struct close_ctx {
  struct lwip_conn *lc;
  bool is_udp;
  bool is_listener;
};

static void close_tcp_pcb(struct lwip_conn *lc, bool abort) {
  struct tcp_pcb *pcb = lc->pcb.tcp;
  if (pcb == NULL) return;
  lc->pcb.tcp = NULL;
  tcp_arg(pcb, NULL);
  tcp_err(pcb, NULL);
  tcp_recv(pcb, NULL);
  tcp_sent(pcb, NULL);
  if (lc->rx.tcp.head != NULL) {
    /*
     * If there is received data that was not acknowledged, lwIP resets the
     * connection and the remote side may never see the end of our response.
     */
    tcp_recved(pcb, lc->rx.tcp.head->tot_len - lc->rx.tcp.ofs);
  }
  if (abort || tcp_close(pcb) != ERR_OK) tcp_abort(pcb);
}

static void free_tcp_rx(struct lwip_conn *lc) {
  if (lc->rx.tcp.head != NULL) pbuf_free(lc->rx.tcp.head);
  lc->rx.tcp.head = NULL;
}

static void close_tcpip(void *arg) {
  struct close_ctx *ctx = (struct close_ctx *) arg;
  struct lwip_conn *lc = ctx->lc;
  if (ctx->is_udp) {
    if (lc->pcb.udp != NULL) udp_remove(lc->pcb.udp);
    while (lc->rx.udp.head != NULL) {
      struct udp_pkt *pkt = lc->rx.udp.head;
      lc->rx.udp.head = pkt->next;
      pbuf_free(pkt->p);
      free(pkt);
    }
  } else if (ctx->is_listener) {
    if (lc->pcb.tcp != NULL) {
      tcp_arg(lc->pcb.tcp, NULL);
      tcp_accept(lc->pcb.tcp, NULL);
      tcp_close(lc->pcb.tcp);
    }
    while (lc->rx.accept.head != NULL) {
      struct lwip_conn *nlc = lc->rx.accept.head;
      lc->rx.accept.head = nlc->next;
      close_tcp_pcb(nlc, true /* abort */);
      free_tcp_rx(nlc);
      free(nlc);
    }
  } else {
    close_tcp_pcb(lc, false /* abort */);
    free_tcp_rx(lc);
  }
}

static void close_conn(struct mg_connection *c) {
  struct lwip_conn *lc = get_lc(c);
  if (lc != NULL) {
    struct close_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.lc = lc;
    ctx.is_udp = c->is_udp;
    ctx.is_listener = c->is_listening;
    run_on_tcpip(close_tcpip, &ctx);
    c->fd = (void *) (size_t) MG_INVALID_SOCKET;
    free(lc);
  }
  mg_close_conn(c);
}

/* Sending. */

struct tcp_send_ctx {
  struct lwip_conn *lc;
  const void *buf;
  size_t len;
  long res;
};

static void tcp_send_tcpip(void *arg) {
  struct tcp_send_ctx *ctx = (struct tcp_send_ctx *) arg;
  struct tcp_pcb *pcb = ctx->lc->pcb.tcp;
  size_t len = ctx->len;
  if (pcb == NULL) {
    ctx->res = MG_IO_ERR;
    return;
  }
  ctx->res = MG_IO_WAIT;
#if CS_PLATFORM == CS_P_ESP8266
  /*
   * Memory is scarce, so we only allow one segment in flight at any time.
   * This makes sending slower but keeps the memory footprint small.
   */
  if (pcb->unacked != NULL) return;
  if (len > TCP_MSS) len = TCP_MSS;
#endif
  if (len > tcp_sndbuf(pcb)) len = tcp_sndbuf(pcb);
  if (len == 0 || pcb->unsent != NULL) {
    tcp_output(pcb);
    return;
  }
  switch (tcp_write(pcb, ctx->buf, len, TCP_WRITE_FLAG_COPY)) {
    case ERR_OK:
      ctx->res = (long) len;
      break;
    case ERR_MEM:
      /* Will be retried. */
      break;
    default:
      ctx->res = MG_IO_ERR;
      break;
  }
  tcp_output(pcb);
}

struct udp_send_ctx {
  struct lwip_conn *lc;
  const void *buf;
  size_t len;
  const struct mg_addr *dst;
  uint32_t local_ip;
  bool ok;
};

static void udp_send_tcpip(void *arg) {
  struct udp_send_ctx *ctx = (struct udp_send_ctx *) arg;
  ip_addr_t ip;
  struct netif *nif = NULL;
  if (ctx->lc->pcb.udp == NULL) return;
  if (ctx->local_ip != 0) {
    for (nif = netif_list; nif != NULL; nif = nif->next) {
      if (ADDR_GET(&nif->ip_addr) == ctx->local_ip) break;
    }
    if (nif == NULL) return;
  }
  struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, ctx->len, PBUF_RAM);
  if (p == NULL) return;
  memset(&ip, 0, sizeof(ip));
  ADDR_SET(&ip, ctx->dst->addr.ip4);
  const uint16_t port = mg_ntohs(ctx->dst->port);
  if (pbuf_take(p, ctx->buf, ctx->len) == ERR_OK) {
    err_t err = (nif != NULL
                     ? udp_sendto_if(ctx->lc->pcb.udp, p, &ip, port, nif)
                     : udp_sendto(ctx->lc->pcb.udp, p, &ip, port));
    ctx->ok = (err == ERR_OK);
  }
  pbuf_free(p);
}

bool mgos_mongoose_udp_send_from(struct mg_connection *c,
                                 const struct mg_addr *dst, uint32_t local_ip,
                                 const void *buf, size_t len) {
  struct udp_send_ctx ctx;
  memset(&ctx, 0, sizeof(ctx));
  ctx.lc = get_lc(c);
  if (ctx.lc == NULL || !c->is_udp || len > 0xffff) return false;
  ctx.buf = buf;
  ctx.len = len;
  ctx.dst = dst;
  ctx.local_ip = local_ip;
  run_on_tcpip(udp_send_tcpip, &ctx);
  return ctx.ok;
}

long mg_io_send(struct mg_connection *c, const void *buf, size_t len) {
  struct lwip_conn *lc = get_lc(c);
  if (lc == NULL) return MG_IO_ERR;
  if (c->is_udp) {
    return mgos_mongoose_udp_send_from(c, &c->rem, 0, buf, len) ? (long) len
                                                                : MG_IO_ERR;
  }
  struct tcp_send_ctx ctx;
  memset(&ctx, 0, sizeof(ctx));
  ctx.lc = lc;
  ctx.buf = buf;
  ctx.len = len;
  run_on_tcpip(tcp_send_tcpip, &ctx);
  return ctx.res;
}

bool mg_send(struct mg_connection *c, const void *buf, size_t len) {
  if (c->is_udp) {
    /* A datagram that got lost is not a reason to close the connection. */
    return mg_io_send(c, buf, len) > 0;
  }
  return len == 0 || mg_iobuf_add(&c->send, c->send.len, buf, len) > 0;
}

static void write_conn(struct mg_connection *c) {
  long n = mg_io_send(c, c->send.buf, c->send.len);
  if (n == MG_IO_WAIT) return;
  if (n <= 0) {
    c->is_closing = 1;
    return;
  }
  mg_iobuf_del(&c->send, 0, (size_t) n);
  if (c->send.len == 0) mg_iobuf_free(&c->send);
  mg_call(c, MG_EV_WRITE, &n);
  s_active = true;
}

/* Receiving. */

/* Appends data to the receive buffer and lets the handlers have it. */
static void deliver(struct mg_connection *c, size_t len) {
  long n = (long) len;
  c->recv.len += len;
  s_active = true;
  mg_call(c, MG_EV_READ, &n);
  if (c->recv.len == 0) mg_iobuf_free(&c->recv);
}

static bool reserve(struct mg_connection *c, size_t len) {
  const size_t need = c->recv.len + len;
  return (c->recv.size >= need || mg_iobuf_resize(&c->recv, need));
}

struct tcp_recved_ctx {
  struct lwip_conn *lc;
  size_t len;
};

static void tcp_recved_tcpip(void *arg) {
  struct tcp_recved_ctx *ctx = (struct tcp_recved_ctx *) arg;
  if (ctx->lc->pcb.tcp != NULL) tcp_recved(ctx->lc->pcb.tcp, ctx->len);
}

static void read_tcp_conn(struct mg_connection *c, struct lwip_conn *lc) {
  /* The order is important: if eof is set, there won't be any more data. */
  const bool eof = lc->eof || lc->failed;
  size_t len = 0;
  if (c->is_full) return;
  mgos_rlock(s_lock);
  if (lc->rx.tcp.head != NULL) {
    len = lc->rx.tcp.head->tot_len - lc->rx.tcp.ofs;
    if (len > RX_CHUNK) len = RX_CHUNK;
  }
  mgos_runlock(s_lock);
  if (len == 0) {
    if (eof && lc->failed) {
      c->is_closing = 1;
    } else if (eof) {
      c->is_draining = 1;
    }
    return;
  }
  if (c->recv.len + len > MG_MAX_RECV_SIZE) {
    mg_error(c, "MG_MAX_RECV_SIZE");
    return;
  }
  if (!reserve(c, len)) return; /* Out of memory, will be retried. */
  mgos_rlock(s_lock);
  pbuf_copy_partial(lc->rx.tcp.head, c->recv.buf + c->recv.len, len,
                    lc->rx.tcp.ofs);
  lc->rx.tcp.ofs += len;
  while (lc->rx.tcp.head != NULL &&
         lc->rx.tcp.ofs >= lc->rx.tcp.head->len) {
    struct pbuf *p = lc->rx.tcp.head, *next = p->next;
    lc->rx.tcp.ofs -= p->len;
    if (next != NULL) {
      /* pbuf_dechain() releases the rest of the chain, keep it. */
      pbuf_ref(next);
      pbuf_dechain(p);
    }
    pbuf_free(p);
    lc->rx.tcp.head = next;
  }
  mgos_runlock(s_lock);
  struct tcp_recved_ctx ctx = {.lc = lc, .len = len};
  run_on_tcpip(tcp_recved_tcpip, &ctx);
  deliver(c, len);
}

static void read_udp_conn(struct mg_connection *c, struct lwip_conn *lc) {
  struct udp_pkt *pkt = NULL;
  if (c->is_full) return;
  mgos_rlock(s_lock);
  pkt = lc->rx.udp.head;
  if (pkt != NULL) {
    lc->rx.udp.head = pkt->next;
    lc->rx.udp.count--;
  }
  mgos_runlock(s_lock);
  if (pkt == NULL) return;
  const size_t len = pkt->p->tot_len;
  /* Datagrams are never merged, whatever is left of the last one is lost. */
  c->recv.len = 0;
  if (len > 0 && len <= MG_MAX_RECV_SIZE && reserve(c, len)) {
    pbuf_copy_partial(pkt->p, c->recv.buf, len, 0);
    c->rem = pkt->src;
    c->loc.addr.ip4 = pkt->local_ip;
    pbuf_free(pkt->p);
    pkt->p = NULL;
    deliver(c, len);
  } else {
    s_active = true;
  }
  if (pkt->p != NULL) pbuf_free(pkt->p);
  free(pkt);
}

static void accept_conns(struct mg_connection *lsn, struct lwip_conn *llc) {
  while (true) {
    struct lwip_conn *lc = NULL;
    mgos_rlock(s_lock);
    lc = llc->rx.accept.head;
    if (lc != NULL) {
      llc->rx.accept.head = lc->next;
      llc->rx.accept.count--;
      lc->next = NULL;
    }
    mgos_runlock(s_lock);
    if (lc == NULL) return;
    s_active = true;
    struct mg_connection *c = mg_alloc_conn(lsn->mgr);
    if (c == NULL) {
      struct close_ctx ctx = {.lc = lc, .is_udp = false, .is_listener = false};
      run_on_tcpip(close_tcpip, &ctx);
      free(lc);
      LOG(LL_ERROR, ("%s", "Out of memory"));
      continue;
    }
    LIST_ADD_HEAD(struct mg_connection, &lsn->mgr->conns, c);
    c->fd = lc;
    c->loc = lc->loc;
    c->rem = lc->rem;
    c->is_accepted = 1;
    c->pfn = lsn->pfn;
    c->pfn_data = lsn->pfn_data;
    c->fn = lsn->fn;
    c->fn_data = lsn->fn_data;
    mg_call(c, MG_EV_OPEN, NULL);
    mg_call(c, MG_EV_ACCEPT, NULL);
  }
}

struct join_ctx {
  uint32_t group;
  bool ok;
};

static void join_tcpip(void *arg) {
  struct join_ctx *ctx = (struct join_ctx *) arg;
  group_addr_t any, group;
  memset(&any, 0, sizeof(any));
  memset(&group, 0, sizeof(group));
  group.addr = ctx->group;
  ctx->ok = (igmp_joingroup(&any, &group) == ERR_OK);
}

bool mgos_mongoose_join_group(struct mg_connection *c, uint32_t group) {
  struct join_ctx ctx = {.group = group, .ok = false};
  run_on_tcpip(join_tcpip, &ctx);
  (void) c;
  return ctx.ok;
}

void mg_multicast_add(struct mg_connection *c, char *ip) {
  struct mg_addr a;
  memset(&a, 0, sizeof(a));
  if (mg_aton(mgos_str7(mg_mk_str(ip)), &a)) {
    mgos_mongoose_join_group(c, a.addr.ip4);
  }
}

void mg_getlocaddr(struct mg_connection *c, struct mg_addr *to,
                   struct mg_addr *addr) {
  *addr = c->loc;
  (void) to;
}

/* mg_wakeup() is not used on devices, mgos_invoke_cb() serves the purpose. */
bool mg_wakeup_init(struct mg_mgr *mgr) {
  (void) mgr;
  return false;
}

bool mg_wakeup(struct mg_mgr *mgr, unsigned long conn_id, const void *buf,
               size_t len) {
  (void) mgr;
  (void) conn_id;
  (void) buf;
  (void) len;
  return false;
}

static void poll_conn(struct mg_connection *c) {
  struct lwip_conn *lc = get_lc(c);
  if (c->is_resolving || c->is_closing || lc == NULL) return;
  if (c->is_udp) {
    read_udp_conn(c, lc);
  } else if (c->is_listening) {
    accept_conns(c, lc);
  } else if (c->is_connecting) {
    if (lc->failed) {
      mg_error(c, "connect failed: %d", (int) lc->err);
    } else if (lc->connected) {
      c->is_connecting = 0;
      c->loc = lc->loc;
      s_active = true;
      mg_call(c, MG_EV_CONNECT, NULL);
    }
  } else {
    read_tcp_conn(c, lc);
    if (!c->is_closing && c->send.len > 0) write_conn(c);
  }
}

void mg_mgr_poll(struct mg_mgr *mgr, int ms) {
  struct mg_connection *c, *tmp;
  uint64_t now = mg_millis();
  s_active = false;
  mg_timer_poll(&mgr->timers, now);
  for (c = mgr->conns; c != NULL; c = tmp) {
    /* New connections are added at the head, so this is safe. */
    tmp = c->next;
    mg_call(c, MG_EV_POLL, &now);
    poll_conn(c);
    if (c->is_draining && c->send.len == 0) c->is_closing = 1;
    if (c->is_closing) {
      /* May cause things to happen on other connections. */
      s_active = true;
      tmp = c->next;
      close_conn(c);
    }
  }
  (void) ms; /* We never block, polls are scheduled by callbacks. */
}

#endif /* CS_PLATFORM == CS_P_ESP8266 || CS_PLATFORM == CS_P_ESP32 */
