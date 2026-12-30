/*
 * Minimal encoder and decoder of DNS messages, enough to implement a server.
 * (Mongoose 7 only has a resolver.)
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "common/mbuf.h"
#include "common/mg_str.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MGOS_DNS_TYPE_A 1
#define MGOS_DNS_TYPE_PTR 12
#define MGOS_DNS_TYPE_TXT 16
#define MGOS_DNS_TYPE_AAAA 28
#define MGOS_DNS_TYPE_SRV 33
#define MGOS_DNS_TYPE_NSEC 47

#define MGOS_DNS_CLASS_IN 1

#define MGOS_DNS_FLAG_RESPONSE 0x8000
#define MGOS_DNS_FLAG_AUTHORITATIVE 0x0400
#define MGOS_DNS_FLAG_RECURSION_DESIRED 0x0100

struct mgos_dns_header {
  uint16_t id;
  uint16_t flags;
  uint16_t num_questions;
  uint16_t num_answers;
};

struct mgos_dns_question {
  char name[256]; /* Dotted, without the trailing dot. NUL-terminated. */
  uint16_t type;
  uint16_t qclass;
};

bool mgos_dns_parse_header(struct mg_str msg, struct mgos_dns_header *h);

/*
 * Parses the next question. *pos must be initialized to 0 and is updated.
 * Must be called no more than num_questions times. Returns false on error.
 */
bool mgos_dns_parse_question(struct mg_str msg, size_t *pos,
                             struct mgos_dns_question *q);

/* Starts a new message. The buffer must be empty. */
void mgos_dns_begin(struct mbuf *msg, uint16_t id, uint16_t flags);

/* Questions must be added before answers. */
void mgos_dns_add_question(struct mbuf *msg, const struct mgos_dns_question *q);

void mgos_dns_add_answer(struct mbuf *msg, struct mg_str name, uint16_t type,
                         uint16_t rclass, uint32_t ttl, const void *rdata,
                         size_t rdata_len);

/* Returns number of answers that have been added so far. */
int mgos_dns_get_num_answers(const struct mbuf *msg);

/* Appends encoded name, without compression. */
void mgos_dns_encode_name(struct mbuf *mb, struct mg_str name);

#ifdef __cplusplus
}
#endif
