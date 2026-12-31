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

#include "shelly_reset_info.hpp"

#include <cstdio>
#include <ctime>
#include <memory>

#include "mgos.hpp"
#if CS_PLATFORM == CS_P_ESP32 || CS_PLATFORM == CS_P_ESP8266
#include "mgos_reset_info.h"
#endif

#include "shelly_common.hpp"

// First line: numbers of crashes, watchdog restarts, brownouts.
// The rest is the report about the last crash.
#define RESET_INFO_FILE_NAME "resets.txt"

namespace shelly {

static ResetInfo s_info;

static std::string ReadFile() {
  std::string res;
  FILE *fp = fopen(RESET_INFO_FILE_NAME, "r");
  if (fp == nullptr) return res;
  char buf[128];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) res.append(buf, n);
  fclose(fp);
  return res;
}

std::string GetCrashReport() {
  if (!s_info.have_report) return "";
  std::string s = ReadFile();
  size_t pos = s.find('\n');
  return (pos == std::string::npos ? "" : s.substr(pos + 1));
}

const ResetInfo &GetResetInfo() {
  return s_info;
}

#if CS_PLATFORM == CS_P_ESP32 || CS_PLATFORM == CS_P_ESP8266
static std::string MakeReport() {
  std::unique_ptr<struct mgos_crash_info> ci(new struct mgos_crash_info());
  if (!mgos_get_crash_info(ci.get())) {
    return mgos::SPrintf(
        "App: %s %s\nReason: %s\nNo details, the CPU was stuck completely.\n",
        MGOS_APP, CS_STRINGIFY_MACRO(PRODUCT_MODEL), s_info.reason);
  }
  std::string res = mgos::SPrintf("App: %s %s\nBuild: %s\nReason: %s\n",
                                  MGOS_APP, CS_STRINGIFY_MACRO(PRODUCT_MODEL),
                                  ci->build, s_info.reason);
  if (ci->time != 0) {
    char buf[32] = "";
    time_t t = ci->time;
    struct tm tm = {};
    gmtime_r(&t, &tm);
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &tm);
    res.append(mgos::SPrintf("Time: %s UTC\n", buf));
  }
  res.append(mgos::SPrintf("Uptime: %lu s\n", (unsigned long) ci->uptime));
  if (ci->task[0] != '\0') {
    res.append(mgos::SPrintf("Task: %s\n", ci->task));
  }
  res.append(mgos::SPrintf("Message: %s\n", ci->msg));
  res.append(mgos::SPrintf("PC: 0x%08lx cause %lu address 0x%08lx\n",
                           (unsigned long) ci->pc, (unsigned long) ci->cause,
                           (unsigned long) ci->vaddr));
  res.append("Backtrace:");
  for (uint32_t i = 0; i < ci->num_backtrace; i++) {
    res.append(mgos::SPrintf(" 0x%08lx", (unsigned long) ci->backtrace[i]));
  }
  res.append("\n");
  return res;
}

void ResetInfoInit() {
  mgos_reset_info_init(mgos_sys_ro_vars_get_fw_id());
  bool new_report = false, save = true;
  std::string old = ReadFile();
  sscanf(old.c_str(), "%d %d %d", &s_info.crashes, &s_info.watchdogs,
         &s_info.brownouts);
  size_t pos = old.find('\n');
  std::string report = (pos == std::string::npos ? "" : old.substr(pos + 1));
  switch (mgos_get_reset_reason()) {
    case MGOS_RESET_POWER:
      s_info.reason = "power";
      save = false;
      break;
    case MGOS_RESET_EXTERNAL:
      s_info.reason = "external";
      save = false;
      break;
    case MGOS_RESET_SOFTWARE:
      s_info.reason = "restart";
      save = false;
      break;
    case MGOS_RESET_CRASH:
      s_info.reason = "crash";
      s_info.crashes++;
      new_report = true;
      break;
    case MGOS_RESET_WATCHDOG:
      s_info.reason = "watchdog";
      s_info.watchdogs++;
      new_report = true;
      break;
    case MGOS_RESET_BROWNOUT:
      s_info.reason = "brownout";
      s_info.brownouts++;
      break;
    case MGOS_RESET_UNKNOWN:
      save = false;
      break;
  }
  if (new_report) report = MakeReport();
  s_info.have_report = !report.empty();
  LOG(LL_INFO,
      ("Last restart: %s; %d crashes, %d watchdog, %d brownouts", s_info.reason,
       s_info.crashes, s_info.watchdogs, s_info.brownouts));
  if (new_report) LOG(LL_ERROR, ("%s", report.c_str()));
  if (!save) return;
  FILE *fp = fopen(RESET_INFO_FILE_NAME, "w");
  if (fp == nullptr) return;
  fprintf(fp, "%d %d %d\n", s_info.crashes, s_info.watchdogs, s_info.brownouts);
  fwrite(report.data(), 1, report.length(), fp);
  fclose(fp);
}
#else
void ResetInfoInit() {
}
#endif

}  // namespace shelly
