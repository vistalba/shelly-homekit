// Stand-ins for everything that shelly_init.cpp of the models uses: they write down what they are called with.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#define UNUSED_ARG __attribute__((unused))
#define LOG(l, x)
enum { LL_ERROR, LL_INFO };

// Scenario.
struct Scenario {
  int addon, new_rev, calib, mode, in_mode, legacy, fail;  // fail: power meter 1, 2 or 3 - ADE7953
};
extern Scenario s;

__attribute__((format(printf, 1, 2))) void T(const char *fmt, ...);

// Settings. Name is enough to see which one is used, except for those that make a difference.
#define CFG(t)          \
  struct mgos_config_##t { \
    const char *tag;    \
    const char *name;   \
    int in_mode;        \
    bool svc_hidden;    \
  };
CFG(sw) CFG(in) CFG(lb) CFG(gdo) CFG(wc) CFG(led)
#define CFG_GET(t, n)                                              \
  static inline struct mgos_config_##t *mgos_sys_config_get_##n() { \
    static struct mgos_config_##t c = {#n, #n, 0, false};          \
    c.in_mode = s.in_mode;                                         \
    c.svc_hidden = s.legacy;                                       \
    return &c;                                                     \
  }
struct mgos_config_scales {
  float voltage_scale, current_scale, aenergy_scale, apower_scale;
};
struct mgos_config_gains {
  float avgain, aigain, awgain, bvgain, bigain, bwgain;
};
struct mgos_config_factory {
  const char *model, *batch;
  struct {
    bool done;
    mgos_config_scales scales0;
    mgos_config_gains gains0;
  } calib;
};
extern struct mgos_config {
  mgos_config_factory factory;
} mgos_sys_config;
static inline int mgos_sys_config_get_shelly_mode() {
  return s.mode;
}
static inline bool mgos_sys_config_get_shelly_legacy_hap_layout() {
  return s.legacy;
}
extern int s_sda;
static inline int mgos_sys_config_get_i2c_sda_gpio() {
  return s_sda;
}
static inline void mgos_sys_config_set_i2c_sda_gpio(int v) {
  T("set i2c.sda_gpio %d", v), s_sda = v;
}
static inline bool mgos_sys_config_save(struct mgos_config *, bool, char **) {
  T("save settings");
  return true;
}
#include "config.gen.hpp"  // Settings of this model.

// Hardware.
enum mgos_gpio_pull_type { MGOS_GPIO_PULL_NONE, MGOS_GPIO_PULL_UP, MGOS_GPIO_PULL_DOWN };
static inline bool mgos_gpio_setup_output(int pin, bool v) {
  T("GPIO %d output, %d", pin, v);
  return true;
}
static inline bool mgos_gpio_setup_input(int pin, enum mgos_gpio_pull_type pull) {
  T("GPIO %d input, pull %d", pin, pull);
  return true;
}
static inline void mgos_usleep(int) {
}
static inline void mgos_msleep(int) {
}
static inline void *mgos_i2c_get_global() {
  return nullptr;
}
enum { MGOS_ADE7953_PGA_GAIN_2 = 2, MGOS_ADE7953_PGA_GAIN_8 = 8 };
enum { MGOS_NEOPIXEL_ORDER_GRB = 1 };
struct mgos_ade7953 {};
struct mgos_config_ade7953 {
  float voltage_scale, voltage_offset, current_scale_0, current_scale_1, current_offset_0, current_offset_1, apower_scale_0,
      apower_scale_1, aenergy_scale_0, aenergy_scale_1;
  int voltage_pga_gain, current_pga_gain_0, current_pga_gain_1;
};
static inline struct mgos_ade7953 *mgos_ade7953_create(void *, const struct mgos_config_ade7953 *c) {
  static struct mgos_ade7953 a;
  T("ADE7953 %g %g, %g %g %g %g, %g %g, %g %g, gain %d %d %d", c->voltage_scale, c->voltage_offset, c->current_scale_0,
    c->current_scale_1, c->current_offset_0, c->current_offset_1, c->apower_scale_0, c->apower_scale_1, c->aenergy_scale_0,
    c->aenergy_scale_1, c->voltage_pga_gain, c->current_pga_gain_0, c->current_pga_gain_1);
  return s.fail == 3 ? nullptr : &a;
}
static inline bool mgos_ade7953_write_reg(struct mgos_ade7953 *, int reg, float v) {
  T("ADE7953 register 0x%x = %g", reg, v);
  return true;
}
struct bl0942_cfg {
  float voltage_scale, current_scale, apower_scale, aenergy_scale;
};

// HomeKit.
typedef int HAPError;
enum { kHAPError_None };
enum { kHAPAccessoryCategory_Lighting = 5, kHAPAccessoryCategory_BridgedAccessory = 2 };
struct HAPAccessoryIdentifyRequest {};
struct HAPAccessoryServerRef {};
struct HAPService {};
static const HAPService mgos_hap_accessory_information_service = {};
namespace mgos {
namespace hap {
struct Service {
  std::string tag;
  void set_primary(bool v) {
    T("%s: primary %d", tag.c_str(), v);
  }
};
struct Accessory {
  using IdentifyCB = std::function<HAPError(const HAPAccessoryIdentifyRequest *)>;
  std::string tag;
  Accessory(int aid, int category, const std::string &name, const IdentifyCB &cb, HAPAccessoryServerRef * = nullptr)
      : tag("accessory " + std::to_string(aid)) {
    T("new %s, category %d, %s", tag.c_str(), category, name.c_str());
    if (cb) cb(nullptr);
  }
  void SetCategory(int c) {
    T("%s: category %d", tag.c_str(), c);
  }
  void AddHAPService(const HAPService *) {
    T("%s: add information", tag.c_str());
  }
  void AddService(Service *svc) {
    T("%s: add %s", tag.c_str(), svc->tag.c_str());
  }
  void SetIdentifyCB(const IdentifyCB &cb) {
    T("%s: identify", tag.c_str());
    cb(nullptr);
  }
};
}  // namespace hap
}  // namespace mgos

namespace shelly {
using namespace std::placeholders;
enum { STATUS_UNAVAILABLE = 14 };
struct Status {
  int code = 0;
  bool ok() const {
    return code == 0;
  }
  std::string ToString() const {
    return "";
  }
  static Status OK() {
    return Status();
  }
};
}  // namespace shelly
namespace mgos {
static inline shelly::Status Errorf(int code, const char *) {
  return shelly::Status{code};
}
}  // namespace mgos
namespace shelly {
#include "enums.gen.hpp"  // From shelly_common.hpp.

struct Input {
  enum class Event { kChange };
  std::string tag, desc;
  int id;
  Input(const char *type, int id, int pin, int on, int pull, bool reset) : id(id) {
    char b[100];
    snprintf(b, sizeof(b), "input %d", id);
    tag = b;
    // Nothing happens to the pin before Init().
    snprintf(b, sizeof(b), "%s, GPIO %d, on %d, pull %d, reset %d", type, pin, on, pull, reset);
    desc = b;
  }
  void AddHandler(std::function<void(Event, bool)> h) {
    T("%s: handler", tag.c_str());
    h(Event::kChange, false);
  }
  void Init() {
    T("%s: %s", tag.c_str(), desc.c_str());
  }
};
struct InputPin : Input {
  InputPin(int id, int pin, int on, enum mgos_gpio_pull_type pull, bool reset) : Input("InputPin", id, pin, on, pull, reset) {
  }
};
struct NoisyInputPin : Input {
  NoisyInputPin(int id, int pin, int on, enum mgos_gpio_pull_type pull, bool reset)
      : Input("NoisyInputPin", id, pin, on, pull, reset) {
  }
};
struct Output {
  int id;
  Output(int id) : id(id) {
  }
  void SetStatePWM(float v, const char *) {
    T("output %d: PWM %g", id, v);
  }
};
struct OutputPin : Output {
  OutputPin(int id, int pin, int on) : Output(id) {
    T("output %d: GPIO %d, on %d", id, pin, on);
  }
};
struct StatusLED : Output {
  StatusLED(int id, int pin, int num, int order, Output *chained, const struct mgos_config_led *cfg) : Output(id) {
    T("output %d: StatusLED, GPIO %d, %d LEDs, order %d, after %d, %s", id, pin, num, order, chained ? chained->id : 0, cfg->tag);
  }
};
struct PowerMeter {
  int id;
  PowerMeter(int id) : id(id) {
  }
  Status Init() {
    T("meter %d: init", id);
    return Status{s.fail == id ? STATUS_UNAVAILABLE : 0};
  }
};
struct BL0937PowerMeter : PowerMeter {
  BL0937PowerMeter(int id, int cf, int cf1, int sel, int interval, float coeff) : PowerMeter(id) {
    T("meter %d: BL0937, CF %d, CF1 %d, SEL %d, %d, %g", id, cf, cf1, sel, interval, coeff);
  }
};
struct BL0942PowerMeter : PowerMeter {
  BL0942PowerMeter(int id, int tx, int rx, int interval, int uart, struct bl0942_cfg c) : PowerMeter(id) {
    T("meter %d: BL0942, TX %d, RX %d, %d, UART %d, %g %g %g %g", id, tx, rx, interval, uart, c.voltage_scale, c.current_scale,
      c.apower_scale, c.aenergy_scale);
  }
};
struct ADE7953PowerMeter : PowerMeter {
  ADE7953PowerMeter(int id, struct mgos_ade7953 *, int ch) : PowerMeter(id) {
    T("meter %d: ADE7953 channel %d", id, ch);
  }
};
struct MockPowerMeter : PowerMeter {
  using PowerMeter::PowerMeter;
};
struct TempSensor {
  virtual ~TempSensor() {
  }
};
struct TempSensorSDNT1608X103F3950 : TempSensor {
  TempSensorSDNT1608X103F3950(int adc, float v, float r) {
    T("device temperature: ADC %d, %g V, %g ohm", adc, v, r);
  }
};
struct MockTempSensor : TempSensor {
  MockTempSensor(float) {
  }
};
static MockTempSensor *g_mock_sys_temp_sensor UNUSED_ARG;
static std::vector<MockPowerMeter *> g_mock_pms UNUSED_ARG;
static inline void MockRPCInit() {
}
struct Onewire {
  Onewire(int in, int out) {
    T("1-Wire: in %d, out %d", in, out);
  }
  ~Onewire() {
    T("1-Wire: end");
  }
  std::vector<std::unique_ptr<TempSensor>> DiscoverAll() {
    std::vector<std::unique_ptr<TempSensor>> r;
    if (s.addon == 2) r.emplace_back(new TempSensor), r.emplace_back(new TempSensor);
    T("1-Wire: %d sensors", (int) r.size());
    return r;
  }
};
static inline std::vector<std::unique_ptr<TempSensor>> DiscoverDHTSensors(int in, int out) {
  std::vector<std::unique_ptr<TempSensor>> r;
  if (s.addon == 3) r.emplace_back(new TempSensor);
  T("DHT: in %d, out %d, %d sensors", in, out, (int) r.size());
  return r;
}

struct Component {
  int id;
  Component(int id) : id(id) {
  }
  virtual ~Component() {
  }
};
using Comps = std::vector<std::unique_ptr<Component>>;
using Accs = std::vector<std::unique_ptr<mgos::hap::Accessory>>;
struct ShellySwitch : Component {
  using Component::Component;
  void AddInput(Input *in) {
    T("switch %d: add input %d", id, in->id);
  }
};
Input *FindInput(int id);
Output *FindOutput(int id);
PowerMeter *FindPM(int id);
template <class X>
int I(X *x) {
  return x ? x->id : 0;
}
static inline bool DetectAddon(int in, int out) {
  T("detect add-on: in %d, out %d", in, out);
  return s.addon != 0;
}
static inline void RestoreUART() {
  T("restore UART");
}
static inline void InitSysLED(int pin, bool on) {
  T("LED: GPIO %d, on %d", pin, on);
}
static inline void InitSysBtn(int pin, bool on) {
  T("button: GPIO %d, on %d", pin, on);
}
static inline void HandleInputResetSequence(Input *in, int out, Input::Event, bool) {
  T("%s: reset sequence, blinks GPIO %d", in->tag.c_str(), out);
}
static inline void CreateHAPSensors(std::vector<std::unique_ptr<TempSensor>> *sensors, Comps *, Accs *, HAPAccessoryServerRef *) {
  T("HomeKit: %d sensors", (int) sensors->size());
}
static inline void CreateHAPSwitch(int id, const mgos_config_sw *sw, const mgos_config_in *in, Comps *comps, Accs *,
                                   HAPAccessoryServerRef *, bool pri, Output *led = nullptr) {
  T("HomeKit: switch %d, %s, %s, primary %d, LED %d", id, sw->tag, in ? in->tag : "-", pri, I(led));
  comps->emplace_back(new ShellySwitch(id));
}
struct LightBulbControllerBase {
  std::string tag;
  virtual ~LightBulbControllerBase() {
  }
};
struct WhiteController : LightBulbControllerBase {
  WhiteController(mgos_config_lb *c, Output *w) {
    tag = std::string("white ") + c->tag + " " + std::to_string(I(w));
  }
};
struct CCTController : LightBulbControllerBase {
  CCTController(mgos_config_lb *c, Output *a, Output *b) {
    tag = std::string("CCT ") + c->tag + " " + std::to_string(I(a)) + " " + std::to_string(I(b));
  }
};
struct RGBWController : LightBulbControllerBase {
  RGBWController(mgos_config_lb *c, Output *r, Output *g, Output *b, Output *w) {
    tag = std::string("RGBW ") + c->tag + " " + std::to_string(I(r)) + " " + std::to_string(I(g)) + " " + std::to_string(I(b)) + " " +
          std::to_string(I(w));
  }
};
namespace hap {
struct LightBulb;
struct AdaptiveLighting {
  AdaptiveLighting(LightBulb *, mgos_config_lb *c) {
    T("adaptive lighting %s", c->tag);
  }
  Status Init() {
    return Status();
  }
};
struct LightBulb : Component, mgos::hap::Service {
  LightBulb(int id, Input *in, std::unique_ptr<LightBulbControllerBase> c, mgos_config_lb *cfg, bool optional) : Component(id) {
    tag = "light " + std::to_string(id);
    T("%s: input %d, %s, %s, optional %d", tag.c_str(), I(in), c->tag.c_str(), cfg->tag, optional);
  }
  Status Init() {
    T("%s: init", tag.c_str());
    return Status();
  }
  void Identify() {
    T("%s: identify", tag.c_str());
  }
  void SetAdaptiveLight(std::unique_ptr<AdaptiveLighting>) {
    T("%s: adaptive", tag.c_str());
  }
};
static inline void CreateHAPInput(int id, const mgos_config_in *c, Comps *comps, Accs *, HAPAccessoryServerRef *) {
  T("HomeKit: input %d, %s", id, c->tag);
  comps->emplace_back(new Component(100 + id));
}
static inline void CreateHAPGDO(int id, Input *i1, Input *i2, Output *o1, Output *o2, mgos_config_gdo *c, Comps *comps, Accs *,
                                HAPAccessoryServerRef *, bool pri) {
  T("HomeKit: garage door %d, inputs %d %d, outputs %d %d, %s, primary %d", id, I(i1), I(i2), I(o1), I(o2), c->tag, pri);
  comps->emplace_back(new Component(200 + id));
}
static inline void CreateHAPWC(int id, Input *i1, Input *i2, Output *o1, Output *o2, PowerMeter *p1, PowerMeter *p2,
                               mgos_config_wc *c, mgos_config_in *c1, mgos_config_in *c2, Comps *comps, Accs *,
                               HAPAccessoryServerRef *) {
  T("HomeKit: shutter %d, inputs %d %d, outputs %d %d, meters %d %d, %s %s %s", id, I(i1), I(i2), I(o1), I(o2), I(p1), I(p2),
    c->tag, c1->tag, c2->tag);
  comps->emplace_back(new Component(300 + id));
}
}  // namespace hap

void CreatePeripherals(std::vector<std::unique_ptr<Input>> *inputs, std::vector<std::unique_ptr<Output>> *outputs,
                       std::vector<std::unique_ptr<PowerMeter>> *pms, std::unique_ptr<TempSensor> *sys_temp);
void CreateComponents(Comps *comps, Accs *accs, HAPAccessoryServerRef *svr);
}  // namespace shelly
