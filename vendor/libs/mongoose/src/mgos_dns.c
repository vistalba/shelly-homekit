#include "mgos_dns.h"

#include <string.h>

#define HEADER_LEN 12
#define NUM_QUESTIONS_OFS 4
#define NUM_ANSWERS_OFS 6
#define MAX_LABEL_LEN 63
/* Limits the number of compression pointers in a name, they can be a loop. */
#define MAX_POINTERS 10

static uint16_t get16(const uint8_t *p) {
  return (uint16_t)((p[0] << 8) | p[1]);
}

static void append16(struct mbuf *mb, uint16_t v) {
  const uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t) v};
  mbuf_append(mb, b, sizeof(b));
}

static void inc16(struct mbuf *mb, size_t ofs) {
  if (mb->len < HEADER_LEN) return;
  uint8_t *p = (uint8_t *) mb->buf + ofs;
  const uint16_t v = get16(p) + 1;
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t) v;
}

bool mgos_dns_parse_header(struct mg_str msg, struct mgos_dns_header *h) {
  const uint8_t *p = (const uint8_t *) msg.p;
  if (msg.len < HEADER_LEN) return false;
  h->id = get16(p);
  h->flags = get16(p + 2);
  h->num_questions = get16(p + NUM_QUESTIONS_OFS);
  h->num_answers = get16(p + NUM_ANSWERS_OFS);
  return true;
}

/* Returns position after the name or 0 on error. */
static size_t parse_name(struct mg_str msg, size_t pos, char *name,
                         size_t size) {
  const uint8_t *p = (const uint8_t *) msg.p;
  size_t out = 0, end = 0;
  int num_pointers = 0;
  while (true) {
    if (pos >= msg.len) return 0;
    const uint8_t len = p[pos++];
    if (len == 0) break;
    if ((len & 0xc0) == 0xc0) {
      if (pos >= msg.len || ++num_pointers > MAX_POINTERS) return 0;
      const size_t target = ((size_t)(len & 0x3f) << 8) | p[pos++];
      if (end == 0) end = pos;
      pos = target;
      continue;
    }
    if (len > MAX_LABEL_LEN || pos + len > msg.len) return 0;
    if (out + len + 2 > size) return 0;
    if (out > 0) name[out++] = '.';
    memcpy(name + out, p + pos, len);
    out += len;
    pos += len;
  }
  name[out] = '\0';
  return (end != 0 ? end : pos);
}

bool mgos_dns_parse_question(struct mg_str msg, size_t *pos,
                             struct mgos_dns_question *q) {
  if (*pos == 0) *pos = HEADER_LEN;
  const size_t p = parse_name(msg, *pos, q->name, sizeof(q->name));
  if (p == 0 || p + 4 > msg.len) return false;
  q->type = get16((const uint8_t *) msg.p + p);
  q->qclass = get16((const uint8_t *) msg.p + p + 2);
  *pos = p + 4;
  return true;
}

void mgos_dns_begin(struct mbuf *msg, uint16_t id, uint16_t flags) {
  append16(msg, id);
  append16(msg, flags);
  for (int i = 0; i < 4; i++) append16(msg, 0);
}

void mgos_dns_encode_name(struct mbuf *mb, struct mg_str name) {
  while (name.len > 0) {
    const char *dot = mg_strchr(name, '.');
    size_t len = (dot != NULL ? (size_t)(dot - name.p) : name.len);
    const size_t skip = (dot != NULL ? len + 1 : len);
    if (len > MAX_LABEL_LEN) len = MAX_LABEL_LEN;
    if (len > 0) {
      const uint8_t len8 = (uint8_t) len;
      mbuf_append(mb, &len8, 1);
      mbuf_append(mb, name.p, len);
    }
    name.p += skip;
    name.len -= skip;
  }
  mbuf_append(mb, "", 1);
}

void mgos_dns_add_question(struct mbuf *msg,
                           const struct mgos_dns_question *q) {
  mgos_dns_encode_name(msg, mg_mk_str(q->name));
  append16(msg, q->type);
  append16(msg, q->qclass);
  inc16(msg, NUM_QUESTIONS_OFS);
}

void mgos_dns_add_answer(struct mbuf *msg, struct mg_str name, uint16_t type,
                         uint16_t rclass, uint32_t ttl, const void *rdata,
                         size_t rdata_len) {
  mgos_dns_encode_name(msg, name);
  append16(msg, type);
  append16(msg, rclass);
  append16(msg, (uint16_t)(ttl >> 16));
  append16(msg, (uint16_t) ttl);
  append16(msg, (uint16_t) rdata_len);
  mbuf_append(msg, rdata, rdata_len);
  inc16(msg, NUM_ANSWERS_OFS);
}

int mgos_dns_get_num_answers(const struct mbuf *msg) {
  if (msg->len < HEADER_LEN) return 0;
  return get16((const uint8_t *) msg->buf + NUM_ANSWERS_OFS);
}
