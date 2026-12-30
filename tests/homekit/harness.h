#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RESP_SIZE 65536
#define MAX_ALLOC 20000

extern char g_resp[RESP_SIZE];
extern size_t g_resp_len;

void server_start(void);
void server_stop(void);
void add_pairing(int key, bool admin);
bool is_paired(void);
void conn_open(int i);
void conn_close(int i);
void conn_login(int i, int key);
void conn_send(int i, const void* data, size_t n);
void conn_request(int i, const char* what, const char* type, const void* body, size_t n);
bool conn_read(int i);
void wait_ms(unsigned ms);
void raise_event(int n);
void fail_alloc(int in, int num);
size_t max_alloc(void);
void run_steps(const uint8_t* p, size_t n);
