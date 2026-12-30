/*
 * Tests cryptography of HomeKit (HAPMbedTLS.c) with invalid keys and if there is not enough memory:
 * device must not restart and the other side must not be able to predict a result.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "HAP.h"
#include "HAPCrypto.h"

static long s_fail_in;
static bool s_failed;

void* fuzz_calloc(size_t m, size_t n) {
    if (s_fail_in > 0 && --s_fail_in == 0) {
        s_failed = true;
        return NULL;
    }
    return calloc(m, n);
}

void* fuzz_realloc(void* p, size_t n) {
    return realloc(p, n);
}

void HAPPlatformRandomNumberFill(void* bytes, size_t n) {
    for (size_t i = 0; i < n; i++) ((uint8_t*) bytes)[i] = (uint8_t) rand();
}
HAP_NORETURN void HAPPlatformAbort(void) {
    printf("FAIL device restarts\n");
    exit(1);
}
void HAPPlatformLogCapture(const HAPLogObject* log, HAPLogType type, const char* msg, const void* b, size_t n) {
}
HAPPlatformLogEnabledTypes HAPPlatformLogGetEnabledTypes(const HAPLogObject* log) {
    return kHAPPlatformLogEnabledTypes_None;
}

static int s_errors;
static void ck(const char* what, bool ok) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) s_errors++;
}
static bool is_zero(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (p[i]) return false;
    return true;
}

static int secret(uint8_t* S, const uint8_t* A, const uint8_t* b, const uint8_t* u, const uint8_t* v) {
    memset(S, 0, SRP_PREMASTER_SECRET_BYTES);
    return HAP_srp_premaster_secret(S, A, b, u, v);
}

int main(void) {
    /* Points of low order, the shared secret would always be 0. */
    static const uint8_t low[][X25519_BYTES] = {
        { 0 },
        { 1 },
        { 0xe0, 0xeb, 0x7a, 0x7c, 0x3b, 0x41, 0xb8, 0xae, 0x16, 0x56, 0xe3, 0xfa, 0xf1, 0x9f, 0xc4, 0x6a,
          0xda, 0x09, 0x8d, 0xeb, 0x9c, 0x32, 0xb1, 0xfd, 0x86, 0x62, 0x05, 0x16, 0x5f, 0x49, 0xb8, 0x00 },
        { 0x5f, 0x9c, 0x95, 0xbc, 0xa3, 0x50, 0x8c, 0x24, 0xb1, 0xd0, 0xb1, 0x55, 0x9c, 0x83, 0xef, 0x5b,
          0x04, 0x44, 0x5c, 0xc4, 0x58, 0x1c, 0x8e, 0x86, 0xd8, 0x22, 0x4e, 0xdd, 0xd0, 0x9f, 0x11, 0x57 },
        { 0xec, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
          0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f },
    };
    uint8_t n[32], m[32], pn[32], pm[32], r1[32], r2[32];
    HAPPlatformRandomNumberFill(n, sizeof n);
    HAPPlatformRandomNumberFill(m, sizeof m);
    HAP_X25519_scalarmult_base(pn, n);
    HAP_X25519_scalarmult_base(pm, m);
    HAP_X25519_scalarmult(r1, n, pm);
    HAP_X25519_scalarmult(r2, m, pn);
    ck("X25519", memcmp(r1, r2, 32) == 0 && !is_zero(r1, 32));
    bool ok = true;
    for (size_t i = 0; i < HAPArrayCount(low); i++) {
        memset(r1, 0, 32);
        memset(r2, 0, 32);
        HAP_X25519_scalarmult(r1, n, low[i]);
        HAP_X25519_scalarmult(r2, n, low[i]);
        ok &= !is_zero(r1, 32) && memcmp(r1, r2, 32) != 0;
    }
    ck("X25519 with invalid keys", ok);

    ok = true;
    int cnt = 0;
    for (long i = 1;; i++, cnt++) {
        memset(r1, 0, 32);
        s_failed = false, s_fail_in = i;
        HAP_X25519_scalarmult(r1, n, pm);
        s_fail_in = 0;
        if (!s_failed) break;
        ok &= !is_zero(r1, 32);
    }
    printf("  %d allocations\n", cnt);
    ck("X25519 without memory", ok && cnt > 5);

    static uint8_t salt[SRP_SALT_BYTES], v[SRP_VERIFIER_BYTES], v2[SRP_VERIFIER_BYTES], b[SRP_SECRET_KEY_BYTES], B[SRP_PUBLIC_KEY_BYTES],
        A[SRP_PUBLIC_KEY_BYTES], u[SRP_SCRAMBLING_PARAMETER_BYTES], S[SRP_PREMASTER_SECRET_BYTES], S2[SRP_PREMASTER_SECRET_BYTES];
    HAPPlatformRandomNumberFill(b, sizeof b);
    HAPPlatformRandomNumberFill(A + 1, sizeof A - 1);
#define V(x) HAP_srp_verifier(x, salt, (const uint8_t*) "Pair-Setup", 10, (const uint8_t*) "111-22-333", 10)
    V(v);
    HAP_srp_public_key(B, b, v);
    HAP_srp_scrambling_parameter(u, A, B);
    ck("SRP", secret(S, A, b, u, v) == 0 && !is_zero(S, sizeof S));
    static const uint8_t zero[SRP_PUBLIC_KEY_BYTES];
    ck("SRP with invalid key", secret(S2, zero, b, u, v) == 1);

    ok = true, cnt = 0;
    int unsafe = 0;
    for (long i = 1;; i++, cnt++) {
        s_failed = false, s_fail_in = i;
        int e = secret(S2, A, b, u, v);
        s_fail_in = 0;
        if (!s_failed) break;
        if (e == 0 && memcmp(S, S2, sizeof S) != 0) ok = false, unsafe += is_zero(S2, sizeof S2);
    }
    printf("  %d allocations, secret was 0 in %d cases\n", cnt, unsafe);
    ck("SRP without memory", ok && cnt > 5);

    ok = true, cnt = 0;
    for (long i = 1;; i++, cnt++) {
        memset(v2, 0, sizeof v2);
        s_failed = false, s_fail_in = i;
        V(v2);
        s_fail_in = 0;
        if (!s_failed) break;
        ok &= !is_zero(v2, sizeof v2);
    }
    ck("SRP verifier without memory", ok && cnt > 2);

    ok = true, cnt = 0;
    for (long i = 1;; i++, cnt++) {
        memset(r1, 0, 32);
        s_failed = false, s_fail_in = i;
        HAP_hkdf_sha512(r1, 32, n, 32, salt, 16, m, 32);
        s_fail_in = 0;
        if (!s_failed) break;
        ok &= !is_zero(r1, 32);
    }
    ck("HKDF without memory", ok && cnt > 0);
    printf(s_errors ? "%d failed\n" : "All good\n", s_errors);
    return s_errors != 0;
}
