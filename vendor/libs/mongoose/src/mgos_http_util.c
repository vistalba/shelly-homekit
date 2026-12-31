#include "mgos_http_util.h"

#include <stdlib.h>

#include "common/cs_dbg.h"

#include "mgos_time.h"

/* Wrong passwords: time to wait after each and after that many of them. */
#define AUTH_WAIT_SECS 3
#define AUTH_MAX_FAILURES 5
#define AUTH_LOCK_SECS 300
/* Number of addresses to remember. */
#if CS_PLATFORM == CS_P_ESP8266
#define AUTH_MAX_ADDRS 4
#else
#define AUTH_MAX_ADDRS 16
#endif

/* Lifetime of a nonce, seconds. */
#define NONCE_LIFETIME 3600

const char *mgos_http_status_str(int code) {
  switch (code) {
    case 100: return "Continue";
    case 101: return "Switching Protocols";
    case 200: return "OK";
    case 302: return "Found";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 409: return "Conflict";
    case 411: return "Length Required";
    case 413: return "Request Entity Too Large";
    case 418: return "I'm a teapot";
    case 429: return "Too Many Requests";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
  }
  return code < 400 ? "OK" : "Error";
}

void mgos_http_send_head(struct mg_connection *c, int code,
                         const char *extra_headers, long content_len) {
  mg_printf(c, "HTTP/1.1 %d %s\r\n%s", code, mgos_http_status_str(code),
            (extra_headers != NULL ? extra_headers : ""));
  if (content_len >= 0) {
    mg_printf(c, "Content-Length: %ld\r\n\r\n", content_len);
  } else {
    mg_send(c, "\r\n", 2);
  }
}

void mgos_http_response_done(struct mg_connection *c, bool close) {
  /* See http_cb(): this is how a response in progress is marked. */
  if (c->pfn_data == c) c->pfn_data = NULL;
  if (close) c->is_draining = 1;
}

void mgos_http_send_error(struct mg_connection *c, int code, const char *msg) {
  if (msg == NULL) msg = mgos_http_status_str(code);
  mgos_http_send_head(c, code,
                      "Content-Type: text/plain\r\nConnection: close\r\n",
                      (long) strlen(msg));
  mg_send(c, msg, strlen(msg));
  mgos_http_response_done(c, true /* close */);
}

/* Digest authentication. */

#define MAX_DIGEST_LEN 32

struct hash {
  enum mg_auth_algo algo;
  union {
    mg_md5_ctx md5;
    mg_sha256_ctx sha256;
  } ctx;
};

static void hash_start(struct hash *h, enum mg_auth_algo algo) {
  h->algo = algo;
  if (algo == MG_AUTH_ALGO_MD5) {
    mg_md5_init(&h->ctx.md5);
  } else {
    mg_sha256_init(&h->ctx.sha256);
  }
}

static void hash_add(struct hash *h, struct mg_str s) {
  if (s.len == 0) return;
  if (h->algo == MG_AUTH_ALGO_MD5) {
    mg_md5_update(&h->ctx.md5, (const unsigned char *) s.p, s.len);
  } else {
    mg_sha256_update(&h->ctx.sha256, (const unsigned char *) s.p, s.len);
  }
}

/* Produces lower case hex, NUL-terminated. */
static void hash_finish(struct hash *h, char out[MAX_DIGEST_LEN * 2 + 1]) {
  unsigned char digest[MAX_DIGEST_LEN];
  size_t len;
  if (h->algo == MG_AUTH_ALGO_MD5) {
    mg_md5_final(&h->ctx.md5, digest);
    len = 16;
  } else {
    mg_sha256_final(digest, &h->ctx.sha256);
    len = 32;
  }
  for (size_t i = 0; i < len; i++) sprintf(out + i * 2, "%02x", digest[i]);
}

bool mgos_http_check_digest(struct mg_str method, struct mg_str uri,
                            struct mg_str user, struct mg_str cnonce,
                            struct mg_str response, struct mg_str qop,
                            struct mg_str nc, struct mg_str nonce,
                            struct mg_str realm, enum mg_auth_algo algo,
                            FILE *fp) {
  char line[256];
  struct mg_str ha1 = MG_NULL_STR;
  const struct mg_str colon = mg_mk_str_n(":", 1);
  if (algo != MG_AUTH_ALGO_MD5 && algo != MG_AUTH_ALGO_SHA256) return false;
  while (fgets(line, sizeof(line), fp) != NULL) {
    const struct mg_str l = mg_strstrip(mg_mk_str(line));
    /* Realm may contain colons but user name and HA1 cannot. */
    const char *first = mg_strchr(l, ':'), *last = NULL;
    for (size_t i = 0; i < l.len; i++) {
      if (l.p[i] == ':') last = l.p + i;
    }
    if (first == NULL || first == last) continue;
    const struct mg_str l_user = mg_mk_str_n(l.p, first - l.p);
    const struct mg_str l_realm = mg_mk_str_n(first + 1, last - first - 1);
    if (mg_strcmp(l_user, user) != 0 || mg_strcmp(l_realm, realm) != 0) {
      continue;
    }
    ha1 = mg_mk_str_n(last + 1, l.p + l.len - last - 1);
    break;
  }
  if (ha1.len == 0) return false;

  struct hash h;
  char ha2[MAX_DIGEST_LEN * 2 + 1], exp[MAX_DIGEST_LEN * 2 + 1];
  hash_start(&h, algo);
  hash_add(&h, method);
  hash_add(&h, colon);
  hash_add(&h, uri);
  hash_finish(&h, ha2);

  hash_start(&h, algo);
  hash_add(&h, ha1);
  hash_add(&h, colon);
  hash_add(&h, nonce);
  hash_add(&h, colon);
  hash_add(&h, nc);
  hash_add(&h, colon);
  hash_add(&h, cnonce);
  hash_add(&h, colon);
  hash_add(&h, qop);
  hash_add(&h, colon);
  hash_add(&h, mg_mk_str(ha2));
  hash_finish(&h, exp);

  if (response.len != strlen(exp)) return false;
  int diff = 0;
  for (size_t i = 0; i < response.len; i++) {
    diff |= tolower((unsigned char) response.p[i]) ^ exp[i];
  }
  return diff == 0;
}

static bool check_nonce(struct mg_str nonce) {
  char buf[17];
  if (nonce.len == 0 || nonce.len >= sizeof(buf)) return false;
  memcpy(buf, nonce.p, nonce.len);
  buf[nonce.len] = '\0';
  const double now = mg_time(), val = (double) strtoul(buf, NULL, 16);
  return (now >= val && now - val < NONCE_LIFETIME);
}

/*
 * Finds a parameter in the `Digest k1=v1, k2="v2"` header.
 * mg_http_get_header_var() is not good enough, it finds "nonce" in "cnonce".
 */
static struct mg_str get_param(const struct mg7_str *hdr, const char *name) {
  const char *p = hdr->buf, *end = hdr->buf + hdr->len;
  while (p < end && *p != ' ') p++; /* Skip the scheme. */
  while (p < end) {
    while (p < end && (*p == ' ' || *p == ',' || *p == '\t')) p++;
    struct mg_str key = mg_mk_str_n(p, 0), val;
    while (p < end && *p != '=') p++;
    if (p == end) break;
    key.len = p - key.p;
    p++;
    if (p < end && *p == '"') {
      val = mg_mk_str_n(++p, 0);
      while (p < end && *p != '"') p++;
      val.len = p - val.p;
      if (p < end) p++;
    } else {
      val = mg_mk_str_n(p, 0);
      while (p < end && *p != ',' && *p != ' ') p++;
      val.len = p - val.p;
    }
    if (mg_vcasecmp(&key, name) == 0) return val;
  }
  return mg_mk_str_n(NULL, 0);
}

struct auth_failures {
  uint32_t ip4; /* 0 - not used. */
  int num;
  int64_t wait_until; /* Uptime, microseconds. */
};

static struct auth_failures s_auth_failures[AUTH_MAX_ADDRS];
/* Connection whose credentials were not checked because of too many attempts. */
static unsigned long s_auth_refused_id;

static struct auth_failures *find_auth_failures(uint32_t ip4) {
  const int64_t now = mgos_uptime_micros();
  struct auth_failures *res = NULL;
  for (int i = 0; i < AUTH_MAX_ADDRS; i++) {
    struct auth_failures *af = &s_auth_failures[i];
    if (af->ip4 == 0) continue;
    /* Forget the failures when the lock ends or if there were no new ones. */
    const int64_t keep = (af->num >= AUTH_MAX_FAILURES ? 0 : AUTH_LOCK_SECS);
    if (now >= af->wait_until + keep * 1000000) {
      memset(af, 0, sizeof(*af));
    } else if (af->ip4 == ip4) {
      res = af;
    }
  }
  return res;
}

int mgos_http_auth_wait(uint32_t ip4) {
  if (ip4 == 0) return 0;
  const struct auth_failures *af = find_auth_failures(ip4);
  if (af == NULL) return 0;
  const int64_t left = af->wait_until - mgos_uptime_micros();
  return (left > 0 ? (int) ((left + 999999) / 1000000) : 0);
}

void mgos_http_auth_result(uint32_t ip4, bool ok) {
  if (ip4 == 0) return;
  struct auth_failures *af = find_auth_failures(ip4);
  if (ok) {
    if (af != NULL) memset(af, 0, sizeof(*af));
    return;
  }
  if (af == NULL) {
    /* Take a free one, or the one with the shortest time to wait. */
    af = &s_auth_failures[0];
    for (int i = 1; i < AUTH_MAX_ADDRS; i++) {
      struct auth_failures *af2 = &s_auth_failures[i];
      if (af2->wait_until < af->wait_until) af = af2;
    }
    memset(af, 0, sizeof(*af));
    af->ip4 = ip4;
  }
  af->num++;
  const int secs =
      (af->num >= AUTH_MAX_FAILURES ? AUTH_LOCK_SECS : AUTH_WAIT_SECS);
  af->wait_until = mgos_uptime_micros() + (int64_t) secs * 1000000;
  const uint8_t *ip = (const uint8_t *) &ip4;
  LOG(LL_WARN, ("Wrong password from %d.%d.%d.%d (%d), next in %d s", ip[0],
                ip[1], ip[2], ip[3], af->num, secs));
}

bool mgos_http_is_authorized(struct mg_connection *c,
                             const struct mg_http_message *hm,
                             const char *domain, const char *file,
                             enum mg_auth_algo algo, struct mg_str *user) {
  if (user != NULL) *user = mg_mk_str_n(NULL, 0);
  s_auth_refused_id = 0;
  if (domain == NULL || file == NULL) return true;
  const struct mg7_str *hdr =
      mg_http_get_header((struct mg_http_message *) hm, "Authorization");
  if (hdr == NULL) return false;
  const struct mg_str username = get_param(hdr, "username");
  const struct mg_str cnonce = get_param(hdr, "cnonce");
  const struct mg_str response = get_param(hdr, "response");
  const struct mg_str qop = get_param(hdr, "qop");
  const struct mg_str nc = get_param(hdr, "nc");
  const struct mg_str nonce = get_param(hdr, "nonce");
  if (username.len == 0 || cnonce.len == 0 || response.len == 0 ||
      qop.len == 0 || nc.len == 0 || !check_nonce(nonce)) {
    return false;
  }
  const uint32_t ip4 = (c->rem.is_ip6 ? 0 : c->rem.addr.ip4);
  if (mgos_http_auth_wait(ip4) > 0) {
    s_auth_refused_id = c->id;
    return false;
  }
  /* What was hashed must be what was requested, including the query string. */
  struct mg_str uri = mgos_str(hm->uri);
  if (hm->query.len > 0) uri.len = hm->query.buf + hm->query.len - uri.p;
  FILE *fp = fopen(file, "r");
  if (fp == NULL) {
    LOG(LL_ERROR, ("Failed to open %s", file));
    return false;
  }
  const bool ok =
      mgos_http_check_digest(mgos_str(hm->method), uri, username, cnonce,
                             response, qop, nc, nonce, mg_mk_str(domain), algo,
                             fp);
  fclose(fp);
  mgos_http_auth_result(ip4, ok);
  if (ok && user != NULL) *user = username;
  return ok;
}

void mgos_http_send_auth_request(struct mg_connection *c, const char *domain,
                                 enum mg_auth_algo algo,
                                 const char *extra_headers) {
  if (s_auth_refused_id == c->id) {
    char msg[60];
    const int secs = mgos_http_auth_wait(c->rem.addr.ip4);
    snprintf(msg, sizeof(msg), "Too many attempts, try again in %d s\n", secs);
    s_auth_refused_id = 0;
    mg_printf(c,
              "HTTP/1.1 429 Too Many Requests\r\n%s"
              "Content-Type: text/plain\r\nContent-Length: %d\r\n"
              "Connection: close\r\nRetry-After: %d\r\n\r\n%s",
              (extra_headers != NULL ? extra_headers : ""), (int) strlen(msg),
              secs, msg);
    mgos_http_response_done(c, true /* close */);
    return;
  }
  mg_printf(c,
            "HTTP/1.1 401 Unauthorized\r\n%s"
            "Content-Length: 0\r\nConnection: close\r\n"
            "WWW-Authenticate: Digest qop=\"auth\", realm=\"%s\", "
            "nonce=\"%lx\", algorithm=%s\r\n\r\n",
            (extra_headers != NULL ? extra_headers : ""), domain,
            (unsigned long) mg_time(),
            (algo == MG_AUTH_ALGO_MD5 ? "MD5" : "SHA-256"));
  mgos_http_response_done(c, true /* close */);
}

bool mgos_http_url_decode(struct mg_str *s) {
  char *out = (char *) s->p;
  size_t j = 0;
  for (size_t i = 0; i < s->len; i++, j++) {
    char ch = s->p[i];
    if (ch == '%') {
      if (i + 2 >= s->len || !isxdigit((unsigned char) s->p[i + 1]) ||
          !isxdigit((unsigned char) s->p[i + 2])) {
        return false;
      }
      char hex[3] = {s->p[i + 1], s->p[i + 2], '\0'};
      ch = (char) strtol(hex, NULL, 16);
      i += 2;
    } else if (ch == '+') {
      ch = ' ';
    }
    out[j] = ch;
  }
  s->len = j;
  return true;
}

bool mgos_http_header_is(const struct mg_http_message *hm, const char *name,
                         const char *val) {
  const struct mg7_str *hdr =
      mg_http_get_header((struct mg_http_message *) hm, name);
  if (hdr == NULL) return false;
  const struct mg_str s = mgos_str(*hdr);
  return mg_vcasecmp(&s, val) == 0;
}

void mg_hexdumpf(FILE *fp, const void *buf, int len) {
  const unsigned char *p = (const unsigned char *) buf;
  for (int i = 0; i < len; i += 16) {
    fprintf(fp, "%04x ", i);
    for (int j = i; j < i + 16; j++) {
      if (j < len) {
        fprintf(fp, " %02x", p[j]);
      } else {
        fputs("   ", fp);
      }
    }
    fputs("  ", fp);
    for (int j = i; j < i + 16 && j < len; j++) {
      fputc((p[j] >= 0x20 && p[j] < 0x7f) ? p[j] : '.', fp);
    }
    fputc('\n', fp);
  }
}

static int fs_stat(const char *path, size_t *size, time_t *mtime) {
  struct stat st;
  if (stat(path, &st) != 0 || S_ISDIR(st.st_mode)) return 0;
  if (size != NULL) *size = (size_t) st.st_size;
  if (mtime != NULL) *mtime = st.st_mtime;
  return MG_FS_READ;
}

static void fs_list(const char *path, void (*fn)(const char *, void *),
                    void *arg) {
  (void) path;
  (void) fn;
  (void) arg;
}

static void *fs_open(const char *path, int flags) {
  if (flags & MG_FS_WRITE) return NULL;
  return (void *) fopen(path, "rb");
}

static void fs_close(void *fp) {
  fclose((FILE *) fp);
}

static size_t fs_read(void *fp, void *buf, size_t len) {
  return fread(buf, 1, len, (FILE *) fp);
}

static size_t fs_write(void *fp, const void *buf, size_t len) {
  (void) fp;
  (void) buf;
  (void) len;
  return 0;
}

static size_t fs_seek(void *fp, size_t offset) {
  if (fseek((FILE *) fp, (long) offset, SEEK_SET) != 0) return 0;
  return (size_t) ftell((FILE *) fp);
}

static bool fs_rename(const char *from, const char *to) {
  (void) from;
  (void) to;
  return false;
}

static bool fs_remove(const char *path) {
  (void) path;
  return false;
}

static bool fs_mkdir(const char *path) {
  (void) path;
  return false;
}

struct mg_fs mgos_mg_fs = {fs_stat, fs_list, fs_open,   fs_close,  fs_read,
                           fs_write, fs_seek, fs_rename, fs_remove, fs_mkdir};
