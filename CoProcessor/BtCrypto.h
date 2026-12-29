/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* BLE SMP Cryptographic Toolbox (Core Spec Vol 3 Part H 2.2 & Appendix D):
 *   - AES-128 ECB (CommonCrypto on macOS, portable constant-structure FIPS-197 on Linux)
 *   - RFC 4493 AES-128-CMAC
 *   - LE Secure Connections: f4, f5, f6, g2
 *   - LE Legacy Pairing & RPA resolution: c1, s1, ah
 */
#ifndef ERHAI_BT_CRYPTO_H
#define ERHAI_BT_CRYPTO_H

#include <fcntl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __APPLE__
#include <CommonCrypto/CommonCrypto.h>
#include <Security/SecRandom.h>
#endif

#include "BtP256.h"

static inline bool bt_ct_memeq(const uint8_t *a, const uint8_t *b, size_t n)
{
  uint8_t diff = 0;
  for (size_t i = 0; i < n; i++) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0;
}

/* Reverse byte order between Bluetooth wire little-endian (LSO..MSO) and Spec big-endian (MSO..LSO). */
static inline void bt_rev_copy(uint8_t *dst, const uint8_t *src, size_t n)
{
  uint8_t tmp[64];
  for (size_t i = 0; i < n; i++) tmp[i] = src[n - 1 - i];
  memcpy(dst, tmp, n);
  bt_wipe(tmp, sizeof tmp);
}

static inline bool bt_random_bytes(uint8_t *out, size_t len)
{
#ifdef __APPLE__
  if (SecRandomCopyBytes(kSecRandomDefault, len, out) == errSecSuccess) return true;
  arc4random_buf(out, len);
  return true;
#else
  int fd = open("/dev/urandom", O_RDONLY);
  if (fd < 0) return false;
  size_t off = 0;
  while (off < len) {
    ssize_t n = read(fd, out + off, len - off);
    if (n <= 0) { close(fd); return false; }
    off += (size_t)n;
  }
  close(fd);
  return true;
#endif
}

static inline bool bt_p256_generate_keypair_be(uint8_t priv_be[32], uint8_t pub_xy_be[64])
{
  for (int tries = 0; tries < 32; tries++) {
    if (!bt_random_bytes(priv_be, 32)) return false;
    if (bt_p256_public_from_private(priv_be, pub_xy_be)) return true;
  }
  return false;
}

/* ------------------------------------------------------------------------- FIPS-197 AES-128 ECB */
#ifndef __APPLE__
static const uint8_t kBtAesSbox[256] = {
  0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
  0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
  0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
  0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
  0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
  0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
  0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
  0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
  0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
  0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
  0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
  0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
  0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
  0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
  0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
  0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static inline uint8_t bt_aes_xtime(uint8_t x)
{
  return (uint8_t)((x << 1) ^ (((x >> 7) & 1u) * 0x1bu));
}

static inline void bt_aes128_ecb_portable(const uint8_t key[16], const uint8_t in[16], uint8_t out[16])
{
  static const uint8_t rcon[10] = { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36 };
  uint8_t rk[176];
  memcpy(rk, key, 16);
  for (int i = 4; i < 44; i++) {
    uint8_t t[4];
    memcpy(t, rk + (i - 1) * 4, 4);
    if ((i & 3) == 0) {
      uint8_t u = t[0];
      t[0] = (uint8_t)(kBtAesSbox[t[1]] ^ rcon[(i / 4) - 1]);
      t[1] = kBtAesSbox[t[2]];
      t[2] = kBtAesSbox[t[3]];
      t[3] = kBtAesSbox[u];
    }
    for (int j = 0; j < 4; j++) rk[i * 4 + j] = (uint8_t)(rk[(i - 4) * 4 + j] ^ t[j]);
  }

  uint8_t s[16];
  for (int i = 0; i < 16; i++) s[i] = (uint8_t)(in[i] ^ rk[i]);

  for (int r = 1; r <= 10; r++) {
    uint8_t t[16];
    for (int i = 0; i < 16; i++) t[i] = kBtAesSbox[s[i]];
    /* ShiftRows (column-major 4x4 state) */
    s[0]  = t[0];  s[4]  = t[4];  s[8]  = t[8];  s[12] = t[12];
    s[1]  = t[5];  s[5]  = t[9];  s[9]  = t[13]; s[13] = t[1];
    s[2]  = t[10]; s[6]  = t[14]; s[10] = t[2];  s[14] = t[6];
    s[3]  = t[15]; s[7]  = t[3];  s[11] = t[7];  s[15] = t[11];

    if (r < 10) {
      for (int c = 0; c < 4; c++) {
        uint8_t *col = s + c * 4;
        uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        uint8_t all = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
        col[0] ^= (uint8_t)(all ^ bt_aes_xtime((uint8_t)(a0 ^ a1)));
        col[1] ^= (uint8_t)(all ^ bt_aes_xtime((uint8_t)(a1 ^ a2)));
        col[2] ^= (uint8_t)(all ^ bt_aes_xtime((uint8_t)(a2 ^ a3)));
        col[3] ^= (uint8_t)(all ^ bt_aes_xtime((uint8_t)(a3 ^ a0)));
      }
    }
    for (int i = 0; i < 16; i++) s[i] ^= rk[r * 16 + i];
  }
  memcpy(out, s, 16);
  bt_wipe(rk, sizeof rk);
  bt_wipe(s, sizeof s);
}
#endif

static inline void bt_aes128_ecb_be(const uint8_t key_be[16], const uint8_t in_be[16], uint8_t out_be[16])
{
#ifdef __APPLE__
  size_t moved = 0;
  CCCrypt(kCCEncrypt, kCCAlgorithmAES128, kCCOptionECBMode, key_be, 16, NULL, in_be, 16, out_be, 16, &moved);
#else
  bt_aes128_ecb_portable(key_be, in_be, out_be);
#endif
}

/* ------------------------------------------------------------------------- RFC 4493 AES-128-CMAC */
static inline void bt_cmac_subkey_dbl(const uint8_t in[16], uint8_t out[16])
{
  uint8_t carry = 0;
  for (int i = 15; i >= 0; i--) {
    uint8_t next = (uint8_t)(in[i] >> 7);
    out[i] = (uint8_t)((in[i] << 1) | carry);
    carry = next;
  }
  if (carry) out[15] ^= 0x87u;
}

static inline void bt_aes_cmac_be(const uint8_t key_be[16], const uint8_t *msg, size_t len, uint8_t mac_be[16])
{
  uint8_t zero[16] = {0}, l[16], k1[16], k2[16], x[16] = {0}, y[16], last[16];
  bt_aes128_ecb_be(key_be, zero, l);
  bt_cmac_subkey_dbl(l, k1);
  bt_cmac_subkey_dbl(k1, k2);

  size_t n = (len + 15u) / 16u;
  bool complete = (len > 0) && ((len % 16u) == 0);
  if (n == 0) { n = 1; complete = false; }

  for (size_t i = 0; i + 1 < n; i++) {
    for (size_t j = 0; j < 16; j++) y[j] = (uint8_t)(x[j] ^ msg[i * 16 + j]);
    bt_aes128_ecb_be(key_be, y, x);
  }

  size_t off = (n - 1) * 16;
  size_t rem = len > off ? (len - off) : 0;
  memset(last, 0, sizeof last);
  if (rem) memcpy(last, msg + off, rem);
  if (complete) {
    for (size_t j = 0; j < 16; j++) last[j] ^= k1[j];
  } else {
    last[rem] = 0x80u;
    for (size_t j = 0; j < 16; j++) last[j] ^= k2[j];
  }
  for (size_t j = 0; j < 16; j++) y[j] = (uint8_t)(x[j] ^ last[j]);
  bt_aes128_ecb_be(key_be, y, mac_be);

  bt_wipe(l, sizeof l); bt_wipe(k1, sizeof k1); bt_wipe(k2, sizeof k2);
  bt_wipe(x, sizeof x); bt_wipe(y, sizeof y); bt_wipe(last, sizeof last);
}

/* ------------------------------------------------------------------------- LE Secure Connections (Vol 3 Part H 2.2.6-2.2.9) */
/* Build 7-byte big-endian A = (addr_type || reverse6(addr_le)) from HCI little-endian BD_ADDR. */
static inline void bt_smp_addr_to_be7(uint8_t out_be7[7], uint8_t addr_type, const uint8_t addr_le[6])
{
  out_be7[0] = (uint8_t)(addr_type & 0x01u);
  bt_rev_copy(out_be7 + 1, addr_le, 6);
}

/* Build 3-byte big-endian IOcap = (AuthReq || OOB || IOCap) from 7-byte SMP Pairing Req/Rsp PDU. */
static inline void bt_smp_pdu_to_iocap_be3(uint8_t out_be3[3], const uint8_t pdu[7])
{
  out_be3[0] = pdu[3]; /* AuthReq (MSO) */
  out_be3[1] = pdu[2]; /* OOB data flag */
  out_be3[2] = pdu[1]; /* IO Capability (LSO) */
}

/* f4(U, V, X, Z) = AES-CMAC_X(U || V || Z) (all big-endian MSO..LSO). */
static inline void bt_smp_f4_be(const uint8_t u_be[32], const uint8_t v_be[32],
                                const uint8_t x_be[16], uint8_t z, uint8_t out_be[16])
{
  uint8_t m[65];
  memcpy(m, u_be, 32);
  memcpy(m + 32, v_be, 32);
  m[64] = z;
  bt_aes_cmac_be(x_be, m, sizeof m, out_be);
  bt_wipe(m, sizeof m);
}

/* f5(W, N1, N2, A1, A2) -> MacKey, LTK (all big-endian MSO..LSO). */
static inline void bt_smp_f5_be(const uint8_t w_be[32], const uint8_t n1_be[16], const uint8_t n2_be[16],
                                const uint8_t a1_be[7], const uint8_t a2_be[7],
                                uint8_t mackey_be[16], uint8_t ltk_be[16])
{
  static const uint8_t salt_be[16] = {
    0x6cu, 0x88u, 0x83u, 0x91u, 0xaau, 0xf5u, 0xa5u, 0x38u,
    0x60u, 0x37u, 0x0bu, 0xdbu, 0x5au, 0x60u, 0x83u, 0xbeu
  };
  uint8_t t_be[16], m[53];
  bt_aes_cmac_be(salt_be, w_be, 32, t_be);

  m[0] = 0x00u;
  m[1] = 0x62u; m[2] = 0x74u; m[3] = 0x6cu; m[4] = 0x65u; /* "btle" */
  memcpy(m + 5,  n1_be, 16);
  memcpy(m + 21, n2_be, 16);
  memcpy(m + 37, a1_be, 7);
  memcpy(m + 44, a2_be, 7);
  m[51] = 0x01u; m[52] = 0x00u; /* Length = 256 bits */

  bt_aes_cmac_be(t_be, m, sizeof m, mackey_be);
  m[0] = 0x01u;
  bt_aes_cmac_be(t_be, m, sizeof m, ltk_be);

  bt_wipe(t_be, sizeof t_be);
  bt_wipe(m, sizeof m);
}

/* f6(W, N1, N2, R, IOcap, A1, A2) = AES-CMAC_W(N1 || N2 || R || IOcap || A1 || A2) (big-endian MSO..LSO). */
static inline void bt_smp_f6_be(const uint8_t w_be[16], const uint8_t n1_be[16], const uint8_t n2_be[16],
                                const uint8_t r_be[16], const uint8_t iocap_be[3],
                                const uint8_t a1_be[7], const uint8_t a2_be[7], uint8_t out_be[16])
{
  uint8_t m[65];
  memcpy(m,      n1_be, 16);
  memcpy(m + 16, n2_be, 16);
  memcpy(m + 32, r_be, 16);
  memcpy(m + 48, iocap_be, 3);
  memcpy(m + 51, a1_be, 7);
  memcpy(m + 58, a2_be, 7);
  bt_aes_cmac_be(w_be, m, sizeof m, out_be);
  bt_wipe(m, sizeof m);
}

/* g2(U, V, X, Y) = uint32_be(AES-CMAC_X(U || V || Y)[12..15]) mod 10^6. */
static inline uint32_t bt_smp_g2_be(const uint8_t u_be[32], const uint8_t v_be[32],
                                    const uint8_t x_be[16], const uint8_t y_be[16])
{
  uint8_t m[80], mac[16];
  memcpy(m,      u_be, 32);
  memcpy(m + 32, v_be, 32);
  memcpy(m + 64, y_be, 16);
  bt_aes_cmac_be(x_be, m, sizeof m, mac);
  uint32_t v = ((uint32_t)mac[12] << 24) | ((uint32_t)mac[13] << 16) |
               ((uint32_t)mac[14] << 8)  | (uint32_t)mac[15];
  bt_wipe(m, sizeof m);
  bt_wipe(mac, sizeof mac);
  return v % 1000000u;
}

/* ------------------------------------------------------------------------- LE Legacy Pairing & RPA ah() (Vol 3 Part H 2.2.2-2.2.4) */
/* c1(k_be, r_be, preq_be, pres_be, iat, rat, ia_be, ra_be) -> out_be[16] (all inputs MSO..LSO). */
static inline void bt_smp_c1_be(const uint8_t k_be[16], const uint8_t r_be[16],
                                const uint8_t preq_be[7], const uint8_t pres_be[7],
                                uint8_t iat, uint8_t rat,
                                const uint8_t ia_be[6], const uint8_t ra_be[6],
                                uint8_t out_be[16])
{
  uint8_t p1[16], p2[16], x[16], t1[16];
  memcpy(p1,     pres_be, 7);
  memcpy(p1 + 7, preq_be, 7);
  p1[14] = (uint8_t)(rat & 0x01u);
  p1[15] = (uint8_t)(iat & 0x01u);

  memset(p2, 0, 4);
  memcpy(p2 + 4,  ia_be, 6);
  memcpy(p2 + 10, ra_be, 6);

  for (int i = 0; i < 16; i++) x[i] = (uint8_t)(r_be[i] ^ p1[i]);
  bt_aes128_ecb_be(k_be, x, t1);
  for (int i = 0; i < 16; i++) x[i] = (uint8_t)(t1[i] ^ p2[i]);
  bt_aes128_ecb_be(k_be, x, out_be);

  bt_wipe(p1, sizeof p1); bt_wipe(p2, sizeof p2);
  bt_wipe(x, sizeof x);   bt_wipe(t1, sizeof t1);
}

/* Wire-order wrapper for c1: takes little-endian SMP wire PDUs/random/addresses and outputs little-endian confirm. */
static inline void bt_smp_c1_le(const uint8_t tk_le[16], const uint8_t rand_le[16],
                                const uint8_t preq_le[7], const uint8_t pres_le[7],
                                uint8_t iat, const uint8_t ia_le[6],
                                uint8_t rat, const uint8_t ra_le[6],
                                uint8_t confirm_le[16])
{
  uint8_t k_be[16], r_be[16], preq_be[7], pres_be[7], ia_be[6], ra_be[6], out_be[16];
  bt_rev_copy(k_be, tk_le, 16);
  bt_rev_copy(r_be, rand_le, 16);
  bt_rev_copy(preq_be, preq_le, 7);
  bt_rev_copy(pres_be, pres_le, 7);
  bt_rev_copy(ia_be, ia_le, 6);
  bt_rev_copy(ra_be, ra_le, 6);
  bt_smp_c1_be(k_be, r_be, preq_be, pres_be, iat, rat, ia_be, ra_be, out_be);
  bt_rev_copy(confirm_le, out_be, 16);
  bt_wipe(k_be, sizeof k_be); bt_wipe(r_be, sizeof r_be);
  bt_wipe(out_be, sizeof out_be);
}

/* s1(k_be, r1_be [Srand], r2_be [Mrand]) = e(k_be, r1_be[8..15] || r2_be[8..15]). */
static inline void bt_smp_s1_be(const uint8_t k_be[16], const uint8_t r1_be[16],
                                const uint8_t r2_be[16], uint8_t stk_be[16])
{
  uint8_t rprime[16];
  memcpy(rprime,     r1_be + 8, 8);
  memcpy(rprime + 8, r2_be + 8, 8);
  bt_aes128_ecb_be(k_be, rprime, stk_be);
  bt_wipe(rprime, sizeof rprime);
}

/* ah(k_be, r_be3) = e(k_be, 0^104 || r_be3)[13..15] for Resolvable Private Address (RPA) resolution. */
static inline void bt_smp_ah_be(const uint8_t irk_be[16], const uint8_t prand_be[3], uint8_t hash_be[3])
{
  uint8_t in[16] = {0}, enc[16];
  memcpy(in + 13, prand_be, 3);
  bt_aes128_ecb_be(irk_be, in, enc);
  memcpy(hash_be, enc + 13, 3);
  bt_wipe(in, sizeof in);
  bt_wipe(enc, sizeof enc);
}

static inline bool bt_smp_verify_rpa_le(const uint8_t irk_le[16], const uint8_t addr_le[6])
{
  if ((addr_le[5] & 0xc0u) != 0x40u) return false; /* RPA requires top 2 bits == 0b01 */
  uint8_t irk_be[16], prand_be[3], exp_be[3], got_be[3];
  bt_rev_copy(irk_be, irk_le, 16);
  prand_be[0] = addr_le[5]; prand_be[1] = addr_le[4]; prand_be[2] = addr_le[3];
  got_be[0]   = addr_le[2]; got_be[1]   = addr_le[1]; got_be[2]   = addr_le[0];
  bt_smp_ah_be(irk_be, prand_be, exp_be);
  bool ok = bt_ct_memeq(exp_be, got_be, 3);
  bt_wipe(irk_be, sizeof irk_be);
  return ok;
}

/* ------------------------------------------------------------------------- Official Spec Appendix D Self-Test */
static inline bool bt_crypto_self_test(void)
{
  /* D.1 RFC 4493 / BT Core Spec Vol 3 Part H Appendix D.1 AES-CMAC vectors */
  static const uint8_t cmac_k[16] = {
    0x2b,0x7e,0x15,0x16,0x28,0xae,0xd2,0xa6,0xab,0xf7,0x15,0x88,0x09,0xcf,0x4f,0x3c
  };
  static const uint8_t cmac_m[64] = {
    0x6b,0xc1,0xbe,0xe2,0x2e,0x40,0x9f,0x96,0xe9,0x3d,0x7e,0x11,0x73,0x93,0x17,0x2a,
    0xae,0x2d,0x8a,0x57,0x1e,0x03,0xac,0x9c,0x9e,0xb7,0x6f,0xac,0x45,0xaf,0x8e,0x51,
    0x30,0xc8,0x1c,0x46,0xa3,0x5c,0xe4,0x11,0xe5,0xfb,0xc1,0x19,0x1a,0x0a,0x52,0xef,
    0xf6,0x9f,0x24,0x45,0xdf,0x4f,0x9b,0x17,0xad,0x2b,0x41,0x7b,0xe6,0x6c,0x37,0x10
  };
  static const uint8_t exp_cmac0[16]  = {0xbb,0x1d,0x69,0x29,0xe9,0x59,0x37,0x28,0x7f,0xa3,0x7d,0x12,0x9b,0x75,0x67,0x46};
  static const uint8_t exp_cmac16[16] = {0x07,0x0a,0x16,0xb4,0x6b,0x4d,0x41,0x44,0xf7,0x9b,0xdd,0x9d,0xd0,0x4a,0x28,0x7c};
  static const uint8_t exp_cmac40[16] = {0xdf,0xa6,0x67,0x47,0xde,0x9a,0xe6,0x30,0x30,0xca,0x32,0x61,0x14,0x97,0xc8,0x27};
  static const uint8_t exp_cmac64[16] = {0x51,0xf0,0xbe,0xbf,0x7e,0x3b,0x9d,0x92,0xfc,0x49,0x74,0x17,0x79,0x36,0x3c,0xfe};

  uint8_t out[16];
  bt_aes_cmac_be(cmac_k, cmac_m, 0, out);
  if (!bt_ct_memeq(out, exp_cmac0, 16)) return false;
  bt_aes_cmac_be(cmac_k, cmac_m, 16, out);
  if (!bt_ct_memeq(out, exp_cmac16, 16)) return false;
  bt_aes_cmac_be(cmac_k, cmac_m, 40, out);
  if (!bt_ct_memeq(out, exp_cmac40, 16)) return false;
  bt_aes_cmac_be(cmac_k, cmac_m, 64, out);
  if (!bt_ct_memeq(out, exp_cmac64, 16)) return false;

  /* Appendix D / 7.1.1 NIST P-256 keypair & ECDH DHKey test vector */
  static const uint8_t priv_a[32] = {
    0x3f,0x49,0xf6,0xd4,0xa3,0xc5,0x5f,0x38,0x74,0xc9,0xb3,0xe3,0xd2,0x10,0x3f,0x50,
    0x4a,0xff,0x60,0x7b,0xeb,0x40,0xb7,0x99,0x58,0x99,0xb8,0xa6,0xcd,0x3c,0x1a,0xbd
  };
  static const uint8_t exp_pka[64] = {
    0x20,0xb0,0x03,0xd2,0xf2,0x97,0xbe,0x2c,0x5e,0x2c,0x83,0xa7,0xe9,0xf9,0xa5,0xb9,
    0xef,0xf4,0x91,0x11,0xac,0xf4,0xfd,0xdb,0xcc,0x03,0x01,0x48,0x0e,0x35,0x9d,0xe6,
    0xdc,0x80,0x9c,0x49,0x65,0x2a,0xeb,0x6d,0x63,0x32,0x9a,0xbf,0x5a,0x52,0x15,0x5c,
    0x76,0x63,0x45,0xc2,0x8f,0xed,0x30,0x24,0x74,0x1c,0x8e,0xd0,0x15,0x89,0xd2,0x8b
  };
  static const uint8_t priv_b2[32] = {
    0x06,0xa5,0x16,0x69,0x3c,0x9a,0xa3,0x1a,0x60,0x84,0x54,0x5d,0x0c,0x5d,0xb6,0x41,
    0xb4,0x85,0x72,0xb9,0x72,0x03,0xdd,0xff,0xb7,0xac,0x73,0xf7,0xd0,0x45,0x76,0x63
  };
  static const uint8_t exp_dh2[32] = {
    0x51,0x3f,0x8f,0xb1,0xab,0xc9,0x71,0xa1,0x98,0x01,0x9a,0x6b,0xdd,0xc0,0x44,0x49,
    0x6f,0xda,0x5f,0x2a,0x0a,0x17,0xa0,0xbb,0x47,0xd5,0x22,0x76,0xad,0x78,0xf3,0xf8
  };
  uint8_t pka[64], pkb[64], dh_ab[32], dh_ba[32];
  if (!bt_p256_public_from_private(priv_a, pka) || !bt_ct_memeq(pka, exp_pka, 64)) return false;
  if (!bt_p256_public_from_private(priv_b2, pkb)) return false;
  if (!bt_p256_dhkey(priv_a, pkb, dh_ab) || !bt_p256_dhkey(priv_b2, pka, dh_ba)) return false;
  if (!bt_ct_memeq(dh_ab, exp_dh2, 32) || !bt_ct_memeq(dh_ba, exp_dh2, 32)) return false;

  /* Reject invalid off-curve peer public key */
  uint8_t bad_pk[64];
  memcpy(bad_pk, pkb, 64);
  bad_pk[63] ^= 0x01u;
  if (bt_p256_dhkey(priv_a, bad_pk, dh_ab)) return false;

  /* D.2 f4 confirm value generation */
  static const uint8_t u_d2[32] = {
    0x20,0xb0,0x03,0xd2,0xf2,0x97,0xbe,0x2c,0x5e,0x2c,0x83,0xa7,0xe9,0xf9,0xa5,0xb9,
    0xef,0xf4,0x91,0x11,0xac,0xf4,0xfd,0xdb,0xcc,0x03,0x01,0x48,0x0e,0x35,0x9d,0xe6
  };
  static const uint8_t v_d2[32] = {
    0x55,0x18,0x8b,0x3d,0x32,0xf6,0xbb,0x9a,0x90,0x0a,0xfc,0xfb,0xee,0xd4,0xe7,0x2a,
    0x59,0xcb,0x9a,0xc2,0xf1,0x9d,0x7c,0xfb,0x6b,0x4f,0xdd,0x49,0xf4,0x7f,0xc5,0xfd
  };
  static const uint8_t n1_d[16] = {
    0xd5,0xcb,0x84,0x54,0xd1,0x77,0x73,0x3e,0xff,0xff,0xb2,0xec,0x71,0x2b,0xae,0xab
  };
  static const uint8_t exp_f4[16] = {
    0xf2,0xc9,0x16,0xf1,0x07,0xa9,0xbd,0x1c,0xf1,0xed,0xa1,0xbe,0xa9,0x74,0x87,0x2d
  };
  bt_smp_f4_be(u_d2, v_d2, n1_d, 0x00u, out);
  if (!bt_ct_memeq(out, exp_f4, 16)) return false;

  /* D.3 f5 key generation */
  static const uint8_t w_d3[32] = {
    0xec,0x02,0x34,0xa3,0x57,0xc8,0xad,0x05,0x34,0x10,0x10,0xa6,0x0a,0x39,0x7d,0x9b,
    0x99,0x79,0x6b,0x13,0xb4,0xf8,0x66,0xf1,0x86,0x8d,0x34,0xf3,0x73,0xbf,0xa6,0x98
  };
  static const uint8_t n2_d[16] = {
    0xa6,0xe8,0xe7,0xcc,0x25,0xa7,0x5f,0x6e,0x21,0x65,0x83,0xf7,0xff,0x3d,0xc4,0xcf
  };
  static const uint8_t a1_d[7] = { 0x00, 0x56, 0x12, 0x37, 0x37, 0xbf, 0xce };
  static const uint8_t a2_d[7] = { 0x00, 0xa7, 0x13, 0x70, 0x2d, 0xcf, 0xc1 };
  static const uint8_t exp_mackey[16] = {
    0x29,0x65,0xf1,0x76,0xa1,0x08,0x4a,0x02,0xfd,0x3f,0x6a,0x20,0xce,0x63,0x6e,0x20
  };
  static const uint8_t exp_ltk[16] = {
    0x69,0x86,0x79,0x11,0x69,0xd7,0xcd,0x23,0x98,0x05,0x22,0xb5,0x94,0x75,0x0a,0x38
  };
  uint8_t mackey[16], ltk[16];
  bt_smp_f5_be(w_d3, n1_d, n2_d, a1_d, a2_d, mackey, ltk);
  if (!bt_ct_memeq(mackey, exp_mackey, 16) || !bt_ct_memeq(ltk, exp_ltk, 16)) return false;

  /* D.4 f6 check value generation */
  static const uint8_t r_d4[16] = {
    0x12,0xa3,0x34,0x3b,0xb4,0x53,0xbb,0x54,0x08,0xda,0x42,0xd2,0x0c,0x2d,0x0f,0xc8
  };
  static const uint8_t iocap_d4[3] = { 0x01, 0x01, 0x02 };
  static const uint8_t exp_f6[16] = {
    0xe3,0xc4,0x73,0x98,0x9c,0xd0,0xe8,0xc5,0xd2,0x6c,0x0b,0x09,0xda,0x95,0x8f,0x61
  };
  bt_smp_f6_be(mackey, n1_d, n2_d, r_d4, iocap_d4, a1_d, a2_d, out);
  if (!bt_ct_memeq(out, exp_f6, 16)) return false;

  /* D.5 g2 numeric comparison value generation */
  if (bt_smp_g2_be(u_d2, v_d2, n1_d, n2_d) != 938554u) return false;

  /* D.6 Legacy c1 confirm value generation */
  static const uint8_t k_zero[16] = {0};
  static const uint8_t r_d6[16] = {
    0x57,0x83,0xd5,0x21,0x56,0xad,0x6f,0x0e,0x63,0x88,0x27,0x4e,0xc6,0x70,0x2e,0xe0
  };
  static const uint8_t preq_be[7] = { 0x07, 0x07, 0x10, 0x00, 0x00, 0x01, 0x01 };
  static const uint8_t pres_be[7] = { 0x05, 0x00, 0x08, 0x00, 0x00, 0x03, 0x02 };
  static const uint8_t ia_be[6]   = { 0xa1, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6 };
  static const uint8_t ra_be[6]   = { 0xb1, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6 };
  static const uint8_t exp_c1[16] = {
    0x1e,0x1e,0x3f,0xef,0x87,0x89,0x88,0xea,0xd2,0xa7,0x4d,0xc5,0xbe,0xf1,0x3b,0x86
  };
  bt_smp_c1_be(k_zero, r_d6, preq_be, pres_be, 0x01u, 0x00u, ia_be, ra_be, out);
  if (!bt_ct_memeq(out, exp_c1, 16)) return false;

  /* Also verify little-endian wire wrapper bt_smp_c1_le */
  uint8_t r_le[16], preq_le[7], pres_le[7], ia_le[6], ra_le[6], c1_le[16], exp_c1_le[16];
  bt_rev_copy(r_le, r_d6, 16);
  bt_rev_copy(preq_le, preq_be, 7);
  bt_rev_copy(pres_le, pres_be, 7);
  bt_rev_copy(ia_le, ia_be, 6);
  bt_rev_copy(ra_le, ra_be, 6);
  bt_rev_copy(exp_c1_le, exp_c1, 16);
  bt_smp_c1_le(k_zero, r_le, preq_le, pres_le, 0x01u, ia_le, 0x00u, ra_le, c1_le);
  if (!bt_ct_memeq(c1_le, exp_c1_le, 16)) return false;

  /* D.7 Legacy s1 key generation */
  static const uint8_t r1_d7[16] = {0x00,0x0f,0x0e,0x0d,0x0c,0x0b,0x0a,0x09,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88};
  static const uint8_t r2_d7[16] = {0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff,0x00};
  static const uint8_t exp_s1[16]= {0x9a,0x1f,0xe1,0xf0,0xe8,0xb0,0xf4,0x9b,0x5b,0x42,0x16,0xae,0x79,0x6d,0xa0,0x62};
  bt_smp_s1_be(k_zero, r1_d7, r2_d7, out);
  if (!bt_ct_memeq(out, exp_s1, 16)) return false;

  /* D.7 ah() Resolvable Private Address hash test vector */
  static const uint8_t irk_be[16] = {
    0xec,0x02,0x34,0xa3,0x57,0xc8,0xad,0x05,0x34,0x10,0x10,0xa6,0x0a,0x39,0x7d,0x9b
  };
  static const uint8_t prand_be[3] = { 0x70, 0x81, 0x94 }; /* 0x70 top 2 bits = 0b01 RPA */
  static const uint8_t exp_ah[3]   = { 0x0d, 0xfb, 0xaa };
  uint8_t ah_out[3], irk_le[16];
  bt_smp_ah_be(irk_be, prand_be, ah_out);
  if (!bt_ct_memeq(ah_out, exp_ah, 3)) return false;
  bt_rev_copy(irk_le, irk_be, 16);
  const uint8_t rpa_le[6] = { 0xaa, 0xfb, 0x0d, 0x94, 0x81, 0x70 };
  if (!bt_smp_verify_rpa_le(irk_le, rpa_le)) return false;

  return true;
}

#endif /* ERHAI_BT_CRYPTO_H */
