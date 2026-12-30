/*
 * Entry point to the Mongoose 7 networking library for Mongoose OS code.
 *
 * The library itself is in mongoose7/ and is imported by
 * tools/update-mongoose.sh. The only modification is that a few identifiers
 * that clash with Mongoose OS have been renamed from mg_ to mg7_.
 */

#ifndef MGOS_MONGOOSE_WRAPPER_H_
#define MGOS_MONGOOSE_WRAPPER_H_

#include "mongoose_config.h"

#include "common/cs_time.h"
#include "common/mbuf.h"
#include "common/mg_str.h"
#include "common/str_util.h"

#include "mongoose7/mongoose.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Mongoose 7 string -> Mongoose OS string. */
static inline struct mg_str mgos_str(struct mg7_str s) {
  struct mg_str r;
  r.p = s.buf;
  r.len = s.len;
  return r;
}

/* Mongoose OS string -> Mongoose 7 string. */
static inline struct mg7_str mgos_str7(struct mg_str s) {
  struct mg7_str r;
  r.buf = (char *) s.p;
  r.len = s.len;
  return r;
}

#ifdef __cplusplus
}
#endif

#endif /* MGOS_MONGOOSE_WRAPPER_H_ */
