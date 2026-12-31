/*
 * HTTP helpers shared by the HTTP server and the RPC channels: responses,
 * digest authentication and URL decoding.
 */

#pragma once

#include <stdbool.h>
#include <stdio.h>

#include "mongoose.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Password file hashing algorithm, values are used in the configuration. */
enum mg_auth_algo {
  MG_AUTH_ALGO_MD5 = 0,
  MG_AUTH_ALGO_SHA256 = 1,
};

/* Returns the reason phrase for the status code. */
const char *mgos_http_status_str(int code);

/*
 * Sends response line and headers. `extra_headers` is NULL or a number of
 * lines, each of them terminated with \r\n. Content-Length is not sent if
 * `content_len` is negative; in this case connection must be closed at the end.
 */
void mgos_http_send_head(struct mg_connection *c, int code,
                         const char *extra_headers, long content_len);

/*
 * Marks the response as complete, so that the next request can be processed.
 * If `close` is set, connection is closed after everything has been sent.
 */
void mgos_http_response_done(struct mg_connection *c, bool close);

/* Sends a complete plain text error response, then closes the connection. */
void mgos_http_send_error(struct mg_connection *c, int code, const char *msg);

/*
 * Checks digest authentication parameters against a htdigest-style file:
 * lines of `user:realm:HA1`.
 */
bool mgos_http_check_digest(struct mg_str method, struct mg_str uri,
                            struct mg_str user, struct mg_str cnonce,
                            struct mg_str response, struct mg_str qop,
                            struct mg_str nc, struct mg_str nonce,
                            struct mg_str realm, enum mg_auth_algo algo,
                            FILE *fp);

/*
 * Protection from guessing of passwords. After a wrong password nothing is
 * accepted from the same address for a few seconds, after a number of them for
 * some minutes. Other addresses are not affected, otherwise anybody could lock
 * out the owner. Address is IPv4 in network byte order, 0 is not limited.
 *
 * Returns the number of seconds until the next attempt will be accepted, 0 if
 * there is no need to wait. Nothing must be checked (or reported) until then.
 */
int mgos_http_auth_wait(uint32_t ip4);

/* Reports the result of checking a password. */
void mgos_http_auth_result(uint32_t ip4, bool ok);

/*
 * Checks the Authorization header of the request. If domain or file is not
 * set, everybody is authorized. If the file cannot be read, nobody is.
 * If `user` is not NULL, stores name of the user from the header: set only
 * if credentials were checked and are valid, points into the request.
 */
bool mgos_http_is_authorized(struct mg_connection *c,
                             const struct mg_http_message *hm,
                             const char *domain, const char *file,
                             enum mg_auth_algo algo, struct mg_str *user);

/*
 * Sends a 401 response with a digest challenge, then closes the connection.
 * If credentials were refused by mgos_http_is_authorized() because of too many
 * attempts, sends 429 and the time to wait instead.
 */
void mgos_http_send_auth_request(struct mg_connection *c, const char *domain,
                                 enum mg_auth_algo algo,
                                 const char *extra_headers);

/* Decodes %XX and '+' in place, returns false if encoding is invalid. */
bool mgos_http_url_decode(struct mg_str *s);

/* Returns true if the request has the header and its value is `val`. */
bool mgos_http_header_is(const struct mg_http_message *hm, const char *name,
                         const char *val);

/* Classic hex dump of the buffer. */
void mg_hexdumpf(FILE *fp, const void *buf, int len);

/* File access for mg_http_serve_opts.fs. Read only, no directories. */
extern struct mg_fs mgos_mg_fs;

#ifdef __cplusplus
}
#endif
