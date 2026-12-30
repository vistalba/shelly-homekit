/*
 * Stand-in for cryptography: fast, predictable and always successful, so that
 * random data gets to the code behind it.
 * Data is not encrypted, authentication tags are not checked.
 */
#include <stdlib.h>
#include <string.h>

#include "HAPPlatform.h"
#include "HAPCrypto.h"

/* Touch all of the input to find reads past its end. */
static uint8_t sum(const void* p, size_t n) {
    uint8_t s = 0;
    for (size_t i = 0; i < n; i++) s = (uint8_t)(s * 31 + ((const uint8_t*) p)[i]);
    return s;
}
static void out(void* r, size_t n, uint8_t v) {
    memset(r, v, n);
}

void HAP_ed25519_public_key(uint8_t pk[32], const uint8_t sk[32]) {
    out(pk, 32, sum(sk, 32));
}
void HAP_ed25519_sign(uint8_t sig[64], const uint8_t* m, size_t n, const uint8_t sk[32], const uint8_t pk[32]) {
    out(sig, 64, sum(m, n) ^ sum(sk, 32) ^ sum(pk, 32));
}
int HAP_ed25519_verify(const uint8_t sig[64], const uint8_t* m, size_t n, const uint8_t pk[32]) {
    sum(m, n), sum(sig, 64), sum(pk, 32);
    return sig[0] == 0xff ? -1 : 0;
}
void HAP_X25519_scalarmult_base(uint8_t r[32], const uint8_t n[32]) {
    out(r, 32, sum(n, 32));
}
void HAP_X25519_scalarmult(uint8_t r[32], const uint8_t n[32], const uint8_t p[32]) {
    out(r, 32, sum(n, 32) ^ sum(p, 32));
}

typedef const uint8_t cu8;
void HAP_chacha20_poly1305_init(HAP_chacha20_poly1305_ctx* c, cu8* n, size_t nn, cu8 k[32]) {
    memset(c, 0, sizeof *c), sum(n, nn), sum(k, 32);
}
void HAP_chacha20_poly1305_update_enc(HAP_chacha20_poly1305_ctx* x, uint8_t* c, cu8* m, size_t l, cu8* n, size_t nn, cu8 k[32]) {
    (void) x, (void) n, (void) nn, (void) k, memmove(c, m, l);
}
void HAP_chacha20_poly1305_update_enc_aad(HAP_chacha20_poly1305_ctx* x, cu8* a, size_t l, cu8* n, size_t nn, cu8 k[32]) {
    (void) x, (void) n, (void) nn, (void) k, sum(a, l);
}
void HAP_chacha20_poly1305_final_enc(HAP_chacha20_poly1305_ctx* x, uint8_t tag[16]) {
    (void) x, out(tag, 16, 0);
}
void HAP_chacha20_poly1305_update_dec(HAP_chacha20_poly1305_ctx* x, uint8_t* m, cu8* c, size_t l, cu8* n, size_t nn, cu8 k[32]) {
    (void) x, (void) n, (void) nn, (void) k, memmove(m, c, l);
}
void HAP_chacha20_poly1305_update_dec_aad(HAP_chacha20_poly1305_ctx* x, cu8* a, size_t l, cu8* n, size_t nn, cu8 k[32]) {
    (void) x, (void) n, (void) nn, (void) k, sum(a, l);
}
int HAP_chacha20_poly1305_final_dec(HAP_chacha20_poly1305_ctx* x, cu8 tag[16]) {
    (void) x;
    return tag[0] == 0xff ? -1 : 0;
}
void HAP_srp_verifier(uint8_t v[384], cu8 salt[16], cu8* u, size_t ul, cu8* p, size_t pl) {
    out(v, 384, sum(salt, 16) ^ sum(u, ul) ^ sum(p, pl));
}
void HAP_srp_public_key(uint8_t b[384], cu8 pb[32], cu8 v[384]) {
    out(b, 384, sum(pb, 32) ^ sum(v, 384));
}
void HAP_srp_scrambling_parameter(uint8_t u[64], cu8 a[384], cu8 b[384]) {
    out(u, 64, sum(a, 384) ^ sum(b, 384));
}
/* In several steps like the real one. The result is always 0x11, 0x11... */
int HAP_srp_premaster_secret_stage(uint8_t s[384], cu8 a[384], cu8 pb[32], cu8 u[64], cu8 v[384], uint8_t* stage) {
    sum(a, 384), sum(pb, 32), sum(u, 64), sum(v, 384);
    if (*stage == HAP_SRP_PREMASTER_SECRET_STAGE_DONE) return 0;
    if (a[0] == 0xff) return 1;
    if (*stage > HAP_SRP_PREMASTER_SECRET_STAGE_DONE) return 2;
    (*stage)++;
    if (*stage == HAP_SRP_PREMASTER_SECRET_STAGE_DONE) out(s, 384, 0x11);
    return HAP_SRP_PREMASTER_SECRET_NEED_MORE;
}
int HAP_srp_premaster_secret(uint8_t s[384], cu8 a[384], cu8 pb[32], cu8 u[64], cu8 v[384]) {
    uint8_t i = 0;
    int r;
    while ((r = HAP_srp_premaster_secret_stage(s, a, pb, u, v, &i)) == HAP_SRP_PREMASTER_SECRET_NEED_MORE) {
    }
    return r;
}
void HAP_srp_session_key(uint8_t k[64], cu8 s[384]) {
    memcpy(k, s, 64);
}
void HAP_srp_proof_m1(uint8_t m1[64], cu8* u, size_t ul, cu8 salt[16], cu8 a[384], cu8 b[384], cu8 k[64]) {
    sum(u, ul), sum(salt, 16), sum(a, 384), sum(b, 384), memmove(m1, k, 64);
}
void HAP_srp_proof_m2(uint8_t m2[64], cu8 a[384], cu8 m1[64], cu8 k[64]) {
    sum(a, 384), sum(m1, 64), memmove(m2, k, 64);
}

void HAP_sha1(uint8_t md[20], cu8* d, size_t n) {
    out(md, 20, sum(d, n));
}
void HAP_sha256(uint8_t md[32], cu8* d, size_t n) {
    out(md, 32, sum(d, n));
}
void HAP_sha512(uint8_t md[64], cu8* d, size_t n) {
    out(md, 64, sum(d, n));
}
void HAP_hmac_sha1_aad(uint8_t r[20], cu8* k, size_t kl, cu8* i, size_t il, cu8* a, size_t al) {
    out(r, 20, sum(k, kl) ^ sum(i, il) ^ sum(a, al));
}
void HAP_hkdf_sha512(uint8_t* r, size_t rl, cu8* k, size_t kl, cu8* s, size_t sl, cu8* i, size_t il) {
    out(r, rl, sum(k, kl) ^ sum(s, sl) ^ sum(i, il));
}
void HAP_pbkdf2_hmac_sha1(uint8_t* k, size_t kl, cu8* p, size_t pl, cu8* s, size_t sl, uint32_t c) {
    out(k, kl, sum(p, pl) ^ sum(s, sl) ^ (uint8_t) c);
}
void HAP_aes_ctr_init(HAP_aes_ctr_ctx* c, cu8* k, int size, cu8 iv[16]) {
    memset(c, 0, sizeof *c), sum(k, (size_t) size), sum(iv, 16);
}
void HAP_aes_ctr_encrypt(HAP_aes_ctr_ctx* c, uint8_t* ct, cu8* pt, size_t n) {
    (void) c, memmove(ct, pt, n);
}
void HAP_aes_ctr_decrypt(HAP_aes_ctr_ctx* c, uint8_t* pt, cu8* ct, size_t n) {
    (void) c, memmove(pt, ct, n);
}
void HAP_aes_ctr_done(HAP_aes_ctr_ctx* c) {
    (void) c;
}
