/*
 * Tests hash functions of the ESP8266 that use code in ROM, with the real ROM,
 * in the emulator of its CPU. Results are compared by run.sh.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "mbedtls/sha1.h"
#include "mongoose7/mongoose.h"

static long syscall3(long nr, long a, long b, long c) {
  register long r2 asm("a2") = nr, r6 asm("a6") = a, r3 asm("a3") = b,
                                   r4 asm("a4") = c;
  asm volatile("syscall" : "+a"(r2) : "a"(r6), "a"(r3), "a"(r4) : "memory");
  return r2;
}

static void out(const char *s) {
  syscall3(13 /* write */, 1, (long) s, strlen(s));
}

static void result(const char *name, const uint8_t *d, size_t len) {
  char s[80], *p = s;
  for (size_t i = 0; i < len; i++) {
    *p++ = "0123456789abcdef"[d[i] >> 4];
    *p++ = "0123456789abcdef"[d[i] & 15];
  }
  *p++ = '\n';
  *p = '\0';
  out(name);
  out(" ");
  out(s);
}

/* ROM has constants in RAM that it puts there at boot, these are for SHA-1. */
static void init_rom_data(void) {
  register long r2 asm("a2") = 80 /* mmap2 */;
  register long addr asm("a6") = 0x3fffd000, len asm("a3") = 0x1000;
  register long prot asm("a4") = 3 /* read, write */;
  register long flags asm("a5") = 0x812 /* private, fixed, anonymous */;
  register long fd asm("a8") = -1, off asm("a9") = 0;
  asm volatile("syscall"
               : "+a"(r2)
               : "a"(addr), "a"(len), "a"(prot), "a"(flags), "a"(fd), "a"(off)
               : "memory");
  *(volatile uint8_t *) 0x3fffda20 = 0x80;
  *(volatile uint8_t *) 0x3fffd644 = 0;
}

static uint8_t s_data[1100];

static uint8_t pattern(size_t i) {
  return i * 7 + (i >> 8) * 13 + 5;
}

static void check(int ok, const char *what) {
  if (!ok) {
    out("FAIL ");
    out(what);
    out("\n");
  }
}

static int is_zero(const void *p, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if (((const volatile uint8_t *) p)[i] != 0) return 0;
  }
  return 1;
}

/* Hash of some data, unaligned and given in pieces. */
static void test(size_t len, size_t off, size_t piece) {
  union {
    mg_md5_ctx md5;
    mg_sha1_ctx sha1;
    mg_sha256_ctx sha256;
    mbedtls_sha1_context mbed;
  } c;
  uint8_t d[32];
  const uint8_t *p = s_data + off;
#define PIECES(f) \
  for (size_t i = 0; i < len; i += piece) f(p + i, MIN(piece, len - i))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

  mg_md5_init(&c.md5);
#define F(p, n) mg_md5_update(&c.md5, p, n)
  PIECES(F);
#undef F
  mg_md5_final(&c.md5, d);
  check(is_zero(&c.md5, sizeof(c.md5)), "MD5 is cleared");
  result("md5", d, 16);

  mg_sha1_init(&c.sha1);
#define F(p, n) mg_sha1_update(&c.sha1, p, n)
  PIECES(F);
#undef F
  mg_sha1_final(d, &c.sha1);
  result("sha1", d, 20);

  mbedtls_sha1_init(&c.mbed);
  check(mbedtls_sha1_starts(&c.mbed) == 0, "start");
#define F(p, n) check(mbedtls_sha1_update(&c.mbed, p, n) == 0, "update")
  PIECES(F);
#undef F
  mbedtls_sha1_context copy;
  mbedtls_sha1_clone(&copy, &c.mbed);
  check(mbedtls_sha1_finish(&c.mbed, d) == 0, "finish");
  mbedtls_sha1_free(&c.mbed);
  check(is_zero(&c.mbed, sizeof(c.mbed)), "SHA-1 is cleared");
  result("sha1", d, 20);
  mbedtls_sha1_finish(&copy, d);
  result("sha1", d, 20);

  mg_sha256_init(&c.sha256);
#define F(p, n) mg_sha256_update(&c.sha256, p, n)
  PIECES(F);
#undef F
  mg_sha256_final(d, &c.sha256);
  result("sha256", d, 32);
}

void __attribute__((noreturn)) test_main(void) {
  init_rom_data();
  for (size_t i = 0; i < sizeof(s_data); i++) s_data[i] = pattern(i);
  for (size_t len = 0, piece = 1; len <= 260; len++) {
    test(len, len % 4, piece);
    piece = (piece + 5) & 127 ?: 1;
  }
  for (size_t off = 0; off < 4; off++) test(1024, off, 1024);
  for (size_t i = 0; i < sizeof(s_data); i++) {
    check(s_data[i] == pattern(i), "data has not changed");
  }
  out("done\n");
  syscall3(118 /* exit */, 0, 0, 0);
  while (1) {
  }
}

asm(".global _start\n.align 4\n_start: call0 test_main\n");
