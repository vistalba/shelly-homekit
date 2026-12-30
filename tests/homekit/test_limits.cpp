// Values that handlers return are limited to what the characteristic allows: the ADK aborts otherwise.
// Usage: see build.sh
#include <cmath>
#include <cstdio>

#include "mgos_hap_accessory.hpp"
#include "mgos_hap_chars.hpp"

extern "C" {
#include "HAPCharacteristic.h"
}

using namespace mgos::hap;

// Not needed here, mgos_hap_accessory.cpp depends on the rest of the firmware.
HAPAccessoryServerRef *Accessory::server() const {
  return nullptr;
}
const HAPAccessory *Accessory::GetHAPAccessory() const {
  return nullptr;
}

static int s_num = 0, s_failed = 0;
static HAPAccessoryServerRef s_server;
static const HAPService s_service = {};
static const HAPAccessory s_accessory = {};

template <class C, class H, class R, typename T, typename F>
static void Test(const char *name, F read, T min, T max, T step, T in, T want,
                 HAPError want_err = kHAPError_None) {
  C c(1, &kHAPCharacteristicType_Name, min, max, step,
      [in](HAPAccessoryServerRef *, const R *, T *v) {
        *v = in;
        return kHAPError_None;
      },
      true, nullptr, "test");
  R r = {};
  r.characteristic = (const H *) c.GetHAPCharacteristic();
  r.service = &s_service;
  r.accessory = &s_accessory;
  T v = 0;
  HAPError err = read(&s_server, &r, &v, nullptr);
  double diff = (double) v - (double) want;
  bool ok = err == want_err && (err || (diff < 0.001 && diff > -0.001));
  s_num++;
  if (ok) return;
  printf("FAIL %s: %g -> %g\n", name, (double) in, (double) v);
  s_failed++;
}
#define TEST(T, ...)                                                          \
  Test<T##Characteristic, HAP##T##Characteristic,                             \
       HAP##T##CharacteristicReadRequest>(#T, HAP##T##CharacteristicHandleRead, \
                                          __VA_ARGS__)

int main() {
  // Humidity
  for (float f : {45.0f, 45.3f, 45.1f}) TEST(Float, 0.0f, 100.0f, 1.0f, f, 45.0f);
  TEST(Float, 0.0f, 100.0f, 1.0f, 45.7f, 46.0f);
  TEST(Float, 0.0f, 100.0f, 1.0f, 104.2f, 100.0f);
  TEST(Float, 0.0f, 100.0f, 1.0f, -3.0f, 0.0f);
  TEST(Float, 0.0f, 100.0f, 1.0f, NAN, 0.0f, kHAPError_Busy);
  TEST(Float, 0.0f, 100.0f, 1.0f, INFINITY, 100.0f);
  // Temperature: all values stay as they are
  for (int i = -550; i <= 1250; i++)
    TEST(Float, -55.0f, 125.0f, 0.1f, truncf(i) / 10, truncf(i) / 10);
  TEST(Float, -55.0f, 125.0f, 0.1f, 130.0f, 125.0f);
  TEST(Float, -55.0f, 125.0f, 0.1f, -99.0f, -55.0f);
  // Others
  TEST(UInt8, uint8_t(0), uint8_t(100), uint8_t(1), uint8_t(255), uint8_t(100));
  TEST(UInt8, uint8_t(0), uint8_t(100), uint8_t(1), uint8_t(42), uint8_t(42));
  TEST(UInt16, uint16_t(0), uint16_t(65535), uint16_t(1), uint16_t(65535), uint16_t(65535));
  TEST(UInt32, 50u, 400u, 1u, 0u, 50u);
  TEST(UInt32, 50u, 400u, 1u, ~0u, 400u);
  TEST(UInt32, 50u, 400u, 25u, 99u, 75u);
  TEST(UInt64, uint64_t(0), uint64_t(9), uint64_t(1), uint64_t(12), uint64_t(9));
  TEST(Int, int32_t(-90), int32_t(0), int32_t(1), int32_t(-91), int32_t(-90));
  TEST(Int, int32_t(-90), int32_t(0), int32_t(1), int32_t(-45), int32_t(-45));
  TEST(Int, int32_t(-90), int32_t(0), int32_t(1), int32_t(7), int32_t(0));
  printf("%d values, %d failed\n", s_num, s_failed);
  return s_failed != 0;
}
