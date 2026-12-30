/*
 * Runs the HomeKit server of the firmware and sends it random data.
 *
 * Input is a list of steps: connect, send, disconnect, let time pass, change of
 * a value, failed memory allocation... See step().
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "HAP+Internal.h"
#include "HAPPlatform+Init.h"
#include "HAPPlatformAccessorySetup+Init.h"
#include "HAPPlatformClock+Test.h"
#include "HAPPlatformKeyValueStore+Init.h"
#include "HAPPlatformServiceDiscovery+Init.h"
#include "HAPPlatformTCPStreamManager+Init.h"
#include "HAPPlatformTCPStreamManager+Test.h"
#include "harness.h"

void __sanitizer_print_stack_trace(void);

#define CHECK(x) \
    do { \
        if (!(x)) abort(); \
    } while (0)

/* Memory */

static int s_fail_in, s_fail_num; /* Allocation that fails and how many. */
static size_t s_max_alloc;

void* fuzz_realloc(void* p, size_t n) {
    if (s_fail_in > 0 && --s_fail_in == 0) {
        if (--s_fail_num > 0) s_fail_in = 1;
        if (n > 0) return NULL;
    }
    if (n > s_max_alloc) s_max_alloc = n;
    if (n == 0) { /* As on the device. */
        free(p);
        return NULL;
    }
    return realloc(p, n);
}
void* fuzz_calloc(size_t m, size_t n) {
    void* p = fuzz_realloc(NULL, m * n);
    if (p != NULL) memset(p, 0, m * n);
    return p;
}

HAP_NORETURN void HAPPlatformAbort(void) {
    __sanitizer_print_stack_trace();
    fprintf(stderr, "HAPPlatformAbort: device restarts\n");
    abort();
}

uint32_t HAPPlatformGetCompatibilityVersion(void) {
    return HAP_PLATFORM_COMPATIBILITY_VERSION;
}
const char* HAPPlatformGetIdentification(void) {
    return "Test";
}
const char* HAPPlatformGetVersion(void) {
    return "1";
}
const char* HAPPlatformGetBuild(void) {
    return "1";
}

/* Accessories: one characteristic of every type. */

static uint8_t s_data[256];
static size_t s_data_len;

/* Data is shared by all types. As in mgos_hap_chars.hpp, only values within the limits are returned. */
#define RW(T, V, LIMIT) \
    static HAPError Read##T(HAPAccessoryServerRef* s, const HAP##T##CharacteristicReadRequest* r, V* v, void* c) { \
        (void) s, (void) r, (void) c, memcpy(v, s_data, sizeof *v); \
        LIMIT; \
        return kHAPError_None; \
    } \
    static HAPError Write##T(HAPAccessoryServerRef* s, const HAP##T##CharacteristicWriteRequest* r, V v, void* c) { \
        (void) r, (void) c, memcpy(s_data, &v, sizeof v); \
        HAPAccessoryServerRaiseEvent(s, r->characteristic, r->service, r->accessory); \
        return kHAPError_None; \
    }
RW(UInt8, uint8_t, *v %= 101)
RW(UInt16, uint16_t, *v = (uint16_t)(*v % 101 * 5))
RW(UInt32, uint32_t, *v %= 3601)
RW(UInt64, uint64_t, (void) 0)
RW(Int, int32_t, *v %= 101)
static HAPError ReadBool(HAPAccessoryServerRef* s, const HAPBoolCharacteristicReadRequest* r, bool* v, void* c) {
    (void) s, (void) r, (void) c, *v = s_data[0] & 1;
    return kHAPError_None;
}
static HAPError WriteBool(HAPAccessoryServerRef* s, const HAPBoolCharacteristicWriteRequest* r, bool v, void* c) {
    (void) c, s_data[0] = v;
    HAPAccessoryServerRaiseEvent(s, r->characteristic, r->service, r->accessory);
    return kHAPError_None;
}
static HAPError ReadFloat(HAPAccessoryServerRef* s, const HAPFloatCharacteristicReadRequest* r, float* v, void* c) {
    (void) s, (void) r, (void) c, *v = (float) s_data[0];
    return kHAPError_None;
}
static HAPError WriteFloat(HAPAccessoryServerRef* s, const HAPFloatCharacteristicWriteRequest* r, float v, void* c) {
    (void) s, (void) r, (void) c, s_data[0] = (v > 0 && v < 256) ? (uint8_t) v : 0;
    return kHAPError_None;
}
static HAPError ReadString(HAPAccessoryServerRef* s, const HAPStringCharacteristicReadRequest* r, char* v, size_t n, void* c) {
    (void) s, (void) r, (void) c;
    if (n < 65) return kHAPError_OutOfResources;
    memset(v, '"', 64), v[64] = 0; /* Has to be escaped. */
    return kHAPError_None;
}
static HAPError WriteString(HAPAccessoryServerRef* s, const HAPStringCharacteristicWriteRequest* r, const char* v, void* c) {
    (void) s, (void) r, (void) c, s_data[0] = (uint8_t) strlen(v);
    return kHAPError_None;
}
static HAPError ReadData(HAPAccessoryServerRef* s, const HAPDataCharacteristicReadRequest* r, void* v, size_t n, size_t* l, void* c) {
    (void) s, (void) r, (void) c;
    *l = s_data_len < n ? s_data_len : n;
    memcpy(v, s_data, *l);
    return kHAPError_None;
}
static HAPError WriteData(HAPAccessoryServerRef* s, const HAPDataCharacteristicWriteRequest* r, const void* v, size_t n, void* c) {
    (void) s, (void) r, (void) c;
    s_data_len = n < sizeof s_data ? n : sizeof s_data;
    memcpy(s_data, v, s_data_len);
    return kHAPError_None;
}
static HAPError ReadTLV8(HAPAccessoryServerRef* s, const HAPTLV8CharacteristicReadRequest* r, HAPTLVWriterRef* w, void* c) {
    (void) s, (void) r, (void) c;
    return HAPTLVWriterAppend(w, &(const HAPTLV) { .type = 1, .value = { .bytes = s_data, .numBytes = s_data_len } });
}
static HAPError WriteTLV8(HAPAccessoryServerRef* s, const HAPTLV8CharacteristicWriteRequest* q, HAPTLVReaderRef* r, void* c) {
    (void) s, (void) q, (void) c;
    for (;;) {
        bool found;
        HAPTLV t;
        HAPError err = HAPTLVReaderGetNext(r, &found, &t);
        if (err) return err;
        if (!found) return kHAPError_None;
        s_data_len = t.value.numBytes < sizeof s_data ? t.value.numBytes : sizeof s_data;
        memcpy(s_data, t.value.bytes, s_data_len);
    }
}

#define CH(T, IID, UUID, TIMED, ...) \
    static const HAP##T##Characteristic c##T = { .format = kHAPCharacteristicFormat_##T, \
                                                 .iid = IID, \
                                                 .characteristicType = &kHAPCharacteristicType_##UUID, \
                                                 .debugDescription = "c", \
                                                 .properties = { .readable = true, \
                                                                 .writable = true, \
                                                                 .supportsEventNotification = true, \
                                                                 .requiresTimedWrite = TIMED, \
                                                                 .supportsAuthorizationData = TIMED, \
                                                                 .ip = { .supportsWriteResponse = true } }, \
                                                 __VA_ARGS__.callbacks = { .handleRead = Read##T, \
                                                                           .handleWrite = Write##T } }
#define LIMITS(MAX, STEP) .constraints = { .minimumValue = 0, .maximumValue = MAX, .stepValue = STEP },
CH(Bool, 0x31, On, false, );
CH(UInt8, 0x32, TargetDoorState, true, LIMITS(100, 1));
CH(UInt16, 0x33, ColorTemperature, false, LIMITS(500, 5));
CH(UInt32, 0x34, SetDuration, false, LIMITS(3600, 1));
CH(UInt64, 0x35, ServiceSignature, false, LIMITS(UINT64_MAX, 1));
CH(Int, 0x36, Brightness, false, .constraints = { .minimumValue = -100, .maximumValue = 100, .stepValue = 1 }, );
CH(Float, 0x37, Hue, false, LIMITS(360, 1));
CH(String, 0x38, Name, false, .constraints = { .maxLength = 64 }, );
CH(Data, 0x39, Logs, false, .constraints = { .maxLength = 256 }, );
CH(TLV8, 0x3a, LockControlPoint, false, );

static const HAPService s_service = {
    .iid = 0x30,
    .serviceType = &kHAPServiceType_LightBulb,
    .debugDescription = "s",
    .name = "Light \"1\"",
    .properties = { .primaryService = true },
    .characteristics = (const HAPCharacteristic* const[]) { &cBool, &cUInt8, &cUInt16, &cUInt32, &cUInt64, &cInt, &cFloat,
                                                            &cString, &cData, &cTLV8, NULL },
};
static const HAPCharacteristic* const s_chars[] = { &cBool, &cUInt8, &cUInt16, &cUInt32, &cUInt64, &cInt, &cFloat, &cString,
                                                    &cData, &cTLV8 };

static HAPError Identify(HAPAccessoryServerRef* s, const HAPAccessoryIdentifyRequest* r, void* c) {
    (void) s, (void) r, (void) c;
    return kHAPError_None;
}
#define ACCESSORY(AID, CAT, ...) \
    { .aid = AID, .category = CAT, .name = "Test", .manufacturer = "Test", .model = "Test1,1", .serialNumber = "123456", \
      .firmwareVersion = "1.0.0", .hardwareVersion = "1", .services = (const HAPService* const[]) { __VA_ARGS__, NULL }, \
      .callbacks = { .identify = Identify } }
#include "TemplateDB.h"
static const HAPAccessory s_bridge =
        ACCESSORY(1, kHAPAccessoryCategory_Bridges, &accessoryInformationService, &hapProtocolInformationService, &pairingService);
static const HAPAccessory s_light =
        ACCESSORY(2, kHAPAccessoryCategory_BridgedAccessory, &accessoryInformationService, &s_service);
static const HAPAccessory* const s_bridged[] = { &s_light, NULL };

/* Server */

#define NUM_CONNS 3
#define SCRATCH_SIZE 1536 /* As in shelly_main.cpp */

static HAPPlatformKeyValueStore s_kvs;
static HAPPlatformKeyValueStoreItem s_kvs_items[32];
static HAPPlatformAccessorySetup s_setup;
static HAPPlatformServiceDiscovery s_sd;
static HAPPlatformTCPStreamManager s_tcp;
static HAPPlatformTCPStream s_streams[NUM_CONNS];
static HAPAccessoryServerRef s_server;
static HAPIPAccessoryServerStorage s_storage;
static HAPPlatformTCPStreamRef s_conns[NUM_CONNS];
static bool s_open[NUM_CONNS];
char g_resp[RESP_SIZE];
size_t g_resp_len;

static void HandleState(HAPAccessoryServerRef* server, void* context) {
    (void) server, (void) context;
}

void add_pairing(int key, bool admin) {
    uint8_t p[36 + 1 + 32 + 1] = { 'A', 'B', (uint8_t) key };
    p[36] = 3, p[69] = admin;
    CHECK(!HAPPlatformKeyValueStoreSet(
            &s_kvs, kHAPKeyValueStoreDomain_Pairings, (HAPPlatformKeyValueStoreKey) key, p, sizeof p));
}

/* Too much data for one read or connection closed in the middle of a response, following data is not at the start of
 * a frame. */
static bool s_partial[NUM_CONNS];

void server_start(void) {
    memset(s_open, 0, sizeof s_open);
    memset(s_partial, 0, sizeof s_partial);
    memset(s_data, 0, sizeof s_data);
    s_data_len = 20;
    s_fail_in = 0;
    s_max_alloc = 0;
    HAPPlatformKeyValueStoreCreate(
            &s_kvs, &(const HAPPlatformKeyValueStoreOptions) { .items = s_kvs_items, .numItems = HAPArrayCount(s_kvs_items) });
    HAPPlatformServiceDiscoveryCreate(&s_sd);
    HAPPlatformTCPStreamManagerCreate(
            &s_tcp, &(const HAPPlatformTCPStreamManagerOptions) { .tcpStreams = s_streams, .numTCPStreams = NUM_CONNS });
    /* From the heap, to find accesses past the end. */
    s_storage.numSessions = NUM_CONNS;
    s_storage.sessions = calloc(NUM_CONNS, sizeof(HAPIPSession));
    s_storage.scratchBuffer.bytes = malloc(SCRATCH_SIZE);
    s_storage.scratchBuffer.numBytes = SCRATCH_SIZE;
    HAPAccessoryServerCreate(
            &s_server,
            &(const HAPAccessoryServerOptions) { .maxPairings = kHAPPairingStorage_MinElements,
                                                 .ip = { .transport = &kHAPAccessoryServerTransport_IP,
                                                         .accessoryServerStorage = &s_storage } },
            &(const HAPPlatform) { .keyValueStore = &s_kvs,
                                   .accessorySetup = &s_setup,
                                   .ip = { .tcpStreamManager = &s_tcp, .serviceDiscovery = &s_sd } },
            &(const HAPAccessoryServerCallbacks) { .handleUpdatedState = HandleState },
            NULL);
    HAPAccessoryServerStartBridge(&s_server, &s_bridge, s_bridged, true);
    HAPPlatformClockAdvance(0);
}

static bool alive(int i) {
    return s_open[i] && s_streams[((HAPPlatformTCPStream*) s_conns[i]) - s_streams].isActive;
}

void conn_open(int i) {
    if (alive(i) || !HAPPlatformTCPStreamManagerIsListenerOpen(&s_tcp)) return;
    s_partial[i] = false;
    s_open[i] = (HAPPlatformTCPStreamManagerConnectToListener(&s_tcp, &s_conns[i]) == kHAPError_None);
}

void conn_close(int i) {
    if (!alive(i)) return;
    s_open[i] = false;
    HAPPlatformTCPStreamManagerClientClose(&s_tcp, s_conns[i]);
}

/* Removes the frames of encrypted data. Last one can only be incomplete if not everything has been read. */
static void unframe(bool all) {
    size_t o = 0, n = 0;
    if (g_resp_len == 0 || g_resp[0] == 'H' || g_resp[0] == 'E') return;
    while (o + 18 <= g_resp_len) {
        size_t l = (uint8_t) g_resp[o] | (size_t)(uint8_t) g_resp[o + 1] << 8;
        if (l > g_resp_len - o - 18) break;
        memmove(g_resp + n, g_resp + o + 2, l);
        n += l, o += l + 18;
    }
    CHECK(o == g_resp_len || !all);
    g_resp_len = n;
    g_resp[n] = 0;
}

static bool conn_read2(int i) {
    int idle = 0, steps = 0;
    g_resp_len = 0;
    while (alive(i)) {
        size_t n = 0;
        HAPError err = HAPPlatformTCPStreamClientRead(&s_tcp, s_conns[i], g_resp + g_resp_len, RESP_SIZE - 1 - g_resp_len, &n);
        if (err || n == 0) {
            if (!err && g_resp_len < RESP_SIZE - 1) { /* Closed by the server. */
                conn_close(i);
                g_resp[g_resp_len] = 0;
                return false;
            }
            if (g_resp_len >= RESP_SIZE - 1 || (((HAPPlatformTCPStream*) s_conns[i])->rx.numBytes == 0 && ++idle > 3)) break;
            if (++steps > 500) {
                s_partial[i] = true;
                break;
            }
            HAPPlatformClockAdvance(0);
            continue;
        }
        idle = 0;
        g_resp_len += n;
    }
    if (g_resp_len >= RESP_SIZE - 1) s_partial[i] = true;
    g_resp[g_resp_len] = 0;
    return alive(i);
}

/* Receives everything there is, response is in g_resp. */
bool conn_read(int i) {
    bool r = conn_read2(i);
    unframe(!s_partial[i]);
    return r;
}

static HAPIPSessionDescriptor* descriptor(int i) {
    for (size_t j = 0; j < s_storage.numSessions; j++) {
        HAPIPSessionDescriptor* d = (HAPIPSessionDescriptor*) &s_storage.sessions[j].descriptor;
        if (d->server && d->tcpStreamIsOpen && d->tcpStream == s_conns[i]) return d;
    }
    return NULL;
}

/* As if "Pair Verify" was successful. */
void conn_login(int i, int key) {
    HAPIPSessionDescriptor* d = alive(i) ? descriptor(i) : NULL;
    if (d == NULL || d->state != kHAPIPSessionState_Reading || d->inboundBuffer.position != 0) return;
    HAPSession* s = (HAPSession*) &d->securitySession._.hap;
    bool found = false;
    CHECK(!HAPPlatformKeyValueStoreGet(
            &s_kvs, kHAPKeyValueStoreDomain_Pairings, (HAPPlatformKeyValueStoreKey) key, NULL, 0, NULL, &found));
    if (!found || s->hap.active) return;
    s->hap.active = true;
    s->hap.pairingID = key;
}

static bool encrypted(int i) {
    HAPIPSessionDescriptor* d = descriptor(i);
    return d && HAPSessionIsSecured(&d->securitySession._.hap);
}

static void conn_write(int i, const uint8_t* p, size_t n) {
    int idle = 0;
    while (n > 0 && alive(i)) {
        size_t w = 0;
        HAPError err = HAPPlatformTCPStreamClientWrite(&s_tcp, s_conns[i], p, n, &w);
        p += w, n -= w;
        if (err || w == 0) {
            if (++idle > 3) break;
            HAPPlatformClockAdvance(0); /* Server reads in small pieces. */
        } else {
            idle = 0;
        }
    }
}

void conn_send(int i, const void* data, size_t n) {
    if (!alive(i)) return;
    if (!encrypted(i)) {
        conn_write(i, data, n);
        return;
    }
    const uint8_t* p = data;
    while (n > 0) {
        size_t m = n < 1024 ? n : 1024;
        uint8_t* f = calloc(1, m + 2 + 16);
        f[0] = (uint8_t) m, f[1] = (uint8_t)(m >> 8);
        memcpy(f + 2, p, m);
        conn_write(i, f, m + 2 + 16);
        free(f);
        p += m, n -= m;
    }
}

void conn_request(int i, const char* what, const char* type, const void* body, size_t n) {
    char* b = malloc(n + 512);
    int l = snprintf(b, 512, "%s HTTP/1.1\r\nHost: x\r\n", what);
    if (type) l += snprintf(b + l, 256, "Content-Type: %s\r\nContent-Length: %zu\r\n", type, n);
    l += snprintf(b + l, 8, "\r\n");
    if (n) memcpy(b + l, body, n);
    conn_send(i, b, (size_t) l + n);
    free(b);
}

void wait_ms(unsigned ms) {
    HAPPlatformClockAdvance(ms);
    HAPPlatformClockAdvance(0);
}

void fail_alloc(int in, int num) {
    s_fail_in = in, s_fail_num = num;
}
size_t max_alloc(void) {
    return s_max_alloc;
}
const HAPPlatformKeyValueStoreItem* find_pairing(void) {
    for (size_t i = 0; i < HAPArrayCount(s_kvs_items); i++) {
        if (s_kvs_items[i].active && s_kvs_items[i].domain == kHAPKeyValueStoreDomain_Pairings) return &s_kvs_items[i];
    }
    return NULL;
}
bool is_paired(void) {
    return find_pairing() != NULL;
}
void raise_event(int n) {
    HAPAccessoryServerRaiseEvent(&s_server, s_chars[(size_t) n % HAPArrayCount(s_chars)], &s_service, &s_light);
}

void server_stop(void) {
    s_fail_in = 0;
    HAPAccessoryServerStop(&s_server);
    for (int i = 0; i < NUM_CONNS; i++) {
        s_partial[i] = true; /* Server does not wait until everything is sent. */
        conn_read(i);
        conn_close(i);
    }
    for (int n = 0; HAPAccessoryServerGetState(&s_server) != kHAPAccessoryServerState_Idle; n++) {
        if (n > 1000) {
            fprintf(stderr, "Server does not stop\n");
            abort();
        }
        wait_ms(200);
    }
    HAPAccessoryServerRelease(&s_server);
    wait_ms(120000);
    free(s_storage.sessions);
    free(s_storage.scratchBuffer.bytes);
}

/* Steps */

static uint8_t get(const uint8_t** p, size_t* n) {
    if (*n == 0) return 0;
    (*n)--;
    return *(*p)++;
}

static void step(const uint8_t** p, size_t* n) {
    static const char* const uris[] = {
        "POST /pair-setup",      "POST /pair-verify", "POST /pairings",    "POST /identify", "GET /accessories",
        "PUT /characteristics",  "PUT /prepare",      "POST /secure-message", "GET /characteristics?id=2.49,2.56,2.57,2.58&meta=1&perms=1&type=1&ev=1",
        "POST /resource",        "GET /characteristics",
    };
    static const char* const types[] = { "application/pairing+tlv8", "application/hap+json", "application/octet-stream", NULL };
    uint8_t op = get(p, n);
    int c = (op >> 4) % NUM_CONNS;
    switch (op & 15) {
        case 0:
            conn_open(c);
            break;
        case 1:
            conn_close(c);
            break;
        case 2:
            conn_login(c, get(p, n) % 4);
            break;
        case 3:
            wait_ms(get(p, n));
            break;
        case 4:
            wait_ms(1000u * get(p, n));
            break;
        case 5:
            raise_event(get(p, n));
            break;
        case 6: {
            int a = get(p, n);
            fail_alloc(a & 31, a >> 5);
            break;
        }
        case 7:
        case 8:
        case 9: { /* As is */
            size_t l = get(p, n);
            l += (size_t)(get(p, n) & 7) << 8;
            if (l > *n) l = *n;
            uint8_t* b = malloc(l + 1);
            memcpy(b, *p, l);
            *p += l, *n -= l;
            if ((op & 15) == 9) {
                if (alive(c)) conn_write(c, b, l);
            } else {
                conn_send(c, b, l);
            }
            free(b);
            break;
        }
        case 10: /* GET with a URI */
        default: {
            int u = get(p, n), t = (u >> 4) & 3;
            u = (u & 15) % (int) HAPArrayCount(uris);
            size_t l = get(p, n);
            l += (size_t)(get(p, n) & 7) << 8;
            if (l > *n) l = *n;
            if ((op & 15) == 10) {
                char b[200];
                size_t m = l < 150 ? l : 150;
                snprintf(b, sizeof b, "GET /characteristics?%.*s", (int) m, (const char*) *p);
                conn_request(c, b, NULL, NULL, 0);
            } else {
                conn_request(c, uris[u], types[t], *p, types[t] ? l : 0);
            }
            *p += l, *n -= l;
            break;
        }
    }
    if (op < 0xc0) {
        conn_read(c);
        HAPPlatformClockAdvance(0);
    }
}

void run_steps(const uint8_t* p, size_t n) {
    server_start();
    uint8_t f = get(&p, &n);
    if (f & 1) add_pairing(0, true);
    if (f & 2) add_pairing(1, false);
    while (n > 0) step(&p, &n);
    /* What is not a secret of the server must not take all of the memory. */
    if (s_max_alloc > MAX_ALLOC) {
        fprintf(stderr, "Allocated %zu bytes\n", s_max_alloc);
        abort();
    }
    server_stop();
}

#ifdef FUZZ
int LLVMFuzzerTestOneInput(const uint8_t* p, size_t n) {
    run_steps(p, n);
    return 0;
}
#endif
