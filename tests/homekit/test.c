/* Fixed scenarios. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"

static int s_failed;
static void ck(const char* name, bool ok) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    fflush(stdout);
    if (!ok) s_failed = 1;
}

#define TLV8 "application/pairing+tlv8"
#define JSON "application/hap+json"

static size_t m3(uint8_t* b, uint8_t proof) {
    size_t n = 0;
    b[n++] = 6, b[n++] = 1, b[n++] = 3;
    b[n++] = 3, b[n++] = 255, memset(b + n, 0x22, 255), n += 255;
    b[n++] = 3, b[n++] = 129, memset(b + n, 0x22, 129), n += 129;
    b[n++] = 4, b[n++] = 64, memset(b + n, proof, 64);
    if (proof == 0x55) b[n + 21] = b[n + 22] = 0; /* Changed when the request is parsed. */
    n += 64;
    return n;
}

/* Pair Setup up to M4 on connection 0, `during` is called several times while the key is computed. */
static bool pair_setup(uint8_t proof, void (*during)(void)) {
    uint8_t b[600];
    conn_open(0);
    conn_request(0, "POST /pair-setup", TLV8, "\x06\x01\x01\x00\x01\x00", 6);
    conn_read(0);
    conn_request(0, "POST /pair-setup", TLV8, b, m3(b, proof));
    for (int i = 0; i < 20; i++) {
        conn_read(0);
        if (g_resp_len > 0) break;
        if (during) during();
        wait_ms(150);
    }
    const char* r = strstr(g_resp, "\r\n\r\n");
    /* State 4 and proof of the accessory, no error. */
    return r != NULL && g_resp_len > 64 && memmem(r, g_resp_len - (size_t)(r - g_resp), "\x07\x01", 2) == NULL;
}

/* Another client that has not logged in either. */
static void other_client(void) {
    uint8_t b[800];
    memset(b, 0x55, sizeof b);
    conn_open(1);
    conn_request(1, "POST /pair-verify", TLV8, b, sizeof b);
    conn_read(1);
}

static size_t s_got;
static void big_request(int c, size_t n) {
    char b[512];
    memset(b, 'x', sizeof b);
    conn_open(c);
    conn_send(c, "POST /pair-setup HTTP/1.1\r\nContent-Length: 100000000\r\n\r\n", 56);
    for (s_got = 0; s_got < n; s_got += sizeof b) {
        conn_send(c, b, sizeof b);
        if (!conn_read(c)) break;
    }
}

int main(int argc, char** argv) {
    if (argc > 1) { /* Files with input for the fuzzer. */
        static uint8_t b[1 << 20];
        for (int i = 1; i < argc; i++) {
            FILE* f = fopen(argv[i], "rb");
            size_t n = f ? fread(b, 1, sizeof b, f) : 0;
            if (f) fclose(f);
            uint8_t* p = malloc(n + 1);
            memcpy(p, b, n);
            run_steps(p, n);
            free(p);
        }
        printf("%d inputs\n", argc - 1);
        return 0;
    }
    server_start();
    ck("pairing with the right code", pair_setup(0x11, NULL));
    server_stop();
    server_start();
    ck("pairing with a wrong code is rejected", !pair_setup(0x55, NULL));
    server_stop();
    server_start();
    ck("pairing with the right code while another client is active", pair_setup(0x11, other_client));
    server_stop();
    server_start();
    ck("pairing without the code by means of a second connection is rejected", !pair_setup(0x55, other_client));
    server_stop();

    server_start();
    big_request(0, 1000000);
    printf("  %zu bytes accepted, buffer %zu\n", s_got, max_alloc());
    ck("endless request without login is stopped", max_alloc() <= 4096);
    server_stop();

    server_start();
    conn_open(0);
    const char* two = "GET /accessories HTTP/1.1\r\n\r\nGET /nothing HTTP/1.1\r\n\r\nPOST /identify HTTP/1.1\r\n\r\n";
    conn_send(0, two, strlen(two));
    conn_read(0);

    ck("several requests at once",
       strncmp(g_resp, "HTTP/1.1 470", 12) == 0 && strstr(g_resp + 12, "HTTP/1.1 470") && strstr(g_resp, "204 No Content"));
    server_stop();

    /* Header that continues on the next line, name of it was a null pointer. */
    server_start();
    conn_open(0);
    const char* folded = "GET /accessories HTTP/1.1\r\nContent-Length: 0\r\n 0\r\n\r\n";
    conn_send(0, folded, strlen(folded));
    conn_read(0);
    ck("folded header is rejected", g_resp_len == 0);
    server_stop();

    /* Big but legitimate. */
    server_start();
    add_pairing(0, true);
    conn_open(0);
    conn_login(0, 0);
    conn_request(0, "GET /accessories", NULL, NULL, 0);
    conn_read(0);
    ck("list of accessories", strstr(g_resp, "\"accessories\"") != NULL);
    char* b = malloc(9000);
    int n = sprintf(b, "{\"characteristics\":[{\"aid\":2,\"iid\":57,\"value\":\"%0*d\"}]}", 7000, 0);
    conn_request(0, "PUT /characteristics", JSON, b, (size_t) n);
    conn_read(0);

    ck("write request of 7 KB", strncmp(g_resp, "HTTP/1.1 ", 9) == 0);
    n = sprintf(b, "{\"characteristics\":[{\"aid\":2,\"iid\":49,\"ev\":true},{\"aid\":2,\"iid\":54,\"value\":7}]}");
    conn_request(0, "PUT /characteristics", JSON, b, (size_t) n);
    conn_read(0);
    ck("write", strncmp(g_resp, "HTTP/1.1 204", 12) == 0);
    wait_ms(2000);
    raise_event(0);
    wait_ms(2000);
    conn_read(0);
    ck("event", strncmp(g_resp, "EVENT/1.0 200", 13) == 0);
    free(b);
    server_stop();

    /* Each allocation fails once, and all from there on. */
    for (int num = 1; num <= 7; num += 6) {
        for (int i = 1; i < 60; i++) {
            server_start();
            add_pairing(0, true);
            conn_open(0);
            conn_login(0, 0);
            fail_alloc(i, num);
            conn_request(0, "GET /accessories", NULL, NULL, 0);
            conn_read(0);
            conn_request(0, "GET /characteristics?id=2.49,2.56,2.57,2.58&meta=1&type=1&ev=1&perms=1", NULL, NULL, 0);
            conn_read(0);
            const char* w = "{\"characteristics\":[{\"aid\":2,\"iid\":49,\"ev\":true,\"value\":1,\"r\":true},{\"aid\":2,\"iid\":54,\"value\":700}]}";
            conn_request(0, "PUT /characteristics", JSON, w, strlen(w));
            conn_read(0);
            wait_ms(2000);
            raise_event(0);
            wait_ms(2000);
            conn_read(0);
            server_stop();
        }
    }
    ck("out of memory", true);
    return s_failed;
}
