/* Host builds use the BSD socket backend that comes with Mongoose. */

#include "mgos_mongoose_net.h"

#ifndef _GNU_SOURCE
#define _GNU_SOURCE /* struct ip_mreq */
#endif

#include "common/platform.h"

#if CS_PLATFORM == CS_P_UNIX

#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>

#include "mgos_mongoose_lwip.h"
#include "mgos_mongoose_net.h"

void mgos_mongoose_net_init(void) {
}

bool mgos_mongoose_net_was_active(void) {
  /* Not known. The poller sleeps in poll(), so it does not matter. */
  return false;
}

bool mgos_mongoose_udp_send_from(struct mg_connection *c,
                                 const struct mg_addr *dst, uint32_t local_ip,
                                 const void *buf, size_t len) {
  const int fd = (int) (size_t) c->fd;
  struct sockaddr_in sin;
  memset(&sin, 0, sizeof(sin));
  sin.sin_family = AF_INET;
  sin.sin_port = dst->port;
  sin.sin_addr.s_addr = dst->addr.ip4;
  if (local_ip != 0) {
    struct in_addr ifa = {.s_addr = local_ip};
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &ifa, sizeof(ifa));
  }
  return sendto(fd, buf, len, 0, (struct sockaddr *) &sin, sizeof(sin)) ==
         (ssize_t) len;
}

bool mgos_mongoose_join_group(struct mg_connection *c, uint32_t group) {
  struct ip_mreq mreq = {
      .imr_multiaddr = {.s_addr = group},
      .imr_interface = {.s_addr = htonl(INADDR_ANY)},
  };
  return setsockopt((int) (size_t) c->fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq,
                    sizeof(mreq)) == 0;
}

#endif
