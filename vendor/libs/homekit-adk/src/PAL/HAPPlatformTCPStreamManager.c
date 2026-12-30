/* vim: tabstop=4 expandtab shiftwidth=4
 *
 * Copyright (c) 2019 Deomid "rojer" Ryabkov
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

#include "HAPPlatformTCPStreamManager.h"
#include "HAPPlatformTCPStreamManager+Init.h"

#include "mgos.h"
#include "mgos_mongoose.h"

#include "mgos_http_util.h"
#include "mgos_mongoose_internal.h"

#define HAP_F_CONN_PENDING  (1 << 0)
#define HAP_F_CONN_ACCEPTED (1 << 1)
#define HAP_F_READ_PENDING  (1 << 2)
#define HAP_F_WRITE_PENDING (1 << 3)

// Per-connection state, stored in the mg_connection itself.
struct conn_data {
    HAPPlatformTCPStreamManagerRef tm;
    HAPPlatformTCPStream* ts;
    uint8_t flags;
};
_Static_assert(sizeof(struct conn_data) <= MG_DATA_SIZE, "MG_DATA_SIZE is too small");

static struct conn_data* CD(struct mg_connection* nc) {
    return (struct conn_data*) nc->data;
}

#define HAP_EVICT_MIN_IDLE_SECONDS 3
// Stagger inbound connections, 1 every 2 seconds.
#define HAP_ACCEPT_MIN_INTERVAL_MICROS 1500000

HAPNetworkPort HAPPlatformTCPStreamManagerGetListenerPort(HAPPlatformTCPStreamManagerRef tcpStreamManager) {
    return tcpStreamManager->actualPort;
}

bool HAPPlatformTCPStreamManagerIsListenerOpen(HAPPlatformTCPStreamManagerRef tcpStreamManager) {
    return (tcpStreamManager->listener != NULL);
}

static struct mg_connection* HAPMGListenerGetNextPendingConnection(HAPPlatformTCPStreamManagerRef tm) {
    if (tm->listener == NULL)
        return NULL; // Stopping.
    struct mg_connection* result = NULL;
    // New connections are added at the head, find the oldest one.
    for (struct mg_connection* nc = tm->listener->mgr->conns; nc != NULL; nc = nc->next) {
        if (nc->is_listening || CD(nc)->tm != tm || nc->is_closing || nc->is_draining) {
            continue;
        }
        if ((CD(nc)->flags & HAP_F_CONN_PENDING) != 0) {
            result = nc;
        }
    }
    return result;
}

static char* HAPMGConnAddr(const struct mg_connection* nc, char addr[32]) {
    return mgos_mongoose_addr_to_str(&nc->rem, true, addr, 32);
}

static void HAPMGListenerEvictOldestConnection(HAPPlatformTCPStreamManagerRef tm) {
    HAPPlatformTCPStream* tsOldest = NULL;
    for (struct mg_connection* nc = tm->listener->mgr->conns; nc != NULL; nc = nc->next) {
        if (nc->is_listening || CD(nc)->tm != tm) {
            continue;
        }
        if (!(CD(nc)->flags & HAP_F_CONN_ACCEPTED)) {
            continue;
        }
        if (nc->is_draining) {
            // Already closing.
            return;
        }
        HAPPlatformTCPStream* ts = CD(nc)->ts;
        if (ts == NULL) {
            LOG(LL_ERROR, ("%p NULL ts", nc));
            continue;
        }
        if (tsOldest == NULL || ts->lastRead < tsOldest->lastRead) {
            tsOldest = ts;
        }
    }
    if (tsOldest == NULL) {
        return;
    }
    // Wait until connection is inactive for a while.
    if (mgos_uptime_micros() - tsOldest->lastRead < HAP_EVICT_MIN_IDLE_SECONDS * 1000000) {
        return;
    }
    char addr[32];
    LOG(LL_WARN, ("%p %s ts %p Evicting HAP connection", tsOldest->nc, HAPMGConnAddr(tsOldest->nc, addr), tsOldest));
    tsOldest->nc->is_draining = 1;
}

static void HAPMGListenerConnectionClosed(HAPPlatformTCPStreamManagerRef tm, struct mg_connection* nc, int i) {
    char addr[32];
    if ((CD(nc)->flags & HAP_F_CONN_PENDING) != 0 && tm->numPendingTCPStreams > 0) {
        tm->numPendingTCPStreams--;
    }
    LOG(LL_INFO,
        ("%p %s HAP connection closed, ns %u/%u/%u i %d",
         nc,
         HAPMGConnAddr(nc, addr),
         (unsigned) tm->numPendingTCPStreams,
         (unsigned) tm->numActiveTCPStreams,
         (unsigned) tm->maxNumTCPStreams,
         i));
}

// Limit the amount of data we buffer: stop reading until HAP consumes what we already have.
static void HAPMGLimitRecv(struct mg_connection* nc) {
    nc->is_full = (nc->recv.len >= kHAPIPAccessoryServerMaxIOSize);
}

static void HAPMGListenerHandler(struct mg_connection* nc, int ev, void* ev_data) {
    char addr[32];
    HAPPlatformTCPStreamManagerRef tm = (HAPPlatformTCPStreamManagerRef) nc->fn_data;
    switch (ev) {
        case MG_EV_ACCEPT: {
            LOG(LL_INFO,
                ("%p %s Incoming HAP connection, ns %u/%u/%u",
                 nc,
                 HAPMGConnAddr(nc, addr),
                 (unsigned) tm->numPendingTCPStreams,
                 (unsigned) tm->numActiveTCPStreams,
                 (unsigned) tm->maxNumTCPStreams));
            CD(nc)->tm = tm;
            if (tm->numPendingTCPStreams > 0 &&
                tm->numPendingTCPStreams >= tm->maxNumTCPStreams - tm->numActiveTCPStreams) {
                LOG(LL_ERROR, ("%p %s Too many pending connections, dropping", nc, addr));
                static const char body[] = "{\"status\":-70407}";
                mgos_http_send_head(nc, 503, "Content-Type: application/hap+json\r\n", sizeof(body) - 1);
                mg_send(nc, body, sizeof(body) - 1);
                nc->is_draining = 1;
                break;
            }
            CD(nc)->flags |= HAP_F_CONN_PENDING;
            tm->numPendingTCPStreams++;
        }
            // fallthrough
        case MG_EV_POLL: {
            if (tm->listener == NULL) {
                // Stopped before this connection was accepted.
                nc->is_closing = 1;
                break;
            }
            if (tm->numPendingTCPStreams == 0) {
                break;
            }
            if (tm->numActiveTCPStreams < tm->maxNumTCPStreams) {
                int64_t now = mgos_uptime_micros();
                // Give session GC a chance to run to release session.
                if (now - tm->lastCloseTS > 50000 &&
                    (tm->lastAcceptTS == 0 || now - tm->lastAcceptTS > HAP_ACCEPT_MIN_INTERVAL_MICROS)) {
                    tm->listenerCallback(tm, tm->listenerCallbackContext);
                }
            } else {
                HAPMGListenerEvictOldestConnection(tm);
            }
            break;
        }
        case MG_EV_READ: {
            HAPMGLimitRecv(nc);
            break;
        }
        case MG_EV_CLOSE: {
            if (nc->is_listening) {
                if (tm->listener == nc) {
                    tm->listener = NULL;
                }
            } else {
                HAPMGListenerConnectionClosed(tm, nc, 1);
            }
            break;
        }
    }
    (void) ev_data;
}

void HAPPlatformTCPStreamManagerOpenListener(
        HAPPlatformTCPStreamManagerRef tcpStreamManager,
        HAPPlatformTCPStreamListenerCallback callback,
        void* _Nullable context) {
    char buf[32];
    HAPNetworkPort port = tcpStreamManager->port;
    if (port == kHAPNetworkPort_Any) {
        static HAPNetworkPort anyPort = 9000; // Kinda hacky, but hey...
        port = anyPort++;
    }
    snprintf(buf, sizeof(buf), "tcp://0.0.0.0:%u", port);
    tcpStreamManager->listenerCallback = callback;
    tcpStreamManager->listenerCallbackContext = context;
    tcpStreamManager->listener = mg_listen(mgos_get_mgr(), buf, HAPMGListenerHandler, tcpStreamManager);
    if (tcpStreamManager->listener == NULL) {
        LOG(LL_ERROR, ("Failed to create listener on %s!", buf));
        return;
    }
    LOG(LL_INFO, ("Listening on %d", port));
    tcpStreamManager->actualPort = port;
}

void HAPPlatformTCPStreamManagerCloseListener(HAPPlatformTCPStreamManagerRef tcpStreamManager) {
    if (tcpStreamManager->listener == NULL)
        return;
    tcpStreamManager->listener->is_closing = 1;
    tcpStreamManager->listener = NULL;
}

static void HAPMGConnHandler(struct mg_connection* nc, int ev, void* ev_data HAP_UNUSED) {
    HAPPlatformTCPStreamManagerRef tm = CD(nc)->tm;
    HAPPlatformTCPStream* ts = CD(nc)->ts;
    HAPPlatformTCPStreamEvent hapEvent = { 0 };
    if (ev == MG_EV_CLOSE) {
        HAPMGListenerConnectionClosed(tm, nc, 2);
    }
    if (ts == NULL) {
        // Stream has been closed, pending output is being sent. Discard input.
        nc->recv.len = 0;
        nc->is_full = 0;
        return;
    }
    switch (ev) {
        case MG_EV_READ:
            HAPMGLimitRecv(nc);
            // fallthrough
        case MG_EV_POLL:
            // fallthrough
        case MG_EV_WRITE:
            if (ts->interests.hasSpaceAvailable && nc->send.len == 0 && !(CD(nc)->flags & HAP_F_WRITE_PENDING)) {
                hapEvent.hasSpaceAvailable = true;
            }
            if (ts->interests.hasBytesAvailable && nc->recv.len > 0 && !(CD(nc)->flags & HAP_F_READ_PENDING)) {
                hapEvent.hasBytesAvailable = true;
            }
            break;
        case MG_EV_CLOSE: {
            ts->nc = NULL;
            if (ts->interests.hasBytesAvailable) {
                // Deliver EOF via read.
                hapEvent.hasBytesAvailable = true;
            } else if (ts->interests.hasSpaceAvailable) {
                // Deliver EOF via write.
                hapEvent.hasSpaceAvailable = true;
            } else {
                LOG(LL_ERROR, ("%p %p orphaned!", nc, ts));
            }
            break;
        }
    }
    if (ts->callback && (hapEvent.hasBytesAvailable || hapEvent.hasSpaceAvailable)) {
        // Only one of hasSpaceAvailable / hasBytesAvailable must be set.
        // If we have both, prefer draining output.
        if (hapEvent.hasBytesAvailable && hapEvent.hasSpaceAvailable) {
            hapEvent.hasBytesAvailable = false;
        }
        if (hapEvent.hasBytesAvailable) {
            CD(nc)->flags |= HAP_F_READ_PENDING;
        }
        if (hapEvent.hasSpaceAvailable) {
            CD(nc)->flags |= HAP_F_WRITE_PENDING;
        }
        ts->callback(ts->tm, (HAPPlatformTCPStreamRef) ts, hapEvent, ts->context);
    }
}

HAPError HAPPlatformTCPStreamManagerAcceptTCPStream(
        HAPPlatformTCPStreamManagerRef tm,
        HAPPlatformTCPStreamRef* tcpStream) {
    struct mg_connection* nc = HAPMGListenerGetNextPendingConnection(tm);
    if (nc == NULL) {
        return kHAPError_Unknown;
    }
    char addr[32];
    HAPPlatformTCPStream* ts = (HAPPlatformTCPStream*) calloc(1, sizeof(*ts));
    if (ts == NULL) {
        return kHAPError_OutOfResources;
    }
    ts->nc = nc;
    ts->tm = tm;
    CD(nc)->flags &= ~HAP_F_CONN_PENDING;
    CD(nc)->flags |= HAP_F_CONN_ACCEPTED;
    tm->numPendingTCPStreams--;
    tm->numActiveTCPStreams++;
    nc->fn = HAPMGConnHandler;
    CD(nc)->ts = ts;
    *tcpStream = (HAPPlatformTCPStreamRef) ts;
    LOG(LL_INFO,
        ("%p %s Accepted HAP connection, ns %u/%u/%u ts %p",
         nc,
         HAPMGConnAddr(nc, addr),
         (unsigned) tm->numPendingTCPStreams,
         (unsigned) tm->numActiveTCPStreams,
         (unsigned) tm->maxNumTCPStreams,
         ts));
    int64_t now = mgos_uptime_micros();
    tm->lastAcceptTS = now;
    ts->lastRead = now;
    return kHAPError_None;
}

void HAPPlatformTCPStreamCloseOutput(
        HAPPlatformTCPStreamManagerRef tcpStreamManager HAP_UNUSED,
        HAPPlatformTCPStreamRef tcpStream HAP_UNUSED) {
    // Mongoose doesn't have the concept of half-closed connections.
}

static void HAPMGListenerKick(void* arg HAP_UNUSED) {
    mongoose_schedule_poll(false /* from_isr */);
}

void HAPPlatformTCPStreamClose(HAPPlatformTCPStreamManagerRef tm, HAPPlatformTCPStreamRef tcpStream) {
    HAPPlatformTCPStream* ts = (HAPPlatformTCPStream*) tcpStream;
    tm->numActiveTCPStreams--;
    tm->lastCloseTS = mgos_uptime_micros();
    if (tm->listener != NULL) {
        // Accept the next pending connection, if any.
        mgos_set_timer(60, 0, HAPMGListenerKick, NULL);
    }
    LOG(LL_INFO,
        ("HAPPlatformTCPStreamClose ts %p nc %p %u/%u/%u",
         ts,
         (ts ? ts->nc : NULL),
         (unsigned) tm->numPendingTCPStreams,
         (unsigned) tm->numActiveTCPStreams,
         (unsigned) tm->maxNumTCPStreams));
    if (ts == NULL) {
        return;
    }
    if (ts->nc != NULL) {
        ts->nc->is_draining = 1;
        CD(ts->nc)->ts = NULL;
        ts->nc = NULL;
    }
    free(ts);
}

static void HAPPlatformTCPStreamDeliverEOF(void* arg) {
    HAPPlatformTCPStream* ts = (HAPPlatformTCPStream*) arg;
    HAPPlatformTCPStreamEvent hapEvent = { 0 };
    if (ts->callback == NULL || !(ts->interests.hasBytesAvailable || ts->interests.hasSpaceAvailable)) {
        LOG(LL_ERROR, ("ts %p orphaned for good", ts));
        return;
    }
    LOG(LL_ERROR, ("ts %p closing orphaned stream", ts));
    if (ts->interests.hasBytesAvailable) {
        hapEvent.hasBytesAvailable = true;
    } else if (ts->interests.hasSpaceAvailable) {
        hapEvent.hasSpaceAvailable = true;
    }
    ts->callback((HAPPlatformTCPStreamManagerRef) ts->tm, (HAPPlatformTCPStreamRef) ts, hapEvent, ts->context);
}

void HAPPlatformTCPStreamUpdateInterests(
        HAPPlatformTCPStreamManagerRef tcpStreamManager HAP_UNUSED,
        HAPPlatformTCPStreamRef tcpStream,
        HAPPlatformTCPStreamEvent interests,
        HAPPlatformTCPStreamEventCallback _Nullable callback,
        void* _Nullable context) {
    HAPPlatformTCPStream* ts = (HAPPlatformTCPStream*) tcpStream;
    if (ts == NULL) {
        return;
    }
    ts->interests = interests;
    ts->callback = callback;
    ts->context = context;
    if (interests.hasSpaceAvailable || interests.hasBytesAvailable) {
        mongoose_schedule_poll(false /* from_isr */);
    }
    if (ts->nc == NULL) {
        // This is an orphaned session, create an artificial EOF event.
        mgos_invoke_cb(HAPPlatformTCPStreamDeliverEOF, ts, false /* from_isr */);
    }
}

HAPError HAPPlatformTCPStreamRead(
        HAPPlatformTCPStreamManagerRef tcpStreamManager HAP_UNUSED,
        HAPPlatformTCPStreamRef tcpStream,
        void* bytes,
        size_t maxBytes,
        size_t* numBytes) {
    HAPPlatformTCPStream* ts = (HAPPlatformTCPStream*) tcpStream;
    if (ts == NULL) {
        return kHAPError_Unknown;
    }
    struct mg_connection* nc = ts->nc;
    if (nc == NULL) { // EOF
        *numBytes = 0;
        return kHAPError_None;
    }
    CD(nc)->flags &= ~HAP_F_READ_PENDING;
    if (nc->recv.len == 0) {
        *numBytes = 0;
        return kHAPError_Busy;
    }
    *numBytes = MIN(maxBytes, nc->recv.len);
    memcpy(bytes, nc->recv.buf, *numBytes);
    mg_iobuf_del(&nc->recv, 0, *numBytes);
    HAPMGLimitRecv(nc);
    ts->lastRead = mgos_uptime_micros();
    // Actively push data.
    if (nc->recv.len > 0) {
        mongoose_schedule_poll(false /* from_isr */);
    }
    return kHAPError_None;
}

HAPError HAPPlatformTCPStreamWrite(
        HAPPlatformTCPStreamManagerRef tcpStreamManager HAP_UNUSED,
        HAPPlatformTCPStreamRef tcpStream,
        const void* bytes,
        size_t maxBytes,
        size_t* numBytes) {
    HAPPlatformTCPStream* ts = (HAPPlatformTCPStream*) tcpStream;
    if (ts == NULL || ts->nc == NULL) {
        return kHAPError_Unknown;
    }
    struct mg_connection* nc = ts->nc;
    CD(nc)->flags &= ~HAP_F_WRITE_PENDING;
    if (nc->send.len >= 1024) {
        *numBytes = 0;
        return kHAPError_Busy;
    }
    *numBytes = MIN(maxBytes, (1024 - nc->send.len));
    if (!mg_send(nc, bytes, *numBytes)) {
        *numBytes = 0;
        return kHAPError_OutOfResources;
    }
    mongoose_schedule_poll(false /* from_isr */);
    return kHAPError_None;
}

void HAPPlatformTCPStreamManagerCreate(
        HAPPlatformTCPStreamManagerRef tcpStreamManager,
        const HAPPlatformTCPStreamManagerOptions* options) {
    memset(tcpStreamManager, 0, sizeof(*tcpStreamManager));
    tcpStreamManager->maxNumTCPStreams = options->maxConcurrentTCPStreams;
    tcpStreamManager->port = options->port;
}

void HAPPlatformTCPStreamManagerRelease(HAPPlatformTCPStreamManagerRef tcpStreamManager) {
    (void) tcpStreamManager;
}

HAPError HAPPlatformTCPStreamManagerGetStats(
        HAPPlatformTCPStreamManagerRef tcpStreamManager,
        HAPPlatformTCPStreamManagerStats* stats) {
    stats->maxNumTCPStreams = tcpStreamManager->maxNumTCPStreams;
    stats->numPendingTCPStreams = tcpStreamManager->numPendingTCPStreams;
    stats->numActiveTCPStreams = tcpStreamManager->numActiveTCPStreams;
    return kHAPError_None;
}

bool HAPPlatformTCPStreamManagerGetConnectionInfo(
        HAPPlatformTCPStreamManagerRef tm,
        struct mg_connection* nc,
        const HAPPlatformTCPStream* _Nullable* _Nonnull stream) {
    if (nc->is_listening || (nc->fn != HAPMGListenerHandler && nc->fn != HAPMGConnHandler) || CD(nc)->tm != tm) {
        return false;
    }
    *stream = CD(nc)->ts;
    return true;
}
