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

#include "shelly_stock_fw.hpp"

#include "mgos.hpp"

#if CS_PLATFORM == CS_P_ESP32

#include <atomic>

#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#include "esp_http_client.h"

#include "common/cs_file.h"
#include "frozen.h"
#include "mgos_ota.h"
#include "mgos_ota_source.h"

#define STOCK_FW_INFO_URL \
  "https://updates.shelly.cloud/update/" CS_STRINGIFY_MACRO(STOCK_FW_MODEL)

// Certificate authority of Shelly's update servers. Browsers do not trust it,
// so this cannot be done by the web interface. It is valid until 2030-08-02.
static const char s_shelly_ca[] =
    "-----BEGIN CERTIFICATE-----\n"
    "Subject: O = Allterco\n"
    "Not Before: Aug  4 12:03:41 2020 GMT\n"
    "Not After : Aug  2 12:03:41 2030 GMT\n"
    "MIICrTCCAZUCFCuIEEAQJOFLZuEtr/CWkvxi9YPAMA0GCSqGSIb3DQEBCwUAMBMx\n"
    "ETAPBgNVBAoMCEFsbHRlcmNvMB4XDTIwMDgwNDEyMDM0MVoXDTMwMDgwMjEyMDM0\n"
    "MVowEzERMA8GA1UECgwIQWxsdGVyY28wggEiMA0GCSqGSIb3DQEBAQUAA4IBDwAw\n"
    "ggEKAoIBAQDHGDBDHpPUbtC9QAAjX3bi487AVY5JgYB2gyp6R9cjdsNGMbYnWdxn\n"
    "BmsIUKJPg7B5NcQObiMe6djUvwo0c2Xl9L+P9LOskP2WNDdpquX3XJu580hXHHVB\n"
    "mwOgJ0fi+5U9mOFHhc1gYGLmhO9oqsE80SgpmsPQHloMIqmcaolLzgC9PWGu8nSD\n"
    "ToJq+dXyNFHzLVyBEugHQpeIR8Fq0do4dtlsfTWvv9U+fpGPegjdkPenSxGrOVwd\n"
    "syFzNahxQGKmpZE/1fsq5QSh9+ZgwpdDChVNpkj9TBC1ApDTUasNco/6Meb/0Xur\n"
    "pxpWPNfkIpZ7ebtGHVd/ZkGTPUnL7FXHAgMBAAEwDQYJKoZIhvcNAQELBQADggEB\n"
    "ADwbvD7Mf7SOinV8JkOue8D/tvp+OiYTYLHYppzCLcBK3D1kQ7aqla2T8ebEFbLh\n"
    "hpau7MxJcizVWZs4vJvFYxEwBTQldobhmG5lHnoKQcOSxis1kWr5xdKhji/QYo6T\n"
    "wS/cird9hAcuc+RmLCMdpEDyia/vX+vvvRdyKsmB7A6Vkdu8s2B2jlhQNkitYzvq\n"
    "UDKogJrWe6fQUTpTThMyGbqhp9cQ64M4DJG1cwSBZ/hiUAMKO/y5WVNWFbXIb/Om\n"
    "xwkXgof2RXN1AjjqMcBh3GNVK4ZV5XM9WCocZjOCi2yZxaxaRWyuGR7EqAQZ+wdr\n"
    "P5XrzYspeVl1WtBzwGFssPc=\n"
    "-----END CERTIFICATE-----\n";

// Shared by the updater, which runs on the main task, and the download task.
struct mgos_ota_src_ctx {
  std::string ca;
  std::string version;
  std::string url;
  int size = 0;
  StreamBufferHandle_t buf = nullptr;
  std::atomic<int> refs{1};
  std::atomic<bool> closed{false};  // Set by the updater: no more data needed.
  std::atomic<bool> process_pending{false};
  // Set by the download task when it is finished.
  std::atomic<bool> done{false};
  std::atomic<const char *> error{nullptr};

  ~mgos_ota_src_ctx() {
    if (buf != nullptr) vStreamBufferDelete(buf);
  }
};

namespace shelly {

using Ctx = struct mgos_ota_src_ctx;

static StockFWStatus s_status;  // Only used on the main task.

static void Unref(Ctx *ctx) {
  if (--ctx->refs == 0) delete ctx;
}

static void SetError(const std::string &message) {
  LOG(LL_ERROR, ("Stock firmware: %s", message.c_str()));
  s_status.state = StockFWStatus::State::kError;
  s_status.message = message;
}

// Main task: data source of the updater.

static int SrcRead(Ctx *ctx, void *buf, int len) {
  // Order matters: data may arrive right before the flag is set.
  const bool done = ctx->done;
  const size_t n = xStreamBufferReceive(ctx->buf, buf, len, 0);
  if (n > 0) return (int) n;
  if (!done) return 0;
  return (ctx->error != nullptr ? -1 : MGOS_UPD_SRC_END_OF_DATA);
}

static int SrcSize(Ctx *ctx) {
  return ctx->size;
}

static void SrcClose(Ctx *ctx, int upd_result, const char *status_msg) {
  ctx->closed = true;
  if (upd_result > 0) {
    s_status.state = StockFWStatus::State::kDone;
    s_status.message = (status_msg != nullptr ? status_msg : "");
  } else {
    const char *error = ctx->error;
    SetError(error != nullptr ? error
                              : (status_msg != nullptr ? status_msg : "Error"));
  }
  Unref(ctx);
}

static const struct mgos_ota_src_if s_src_if = {
    .read = SrcRead,
    .close = SrcClose,
    .size = SrcSize,
};

static void StartUpdateCB(void *arg) {
  Ctx *ctx = static_cast<Ctx *>(arg);
  struct mgos_ota_opts opts = {};
  // Stock firmware decides by itself whether it works.
  if (!mgos_ota_is_in_progress() && mgos_ota_start(&s_src_if, ctx, &opts)) {
    // Reference is passed on to the updater.
    s_status.state = StockFWStatus::State::kInstalling;
    s_status.version = ctx->version;
    return;
  }
  ctx->closed = true;
  SetError("Update failed to start");
  Unref(ctx);
}

static void ProcessCB(void *arg) {
  Ctx *ctx = static_cast<Ctx *>(arg);
  ctx->process_pending = false;
  if (!ctx->closed) mgos_ota_process();
  Unref(ctx);
}

static void ConnectErrorCB(void *arg) {
  Ctx *ctx = static_cast<Ctx *>(arg);
  SetError(ctx->error.load());
  Unref(ctx);
}

// Download task.

// Reference is passed on to the callback.
static void InvokeOnMainTask(mgos_cb_t cb, Ctx *ctx) {
  ctx->refs++;
  while (!mgos_invoke_cb(cb, ctx, 0)) vTaskDelay(pdMS_TO_TICKS(10));
}

static void InvokeProcess(Ctx *ctx) {
  if (!ctx->process_pending.exchange(true)) InvokeOnMainTask(ProcessCB, ctx);
}

// Returns an error or nullptr. Size is < 0 if not known.
static const char *Open(esp_http_client_handle_t client, int *size) {
  if (esp_http_client_open(client, 0) != ESP_OK) {
    return "Cannot connect to Shelly";
  }
  *size = (int) esp_http_client_fetch_headers(client);
  if (esp_http_client_get_status_code(client) != 200) {
    return "Unexpected response from Shelly";
  }
  return nullptr;
}

static esp_http_client_handle_t NewClient(const Ctx *ctx, const char *url) {
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.cert_pem = ctx->ca.c_str();
  cfg.timeout_ms = 15000;
  cfg.buffer_size = 1024;
  cfg.user_agent = "shelly-homekit";
  cfg.disable_auto_redirect = true;
  return esp_http_client_init(&cfg);
}

static const char *GetInfo(Ctx *ctx) {
  char buf[1024];
  int size = 0, len = 0;
  esp_http_client_handle_t client = NewClient(ctx, STOCK_FW_INFO_URL);
  if (client == nullptr) return "Out of memory";
  const char *error = Open(client, &size);
  if (error == nullptr) {
    len = esp_http_client_read_response(client, buf, sizeof(buf));
  }
  esp_http_client_cleanup(client);
  if (error != nullptr) return error;
  char *version = nullptr, *url = nullptr;
  if (len > 0) {
    json_scanf(buf, len, "{stable: {version: %Q, url: %Q}}", &version, &url);
  }
  mgos::ScopedCPtr version_owner(version), url_owner(url);
  // Not encrypted means not verified.
  if (version == nullptr || url == nullptr ||
      strncmp(url, "https://", 8) != 0) {
    return "Unexpected response from Shelly";
  }
  ctx->version = version;
  ctx->url = url;
  return nullptr;
}

static const char *Download(Ctx *ctx, bool *started) {
  const char *error = GetInfo(ctx);
  if (error != nullptr) return error;
  esp_http_client_handle_t client = NewClient(ctx, ctx->url.c_str());
  if (client == nullptr) return "Out of memory";
  error = Open(client, &ctx->size);
  if (error == nullptr && ctx->size <= 0) {
    error = "Unexpected response from Shelly";
  }
  if (error == nullptr) {
    *started = true;
    InvokeOnMainTask(StartUpdateCB, ctx);
    char buf[1024];
    int total = 0;
    while (total < ctx->size && !ctx->closed) {
      const int n = esp_http_client_read(client, buf, sizeof(buf));
      if (n <= 0) {
        error = "Download interrupted";
        break;
      }
      total += n;
      for (int sent = 0; sent < n && !ctx->closed;) {
        sent += (int) xStreamBufferSend(ctx->buf, buf + sent, n - sent,
                                        pdMS_TO_TICKS(100));
        InvokeProcess(ctx);
      }
    }
  }
  esp_http_client_cleanup(client);
  return error;
}

static void DownloadTask(void *arg) {
  Ctx *ctx = static_cast<Ctx *>(arg);
  bool started = false;
  ctx->error = Download(ctx, &started);
  ctx->done = true;
  if (started) {
    InvokeProcess(ctx);
  } else {
    InvokeOnMainTask(ConnectErrorCB, ctx);
  }
  Unref(ctx);
  vTaskDelete(nullptr);
}

Status InstallStockFW() {
  if (mgos_ota_is_in_progress() ||
      s_status.state == StockFWStatus::State::kConnecting ||
      s_status.state == StockFWStatus::State::kInstalling) {
    return mgos::Errorf(STATUS_FAILED_PRECONDITION,
                        "Another update is in progress");
  }
  std::unique_ptr<Ctx> ctx(new Ctx());
  ctx->ca = s_shelly_ca;
#ifdef MGOS_QEMU
  // Tests use a server of their own.
  size_t ca_len = 0;
  mgos::ScopedCPtr ca(cs_read_file("test_ca.pem", &ca_len));
  if (ca.get() != nullptr) {
    ctx->ca = std::string(static_cast<const char *>(ca.get()), ca_len);
  }
#endif
  ctx->buf = xStreamBufferCreate(4096, 1);
  if (ctx->buf == nullptr ||
      xTaskCreate(DownloadTask, "stock_fw", 10240, ctx.get(),
                  tskIDLE_PRIORITY + 3, nullptr) != pdPASS) {
    return mgos::Errorf(STATUS_RESOURCE_EXHAUSTED, "Out of memory");
  }
  ctx.release();  // Owned by the task.
  s_status = StockFWStatus();
  s_status.state = StockFWStatus::State::kConnecting;
  return Status::OK();
}

StockFWStatus GetStockFWStatus() {
  return s_status;
}

}  // namespace shelly

#else  // CS_PLATFORM == CS_P_ESP32

namespace shelly {

// First generation: firmware is not encrypted on the server and there is not
// enough memory. The web interface does it.
Status InstallStockFW() {
  return mgos::Errorf(STATUS_UNIMPLEMENTED, "Not supported");
}

StockFWStatus GetStockFWStatus() {
  return StockFWStatus();
}

}  // namespace shelly

#endif  // CS_PLATFORM == CS_P_ESP32
