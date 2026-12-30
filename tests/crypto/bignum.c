/*
 * Tests and measures the most expensive part of HomeKit pairing with code for
 * the ESP8266, in the emulator of its CPU. See run.sh.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "mbedtls/bignum.h"

static long syscall3(long nr, long a, long b, long c) {
  register long r2 asm("a2") = nr, r6 asm("a6") = a, r3 asm("a3") = b,
                                   r4 asm("a4") = c;
  asm volatile("syscall" : "+a"(r2) : "a"(r6), "a"(r3), "a"(r4) : "memory");
  return r2;
}

static void out(const char *s) {
  syscall3(13 /* write */, 1, (long) s, strlen(s));
}

/* Simple allocator, everything is freed after each operation. */
static char s_heap[60000] __attribute__((aligned(8)));
static size_t s_used, s_num, s_peak;
void *calloc(size_t n, size_t s) {
  void *p = s_heap + s_used;
  s_used += (n * s + 7) & ~7;
  if (s_used > sizeof(s_heap)) return NULL;
  if (s_used > s_peak) s_peak = s_used;
  s_num++;
  return memset(p, 0, n * s);
}
void free(void *p) {
  if (p != NULL && --s_num == 0) s_used = 0;
}

/* On the device these are in ROM. */
void *memset(void *d, int c, size_t n) {
  for (volatile char *p = d; n--;) *p++ = c;
  return d;
}
void *memcpy(void *d, const void *s, size_t n) {
  volatile char *p = d;
  for (const char *q = s; n--;) *p++ = *q++;
  return d;
}
void *memmove(void *d, const void *s, size_t n) {
  if (d <= s) return memcpy(d, s, n);
  while (n--) ((volatile char *) d)[n] = ((const char *) s)[n];
  return d;
}
size_t strlen(const char *s) {
  size_t n = 0;
  while (((volatile const char *) s)[n]) n++;
  return n;
}
static uint32_t div(uint32_t a, uint32_t b, uint32_t *rem) {
  uint32_t q = 0, r = 0;
  for (int i = 31; i >= 0; i--) {
    const uint32_t top = r >> 31;
    r = r << 1 | (a >> i & 1);
    if (top || r >= b) r -= b, q |= 1U << i;
  }
  *rem = r;
  return q;
}
uint32_t __udivsi3(uint32_t a, uint32_t b) {
  return div(a, b, &a);
}
uint32_t __umodsi3(uint32_t a, uint32_t b) {
  div(a, b, &a);
  return a;
}

static int rnd(void *ctx, unsigned char *buf, size_t len) {
  static uint32_t s = 12345;
  while (len--) {
    s = s * 1103515245 + 12345;
    /* Edge cases for carry are more likely this way. */
    *buf++ = ((s >> 8 & 7) == 0 ? 0xff : s >> 16);
  }
  return 0;
}

static void print(const char *name, const mbedtls_mpi *m) {
  static unsigned char b[384];
  static char h[769];
  mbedtls_mpi_write_binary(m, b, sizeof(b));
  for (size_t i = 0; i < sizeof(b); i++) {
    h[i * 2] = "0123456789abcdef"[b[i] >> 4];
    h[i * 2 + 1] = "0123456789abcdef"[b[i] & 15];
  }
  out(name);
  out(" ");
  out(h);
  out("\n");
}

void __attribute__((noreturn)) test_main(void) {
  for (int i = 0; i < 6; i++) {
    mbedtls_mpi n, a, e, x;
    const int ebits = (i % 2 ? 512 : 256);
    mbedtls_mpi_init(&n);
    mbedtls_mpi_init(&a);
    mbedtls_mpi_init(&e);
    mbedtls_mpi_init(&x);
    mbedtls_mpi_fill_random(&n, 384, rnd, NULL);
    mbedtls_mpi_set_bit(&n, 0, 1);
    mbedtls_mpi_set_bit(&n, 3071, 1);
    mbedtls_mpi_fill_random(&a, 384, rnd, NULL);
    mbedtls_mpi_fill_random(&e, ebits / 8, rnd, NULL);
    if (mbedtls_mpi_exp_mod(&x, &a, &e, &n, NULL) != 0) out("error\n");
    print("n", &n);
    print("a", &a);
    print("e", &e);
    print("x", &x);
    mbedtls_mpi_free(&n);
    mbedtls_mpi_free(&a);
    mbedtls_mpi_free(&e);
    mbedtls_mpi_free(&x);
  }
  out("done\n");
  syscall3(118 /* exit */, 0, 0, 0);
  while (1) {
  }
}

asm(".global _start\n.align 4\n_start: call0 test_main\n");
