/*
 * Copyright (c) Shelly-HomeKit Contributors
 * All rights reserved
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "shelly_debug.hpp"

#include <cstdarg>
#include <list>
#include <memory>

#include "mgos.hpp"
#include "mgos_core_dump.h"
#include "mgos_file_logger.h"
#include "mgos_http_server.h"
#include "mgos_vfs.h"
#if CS_PLATFORM == CS_P_ESP8266
#include "esp_coredump.h"
#include "esp_rboot.h"
#include "mgos_ota.h"
#include "mgos_vfs_dev_part.h"
#endif

#include "HAPAccessoryServer+Internal.h"
#include "HAPPlatformTCPStreamManager+Init.h"

#include "shelly_main.hpp"
#include "shelly_reset_info.hpp"

namespace shelly {

static HAPAccessoryServerRef *s_svr;
static HAPPlatformKeyValueStoreRef s_kvs;
static HAPPlatformTCPStreamManagerRef s_tcpm;

struct EnumHAPSessionsContext {
  std::string *out;
  int num_sessions;
};

static void AppendF(std::string *out, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

static void AppendF(std::string *out, const char *fmt, ...) {
  char buf[256];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  out->append(buf);
}

static void EnumHAPSessions(void *vctx, HAPAccessoryServerRef *svr_,
                            HAPSessionRef *s, bool *) {
  EnumHAPSessionsContext *ctx = (EnumHAPSessionsContext *) vctx;
#if HAP_IP
  size_t si = HAPAccessoryServerGetIPSessionIndex(svr_, s);
  const HAPAccessoryServer *svr = (const HAPAccessoryServer *) svr_;
  const HAPIPSession *is = &svr->ip.storage->sessions[si];
  const auto *sd = (const HAPIPSessionDescriptor *) &is->descriptor;
  AppendF(ctx->out, "  %d: s %p ts %p o %d st %d ts %lu\r\n", (int) si, s,
          (void *) sd->tcpStream, sd->tcpStreamIsOpen, sd->state,
          (unsigned long) sd->stamp);
#endif
  ctx->num_sessions++;
  (void) svr_;
  (void) s;
}

void GetDebugInfo(std::string *out) {
  uint16_t cn;
  if (HAPAccessoryServerGetCN(s_kvs, &cn) != kHAPError_None) {
    cn = 0;
  }
  HAPPlatformTCPStreamManagerStats tcpm_stats = {};
  HAPPlatformTCPStreamManagerGetStats(s_tcpm, &tcpm_stats);
  HAPNetworkPort lport = HAPPlatformTCPStreamManagerGetListenerPort(s_tcpm);
  AppendF(out, "App: %s %s %s\r\n", MGOS_APP, mgos_sys_ro_vars_get_fw_version(),
          mgos_sys_ro_vars_get_fw_id());
  AppendF(out,
          "Uptime: %.2lf\r\n"
          "RAM: %lu free, %lu min free\r\n"
          "HAP server port: %d\r\n"
          "HAP config number: %u\r\n"
          "HAP connection stats: %u/%u/%u\r\n",
          mgos_uptime(), (unsigned long) mgos_get_free_heap_size(),
          (unsigned long) mgos_get_min_free_heap_size(), lport, cn,
          (unsigned) tcpm_stats.numPendingTCPStreams,
          (unsigned) tcpm_stats.numActiveTCPStreams,
          (unsigned) tcpm_stats.maxNumTCPStreams);
  out->append("HAP connections:\r\n");
  int64_t now_micros = mgos_uptime_micros();
  {
    int num_hap_connections = 0;
    for (struct mg_connection *nc = mgos_get_mgr()->conns; nc != nullptr;
         nc = nc->next) {
      const HAPPlatformTCPStream *ts = nullptr;
      if (!HAPPlatformTCPStreamManagerGetConnectionInfo(s_tcpm, nc, &ts)) {
        continue;
      }
      char addr[32];
      mgos_mongoose_addr_to_str(&nc->rem, true, addr, sizeof(addr));
      int64_t last_read_age = 0;
      if (ts != nullptr) {
        last_read_age = now_micros - ts->lastRead;
      }
      AppendF(out, "  %s nc %p %d%d%d ts %p rd %lld\r\n", addr, nc,
              nc->is_draining, nc->is_closing, nc->is_full, ts,
              (long long) (last_read_age / 1000000));
      num_hap_connections++;
    }
    AppendF(out, " Total: %d\r\n", num_hap_connections);
  }
  {
    out->append("HAP sessions:\r\n");
    EnumHAPSessionsContext ctx = {.out = out, .num_sessions = 0};
    HAPAccessoryServerEnumerateConnectedSessions(s_svr, EnumHAPSessions, &ctx);
    AppendF(out, " Total: %d\r\n", ctx.num_sessions);
  }
}

void SetDebugEnable(bool debug_en) {
  mgos_sys_config_set_file_logger_enable(debug_en);
  mgos::ScopedCPtr fn(mgos_file_log_get_cur_file_name());
  if (!debug_en) {
    mgos_file_log_flush();
    if (fn.get() != nullptr) {
      remove((const char *) fn.get());
    }
  }
}

static void DebugInfoHandler(struct mg_connection *nc, int ev, void *ev_data,
                             void *user_data) {
  if (ev != MG_EV_HTTP_MSG) return;
  std::string out("<pre>\r\n");
  GetDebugInfo(&out);
  mgos_http_send_head(nc, 200,
                      "Content-Type: text/html\r\n"
                      "Pragma: no-store\r\n"
                      "Connection: close\r\n",
                      out.length());
  mg_send(nc, out.data(), out.length());
  mgos_http_response_done(nc, true /* close */);
  (void) ev_data;
  (void) user_data;
}

static void DebugCrashHandler(struct mg_connection *nc, int ev, void *ev_data,
                              void *user_data) {
  if (ev != MG_EV_HTTP_MSG) return;
  const std::string report = GetCrashReport();
  if (report.empty()) {
    mgos_http_send_error(nc, 404, "No crash report");
    return;
  }
  mgos_http_send_head(nc, 200,
                      "Content-Type: text/plain\r\n"
                      "Pragma: no-store\r\n"
                      "Connection: close\r\n",
                      report.length());
  mg_send(nc, report.data(), report.length());
  mgos_http_response_done(nc, true /* close */);
  (void) ev_data;
  (void) user_data;
}

// Detach connection from the HTTP server: we are going to send the rest of the
// response from the specified handler.
static void TakeOver(struct mg_connection *nc, mg_event_handler_t handler,
                     void *arg) {
  nc->pfn = nullptr;
  nc->fn = handler;
  nc->fn_data = arg;
}

static constexpr size_t kMaxTailBuf = 1024;
static constexpr size_t kLogChunkSize = 512;

struct LogHandlerCtx {
  FILE *fp = nullptr;
  bool follow = false;
};

static std::list<mg_connection *> s_tail_conns;

static void DebugWriteHandler(int ev, void *ev_data, void *userdata) {
  const struct mgos_debug_hook_arg *arg =
      (struct mgos_debug_hook_arg *) ev_data;
  static bool s_cont = false;
  if (s_tail_conns.empty() || arg->len == 0) {
    s_cont = false;
    return;
  }
  int64_t now = mgos_uptime_micros();
  for (struct mg_connection *nc : s_tail_conns) {
    if (nc->send.len > kMaxTailBuf) continue;
    if (!s_cont) mg_printf(nc, "%lld ", (long long) now);
    mg_send(nc, arg->data, arg->len);
  }
  s_cont = (((const char *) arg->data)[arg->len - 1] != '\n');
  (void) ev;
  (void) userdata;
}

static void DebugLogSendHandler(struct mg_connection *nc, int ev,
                                void *ev_data) {
  auto *ctx = static_cast<LogHandlerCtx *>(nc->fn_data);
  if (ctx == nullptr) return;
  switch (ev) {
    case MG_EV_READ:
      nc->recv.len = 0;
      break;
    case MG_EV_POLL:
    case MG_EV_WRITE: {
      if (ctx->fp == nullptr || nc->send.len > 0) break;
      std::unique_ptr<char[]> buf(new char[kLogChunkSize]);
      size_t n = fread(buf.get(), 1, kLogChunkSize, ctx->fp);
      if (n > 0) {
        mg_send(nc, buf.get(), n);
        break;
      }
      fclose(ctx->fp);
      ctx->fp = nullptr;
      if (ctx->follow) {
        // File fully sent, switch to tailing.
        LOG(LL_INFO, ("%s log file, sending new entries", "End of"));
        s_tail_conns.push_front(nc);
      } else {
        nc->is_draining = 1;
      }
      break;
    }
    case MG_EV_CLOSE:
      s_tail_conns.remove(nc);
      if (ctx->fp != nullptr) fclose(ctx->fp);
      delete ctx;
      nc->fn_data = nullptr;
      break;
  }
  (void) ev_data;
}

static void DebugLogHandler(struct mg_connection *nc, int ev, void *ev_data,
                            void *user_data) {
  if (ev != MG_EV_HTTP_MSG) return;
  auto *hm = static_cast<struct mg_http_message *>(ev_data);
  struct mg_str qs = mgos_str(hm->query), k, v;
  bool follow = false;
  while ((qs = mg_next_query_string_entry_n(qs, &k, &v)).p != NULL) {
    if (mg_vcmp(&k, "follow") == 0 && mg_vcmp(&v, "1") == 0) {
      follow = true;
    }
  }
  FILE *fp = nullptr;
  mgos::ScopedCPtr fn(mgos_file_log_get_cur_file_name());
  if (fn.get() != nullptr) {
    mgos_file_log_flush();
    fp = fopen(static_cast<const char *>(fn.get()), "r");
  }
  if (fp == nullptr && !follow) {
    mgos_http_send_error(nc, 404, "No log file");
    return;
  }
  // Length is not known, connection is closed at the end.
  // Without "nosniff" browsers show nothing until there is about 1 KB, that can
  // take more than a minute.
  mgos_http_send_head(nc, 200,
                      "Content-Type: text/plain\r\n"
                      "X-Content-Type-Options: nosniff\r\n"
                      "Pragma: no-store\r\n"
                      "Connection: close\r\n",
                      -1);
  auto *ctx = new LogHandlerCtx();
  ctx->fp = fp;
  ctx->follow = follow;
  TakeOver(nc, DebugLogSendHandler, ctx);
  if (fp == nullptr) {
    // Version etc., so that there is something to see at once.
    std::string info;
    GetDebugInfo(&info);
    info.append("\r\n");
    mg_send(nc, info.data(), info.length());
    LOG(LL_INFO, ("%s log file, sending new entries", "No"));
    s_tail_conns.push_front(nc);
  }
  (void) user_data;
}

#if CS_PLATFORM == CS_P_ESP8266
struct CoreHandlerCtx {
  struct mgos_vfs_dev *dev;
  size_t offset;
};

#define CORE_CHUNK_SIZE 200

static void DebugCoreSendHandler(struct mg_connection *nc, int ev,
                                 void *ev_data) {
  char buf[CORE_CHUNK_SIZE];
  CoreHandlerCtx *ctx = static_cast<CoreHandlerCtx *>(nc->fn_data);
  if (ctx == nullptr) return;
  switch (ev) {
    case MG_EV_READ:
      nc->recv.len = 0;
      break;
    case MG_EV_POLL:
    case MG_EV_WRITE: {
      if (nc->send.len > 0 || nc->is_draining) break;
      size_t nread = (mgos_vfs_dev_get_size(ctx->dev) - ctx->offset);
      if (nread > CORE_CHUNK_SIZE) {
        nread = CORE_CHUNK_SIZE;
      }
      bool last = (nread != CORE_CHUNK_SIZE);
      if (nread > 0) {
        if (mgos_vfs_dev_read(ctx->dev, ctx->offset, nread, buf) !=
            MGOS_VFS_DEV_ERR_NONE) {
          LOG(LL_ERROR, ("Error reading"));
          nc->is_draining = 1;
          break;
        }
      }
      struct mg_str s = mg_mk_str_n(buf, nread);
      if (mg_str_starts_with(s, mg_mk_str(MGOS_CORE_DUMP_END))) {
        s.len = strlen(MGOS_CORE_DUMP_END);
        last = true;
      } else {
        const char *np = mg_strchr(s, '\n');
        if (np != nullptr) {
          s.len = (np - s.p + 1);
        }
      }
      if (s.len > 0) mg_http_write_chunk(nc, buf, s.len);
      ctx->offset += s.len;
      if (last) {
        LOG(LL_INFO, ("LAST %d %d", (int) ctx->offset, (int) s.len));
        mg_http_write_chunk(nc, "", 0);
        nc->is_draining = 1;
      }
      break;
    }
    case MG_EV_CLOSE: {
      mgos_vfs_dev_close(ctx->dev);
      free(ctx);
      nc->fn_data = nullptr;
      break;
    }
  }
  (void) ev_data;
}

static void DebugCoreHandler(struct mg_connection *nc, int ev, void *ev_data,
                             void *user_data) {
  if (ev != MG_EV_HTTP_MSG) return;
  char buf[CORE_CHUNK_SIZE];
  auto *dev = mgos_vfs_dev_open("core");
  if (dev == nullptr) {
    struct mgos_ota_status ota_status = {};
    mgos_ota_get_status(&ota_status);
    rboot_config bcfg = rboot_get_config();
    int cd_slot = (ota_status.partition == 0 ? 1 : 0);
    unsigned long cd_addr = bcfg.roms[cd_slot];
    unsigned long cd_size = bcfg.roms_sizes[cd_slot];
    const std::string s = mgos::JSONPrintStringf(
        "{dev: %Q, offset: %lu, size: %lu}", "sfl0", cd_addr, cd_size);
    dev = mgos_vfs_dev_create(MGOS_VFS_DEV_TYPE_PART, s.c_str());
    if (dev == nullptr) {
      mgos_http_send_error(nc, 500, "Failed to open core device");
      return;
    }
  }
  if (mgos_vfs_dev_read(dev, 0, CORE_CHUNK_SIZE, buf) !=
      MGOS_VFS_DEV_ERR_NONE) {
    mgos_http_send_error(nc, 500, "Device read failed");
    mgos_vfs_dev_close(dev);
    return;
  }
  if (mg_strstr(mg_mk_str_n(buf, CORE_CHUNK_SIZE),
                mg_mk_str(MGOS_CORE_DUMP_BEGIN)) == nullptr) {
    mgos_http_send_error(nc, 404, "No core dump");
    mgos_vfs_dev_close(dev);
    return;
  }
  auto *ctx = static_cast<CoreHandlerCtx *>(calloc(1, sizeof(CoreHandlerCtx)));
  if (ctx == nullptr) {
    mgos_http_send_error(nc, 500, "Out of memory");
    mgos_vfs_dev_close(dev);
    return;
  }
  ctx->dev = dev;
  ctx->offset = 0;
  mg_printf(nc,
            "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
            "Transfer-Encoding: chunked\r\n\r\n");
  TakeOver(nc, DebugCoreSendHandler, ctx);
  (void) ev_data;
  (void) user_data;
}
#endif  // CS_PLATFORM == CS_P_ESP8266

bool DebugInit(HAPAccessoryServerRef *svr, HAPPlatformKeyValueStoreRef kvs,
               HAPPlatformTCPStreamManagerRef tcpm) {
  s_svr = svr;
  s_kvs = kvs;
  s_tcpm = tcpm;
  mgos_register_http_endpoint("/debug/info", DebugInfoHandler, NULL);
  mgos_register_http_endpoint("/debug/log", DebugLogHandler, nullptr);
  mgos_register_http_endpoint("/debug/crash", DebugCrashHandler, nullptr);
#if CS_PLATFORM == CS_P_ESP8266
  mgos_register_http_endpoint("/debug/core", DebugCoreHandler, nullptr);
#endif
  mgos_event_add_handler(MGOS_EVENT_LOG, DebugWriteHandler, NULL);
  return true;
}

}  // namespace shelly
