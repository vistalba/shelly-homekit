// Runs shelly_init.cpp of a model in all kinds of circumstances and prints what it does.
#include <map>
#include <unistd.h>
#include <sys/wait.h>

#include "stub.hpp"

Scenario s;
int s_sda = SDA;
struct mgos_config mgos_sys_config;
static std::string s_out;

void T(const char *fmt, ...) {
  char b[400];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof(b), fmt, ap);
  va_end(ap);
  s_out += std::string("  ") + b + "\n";
}

namespace shelly {
static std::vector<std::unique_ptr<Input>> s_in;
static std::vector<std::unique_ptr<Output>> s_outputs;
static std::vector<std::unique_ptr<PowerMeter>> s_pms;
template <class X>
static X *Find(const std::vector<std::unique_ptr<X>> &v, int id) {
  for (auto &x : v)
    if (x->id == id) return x.get();
  return nullptr;
}
Input *FindInput(int id) {
  return Find(s_in, id);
}
Output *FindOutput(int id) {
  return Find(s_outputs, id);
}
PowerMeter *FindPM(int id) {
  return Find(s_pms, id);
}

static void Run(bool comps) {
  auto &f = mgos_sys_config.factory;
  f.model = s.new_rev ? "SNSW-102P16EU" : nullptr;
  f.batch = "x";
  f.calib.done = s.calib;
  f.calib.scales0 = {11, 12, 13, 14};
  f.calib.gains0 = {21, 22, 23, 24, 25, 26};
  std::unique_ptr<TempSensor> sys_temp;
  CreatePeripherals(&s_in, &s_outputs, &s_pms, &sys_temp);
  if (!comps) return;
  s_out.clear();
  Accs accs;
  Comps c;
  accs.emplace_back(new mgos::hap::Accessory(1, 0, "main", nullptr));
  // Is called again whenever settings have been changed.
  for (int i = 0; i < 2; i++) {
    c.clear();
    T("%s", i ? "again" : "first");
    CreateComponents(&c, &accs, nullptr);
    for (auto &x : c) T("component %d", x->id);
  }
}
}  // namespace shelly

// A new process for each of them because there are global variables.
static std::string Get(bool comps) {
  int p[2];
  if (pipe(p)) abort();
  pid_t pid = fork();
  if (pid == 0) {
    shelly::Run(comps);
    std::string r = s_out;
    for (size_t o = 0; o < r.size();) o += write(p[1], r.data() + o, r.size() - o);
    _exit(0);
  }
  close(p[1]);
  std::string r;
  char b[4096];
  for (ssize_t n; (n = read(p[0], b, sizeof(b))) > 0;) r.append(b, n);
  close(p[0]);
  int st;
  waitpid(pid, &st, 0);
  if (st != 0) r += "  CRASH\n";
  return r;
}

static std::vector<std::pair<std::string, std::string>> s_res;
static void Add(const std::string &name, const std::string &trace) {
  for (auto &r : s_res)
    if (r.first == trace) {
      r.second += " " + name;
      return;
    }
  s_res.emplace_back(trace, name);
}
static void Print(const char *what) {
  for (auto &r : s_res) printf("%s [%s]\n%s", what, r.second.c_str(), r.first.c_str());
  s_res.clear();
}

int main() {
  static const char *const addons[] = {"no-addon", "addon-without-sensors", "1wire", "dht"};
  for (s.addon = 0; s.addon < 4; s.addon++)
    for (s.new_rev = 0; s.new_rev < 2; s.new_rev++)
      for (s.calib = 0; s.calib < 2; s.calib++)
        Add(std::string(addons[s.addon]) + (s.new_rev ? "+new-revision" : "") + (s.calib ? "+calibrated" : ""), Get(false));
  s.addon = s.new_rev = s.calib = 0;
  for (s.fail = 1; s.fail < 4; s.fail++) Add("meter-fails-" + std::to_string(s.fail), Get(false));
  s.fail = 0;
  Print("peripherals");
  for (s.mode = 0; s.mode < 8; s.mode++)
    for (int in_mode : {0, 1, 3, 4, 5, 6})
      for (s.legacy = 0; s.legacy < 2; s.legacy++)
        for (s.addon = 0; s.addon < 4; s.addon++) {
          s.in_mode = in_mode;
          Add("m" + std::to_string(s.mode) + "i" + std::to_string(in_mode) + "l" + std::to_string(s.legacy) + "a" + std::to_string(s.addon),
              Get(true));
        }
  Print("components");
  return 0;
}
