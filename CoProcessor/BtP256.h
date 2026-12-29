/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Constant-time NIST P-256 (FIPS 186-4) ECDH for BLE LE Secure Connections in erhai-bt-coproc. */
#ifndef ERHAI_BT_P256_H
#define ERHAI_BT_P256_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef uint32_t bt_p256_fe[8]; /* Montgomery form (a * 2^256 mod p), little-endian limbs */
typedef uint32_t bt_p256_sc[8]; /* 256-bit plain scalar, little-endian limbs */

struct bt_p256_pt {
  bt_p256_fe x, y, z;
};

static const uint32_t kBtP256P[8] = {
  0xffffffffu, 0xffffffffu, 0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000001u, 0xffffffffu
};
static const uint32_t kBtP256R[8] = {
  0xfc632551u, 0xf3b9cac2u, 0xa7179e84u, 0xbce6faadu, 0xffffffffu, 0xffffffffu, 0x00000000u, 0xffffffffu
};
static const uint32_t kBtP256One[8] = {
  0x00000001u, 0x00000000u, 0x00000000u, 0xffffffffu, 0xffffffffu, 0xffffffffu, 0xfffffffeu, 0x00000000u
};
static const uint32_t kBtP256R2[8] = {
  0x00000003u, 0x00000000u, 0xffffffffu, 0xfffffffbu, 0xfffffffeu, 0xffffffffu, 0xfffffffdu, 0x00000004u
};
static const uint32_t kBtP256B[8] = {
  0x29c4bddfu, 0xd89cdf62u, 0x78843090u, 0xacf005cdu, 0xf7212ed6u, 0xe5a220abu, 0x04874834u, 0xdc30061du
};

/* NIST P-256 generator G = (Gx || Gy) in big-endian (FIPS 186-4 section D.1.2.3). */
static const uint8_t kBtP256GeneratorBe[64] = {
  0x6bu, 0x17u, 0xd1u, 0xf2u, 0xe1u, 0x2cu, 0x42u, 0x47u,
  0xf8u, 0xbcu, 0xe6u, 0xe5u, 0x63u, 0xa4u, 0x40u, 0xf2u,
  0x77u, 0x03u, 0x7du, 0x81u, 0x2du, 0xebu, 0x33u, 0xa0u,
  0xf4u, 0xa1u, 0x39u, 0x45u, 0xd8u, 0x98u, 0xc2u, 0x96u,
  0x4fu, 0xe3u, 0x42u, 0xe2u, 0xfeu, 0x1au, 0x7fu, 0x9bu,
  0x8eu, 0xe7u, 0xebu, 0x4au, 0x7cu, 0x0fu, 0x9eu, 0x16u,
  0x2bu, 0xceu, 0x33u, 0x57u, 0x6bu, 0x31u, 0x5eu, 0xceu,
  0xcbu, 0xb6u, 0x40u, 0x68u, 0x37u, 0xbfu, 0x51u, 0xf5u
};

static inline void bt_wipe(void *p, size_t n)
{
  volatile uint8_t *v = (volatile uint8_t *)p;
  while (n--) *v++ = 0;
}

static inline uint32_t bt_p256_ct_nz_mask(uint32_t v)
{
  return (uint32_t)(0u - ((v | (0u - v)) >> 31));
}

static inline uint32_t bt_p256_is_zero(const uint32_t a[8])
{
  uint32_t acc = 0;
  for (int i = 0; i < 8; i++) acc |= a[i];
  return ~bt_p256_ct_nz_mask(acc);
}

static inline void bt_p256_cmov(uint32_t dst[8], const uint32_t src[8], uint32_t mask)
{
  for (int i = 0; i < 8; i++) dst[i] ^= (dst[i] ^ src[i]) & mask;
}

static inline void bt_p256_copy(uint32_t dst[8], const uint32_t src[8])
{
  memcpy(dst, src, 8 * sizeof(uint32_t));
}

static inline uint32_t bt_p256_add_raw(uint32_t out[8], const uint32_t a[8], const uint32_t b[8])
{
  uint64_t c = 0;
  for (int i = 0; i < 8; i++) {
    c += (uint64_t)a[i] + b[i];
    out[i] = (uint32_t)c;
    c >>= 32;
  }
  return (uint32_t)c;
}

static inline uint32_t bt_p256_sub_raw(uint32_t out[8], const uint32_t a[8], const uint32_t b[8])
{
  uint64_t borrow = 0;
  for (int i = 0; i < 8; i++) {
    uint64_t diff = (uint64_t)a[i] - b[i] - borrow;
    out[i] = (uint32_t)diff;
    borrow = (diff >> 63) & 1u;
  }
  return (uint32_t)borrow;
}

static inline uint32_t bt_p256_lt_mask(const uint32_t a[8], const uint32_t b[8])
{
  uint32_t tmp[8];
  uint32_t borrow = bt_p256_sub_raw(tmp, a, b);
  bt_wipe(tmp, sizeof tmp);
  return 0u - borrow;
}

static inline void bt_p256_from_be(uint32_t out[8], const uint8_t be[32])
{
  for (int i = 0; i < 8; i++) {
    const uint8_t *q = be + (7 - i) * 4;
    out[i] = ((uint32_t)q[0] << 24) | ((uint32_t)q[1] << 16) | ((uint32_t)q[2] << 8) | q[3];
  }
}

static inline void bt_p256_to_be(uint8_t be[32], const uint32_t a[8])
{
  for (int i = 0; i < 8; i++) {
    uint32_t w = a[7 - i];
    be[4 * i]     = (uint8_t)(w >> 24);
    be[4 * i + 1] = (uint8_t)(w >> 16);
    be[4 * i + 2] = (uint8_t)(w >> 8);
    be[4 * i + 3] = (uint8_t)w;
  }
}

static inline void bt_p256_fe_add(bt_p256_fe out, const bt_p256_fe a, const bt_p256_fe b)
{
  bt_p256_fe sum, red;
  uint32_t carry = bt_p256_add_raw(sum, a, b);
  uint32_t borrow = bt_p256_sub_raw(red, sum, kBtP256P);
  uint32_t take_red = 0u - (carry | (borrow ^ 1u));
  bt_p256_copy(out, sum);
  bt_p256_cmov(out, red, take_red);
}

static inline void bt_p256_fe_sub(bt_p256_fe out, const bt_p256_fe a, const bt_p256_fe b)
{
  bt_p256_fe diff, fix;
  uint32_t borrow = bt_p256_sub_raw(diff, a, b);
  bt_p256_add_raw(fix, diff, kBtP256P);
  bt_p256_copy(out, diff);
  bt_p256_cmov(out, fix, 0u - borrow);
}

static inline void bt_p256_fe_mul(bt_p256_fe out, const bt_p256_fe a, const bt_p256_fe b)
{
  uint32_t t[10] = {0};
  for (int i = 0; i < 8; i++) {
    uint64_t carry = 0;
    for (int j = 0; j < 8; j++) {
      carry += (uint64_t)a[j] * b[i] + t[j];
      t[j] = (uint32_t)carry;
      carry >>= 32;
    }
    carry += t[8];
    t[8] = (uint32_t)carry;
    t[9] = (uint32_t)(carry >> 32);

    uint32_t m = t[0];
    carry = (uint64_t)m * kBtP256P[0] + t[0];
    carry >>= 32;
    for (int j = 1; j < 8; j++) {
      carry += (uint64_t)m * kBtP256P[j] + t[j];
      t[j - 1] = (uint32_t)carry;
      carry >>= 32;
    }
    carry += t[8];
    t[7] = (uint32_t)carry;
    t[8] = t[9] + (uint32_t)(carry >> 32);
    t[9] = 0;
  }
  bt_p256_fe red;
  uint32_t borrow = bt_p256_sub_raw(red, t, kBtP256P);
  uint32_t take_red = 0u - (t[8] | (borrow ^ 1u));
  bt_p256_copy(out, t);
  bt_p256_cmov(out, red, take_red);
}

static inline void bt_p256_fe_sqr(bt_p256_fe out, const bt_p256_fe a)
{
  bt_p256_fe_mul(out, a, a);
}

static inline void bt_p256_fe_to_mont(bt_p256_fe out, const uint32_t plain[8])
{
  bt_p256_fe_mul(out, plain, kBtP256R2);
}

static inline void bt_p256_fe_from_mont(uint32_t out[8], const bt_p256_fe mont)
{
  static const uint32_t one[8] = {1u, 0, 0, 0, 0, 0, 0, 0};
  bt_p256_fe_mul(out, mont, one);
}

static inline void bt_p256_fe_pow(bt_p256_fe out, const bt_p256_fe base, const uint32_t exp[8])
{
  bt_p256_fe acc, cur, prod;
  bt_p256_copy(acc, kBtP256One);
  bt_p256_copy(cur, base);
  for (int i = 0; i < 8; i++) {
    uint32_t w = exp[i];
    for (int bit = 0; bit < 32; bit++) {
      bt_p256_fe_mul(prod, acc, cur);
      bt_p256_cmov(acc, prod, 0u - ((w >> bit) & 1u));
      bt_p256_fe_sqr(cur, cur);
    }
  }
  bt_p256_copy(out, acc);
  bt_wipe(acc, sizeof acc);
  bt_wipe(cur, sizeof cur);
  bt_wipe(prod, sizeof prod);
}

static inline void bt_p256_fe_inv(bt_p256_fe out, const bt_p256_fe a)
{
  static const uint32_t exp[8] = {
    0xfffffffdu, 0xffffffffu, 0xffffffffu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000001u, 0xffffffffu
  };
  bt_p256_fe_pow(out, a, exp);
}

static inline void bt_p256_rhs(bt_p256_fe out, const bt_p256_fe x)
{
  bt_p256_fe x2, x3, three_x;
  bt_p256_fe_sqr(x2, x);
  bt_p256_fe_mul(x3, x2, x);
  bt_p256_fe_add(three_x, x, x);
  bt_p256_fe_add(three_x, three_x, x);
  bt_p256_fe_sub(out, x3, three_x);
  bt_p256_fe_add(out, out, kBtP256B);
}

static inline void bt_p256_pt_set_inf(struct bt_p256_pt *p)
{
  memset(p, 0, sizeof *p);
}

static inline void bt_p256_pt_cmov(struct bt_p256_pt *dst, const struct bt_p256_pt *src, uint32_t mask)
{
  bt_p256_cmov(dst->x, src->x, mask);
  bt_p256_cmov(dst->y, src->y, mask);
  bt_p256_cmov(dst->z, src->z, mask);
}

static inline void bt_p256_pt_from_affine(struct bt_p256_pt *out, const bt_p256_fe x, const bt_p256_fe y)
{
  bt_p256_copy(out->x, x);
  bt_p256_copy(out->y, y);
  bt_p256_copy(out->z, kBtP256One);
}

static inline void bt_p256_pt_dbl(struct bt_p256_pt *out, const struct bt_p256_pt *p)
{
  bt_p256_fe delta, gamma, beta, alpha, t1, t2, x3, y3, z3;
  bt_p256_fe_sqr(delta, p->z);
  bt_p256_fe_sqr(gamma, p->y);
  bt_p256_fe_mul(beta, p->x, gamma);
  bt_p256_fe_sub(t1, p->x, delta);
  bt_p256_fe_add(t2, p->x, delta);
  bt_p256_fe_mul(alpha, t1, t2);
  bt_p256_fe_add(t1, alpha, alpha);
  bt_p256_fe_add(alpha, t1, alpha);

  bt_p256_fe_sqr(x3, alpha);
  bt_p256_fe_add(t1, beta, beta);
  bt_p256_fe_add(t1, t1, t1);
  bt_p256_fe_add(t2, t1, t1);
  bt_p256_fe_sub(x3, x3, t2);

  bt_p256_fe_add(z3, p->y, p->z);
  bt_p256_fe_sqr(z3, z3);
  bt_p256_fe_sub(z3, z3, gamma);
  bt_p256_fe_sub(z3, z3, delta);

  bt_p256_fe_sub(t2, t1, x3);
  bt_p256_fe_mul(y3, alpha, t2);
  bt_p256_fe_sqr(t1, gamma);
  bt_p256_fe_add(t1, t1, t1);
  bt_p256_fe_add(t1, t1, t1);
  bt_p256_fe_add(t1, t1, t1);
  bt_p256_fe_sub(y3, y3, t1);

  uint32_t is_inf = bt_p256_is_zero(p->z);
  bt_p256_copy(out->x, x3);
  bt_p256_copy(out->y, y3);
  bt_p256_copy(out->z, z3);
  struct bt_p256_pt inf;
  bt_p256_pt_set_inf(&inf);
  bt_p256_pt_cmov(out, &inf, is_inf);
}

static inline void bt_p256_pt_add(struct bt_p256_pt *out, const struct bt_p256_pt *p, const struct bt_p256_pt *q)
{
  bt_p256_fe z1z1, z2z2, u1, u2, s1, s2, h, r, hh, hhh, v, x3, y3, z3, t1, t2;
  bt_p256_fe_sqr(z1z1, p->z);
  bt_p256_fe_sqr(z2z2, q->z);
  bt_p256_fe_mul(u1, p->x, z2z2);
  bt_p256_fe_mul(u2, q->x, z1z1);
  bt_p256_fe_mul(t1, q->z, z2z2);
  bt_p256_fe_mul(s1, p->y, t1);
  bt_p256_fe_mul(t2, p->z, z1z1);
  bt_p256_fe_mul(s2, q->y, t2);

  bt_p256_fe_sub(h, u2, u1);
  bt_p256_fe_sub(r, s2, s1);

  uint32_t p_inf = bt_p256_is_zero(p->z);
  uint32_t q_inf = bt_p256_is_zero(q->z);
  uint32_t h_zero = bt_p256_is_zero(h);
  uint32_t r_zero = bt_p256_is_zero(r);

  bt_p256_fe_sqr(hh, h);
  bt_p256_fe_mul(hhh, h, hh);
  bt_p256_fe_mul(v, u1, hh);

  bt_p256_fe_sqr(x3, r);
  bt_p256_fe_sub(x3, x3, hhh);
  bt_p256_fe_sub(x3, x3, v);
  bt_p256_fe_sub(x3, x3, v);

  bt_p256_fe_sub(t1, v, x3);
  bt_p256_fe_mul(y3, r, t1);
  bt_p256_fe_mul(t2, s1, hhh);
  bt_p256_fe_sub(y3, y3, t2);

  bt_p256_fe_mul(t1, p->z, q->z);
  bt_p256_fe_mul(z3, t1, h);

  struct bt_p256_pt res, dbl, inf;
  bt_p256_copy(res.x, x3);
  bt_p256_copy(res.y, y3);
  bt_p256_copy(res.z, z3);
  bt_p256_pt_dbl(&dbl, p);
  bt_p256_pt_set_inf(&inf);

  bt_p256_pt_cmov(&res, &inf, h_zero & ~r_zero);
  bt_p256_pt_cmov(&res, &dbl, h_zero & r_zero);
  bt_p256_pt_cmov(&res, q, p_inf);
  bt_p256_pt_cmov(&res, p, q_inf & ~p_inf);
  *out = res;
}

static inline void bt_p256_pt_mul(struct bt_p256_pt *out, const bt_p256_sc s, const struct bt_p256_pt *p)
{
  struct bt_p256_pt acc, sum;
  bt_p256_pt_set_inf(&acc);
  for (int i = 7; i >= 0; i--) {
    uint32_t w = s[i];
    for (int bit = 31; bit >= 0; bit--) {
      uint32_t mask = 0u - ((w >> bit) & 1u);
      bt_p256_pt_dbl(&acc, &acc);
      bt_p256_pt_add(&sum, &acc, p);
      bt_p256_pt_cmov(&acc, &sum, mask);
    }
  }
  *out = acc;
  bt_wipe(&acc, sizeof acc);
  bt_wipe(&sum, sizeof sum);
}

static inline bool bt_p256_pt_to_be(uint8_t out_xy[64], const struct bt_p256_pt *p)
{
  if (bt_p256_is_zero(p->z)) return false;
  bt_p256_fe zinv, zinv2, zinv3, ax, ay;
  uint32_t px[8], py[8];
  bt_p256_fe_inv(zinv, p->z);
  bt_p256_fe_sqr(zinv2, zinv);
  bt_p256_fe_mul(zinv3, zinv2, zinv);
  bt_p256_fe_mul(ax, p->x, zinv2);
  bt_p256_fe_mul(ay, p->y, zinv3);
  bt_p256_fe_from_mont(px, ax);
  bt_p256_fe_from_mont(py, ay);
  bt_p256_to_be(out_xy, px);
  bt_p256_to_be(out_xy + 32, py);
  bt_wipe(zinv, sizeof zinv); bt_wipe(zinv2, sizeof zinv2); bt_wipe(zinv3, sizeof zinv3);
  bt_wipe(ax, sizeof ax); bt_wipe(ay, sizeof ay);
  bt_wipe(px, sizeof px); bt_wipe(py, sizeof py);
  return true;
}

static inline bool bt_p256_pt_from_be(struct bt_p256_pt *out, const uint8_t xy[64])
{
  uint32_t px[8], py[8];
  bt_p256_from_be(px, xy);
  bt_p256_from_be(py, xy + 32);
  if (!bt_p256_lt_mask(px, kBtP256P) || !bt_p256_lt_mask(py, kBtP256P)) {
    bt_wipe(px, sizeof px); bt_wipe(py, sizeof py);
    return false;
  }
  bt_p256_fe mx, my, y2, rhs, diff;
  bt_p256_fe_to_mont(mx, px);
  bt_p256_fe_to_mont(my, py);
  bt_p256_fe_sqr(y2, my);
  bt_p256_rhs(rhs, mx);
  bt_p256_fe_sub(diff, y2, rhs);
  bool on_curve = bt_p256_is_zero(diff) != 0;
  if (on_curve) bt_p256_pt_from_affine(out, mx, my);
  bt_wipe(px, sizeof px); bt_wipe(py, sizeof py);
  bt_wipe(mx, sizeof mx); bt_wipe(my, sizeof my);
  return on_curve;
}

static inline bool bt_p256_scalar_valid_be(const uint8_t priv_be[32], bt_p256_sc sc_out)
{
  bt_p256_sc sc;
  bt_p256_from_be(sc, priv_be);
  bool ok = (bt_p256_is_zero(sc) == 0) && (bt_p256_lt_mask(sc, kBtP256R) != 0);
  if (ok && sc_out) bt_p256_copy(sc_out, sc);
  bt_wipe(sc, sizeof sc);
  return ok;
}

/* Compute uncompressed affine public key (PKx_be || PKy_be) = priv_be * G. */
static inline bool bt_p256_public_from_private(const uint8_t priv_be[32], uint8_t pub_xy_be[64])
{
  bt_p256_sc sc;
  if (!bt_p256_scalar_valid_be(priv_be, sc)) return false;
  struct bt_p256_pt g, pub;
  bool ok = bt_p256_pt_from_be(&g, kBtP256GeneratorBe);
  if (ok) {
    bt_p256_pt_mul(&pub, sc, &g);
    ok = bt_p256_pt_to_be(pub_xy_be, &pub);
  }
  bt_wipe(sc, sizeof sc);
  bt_wipe(&pub, sizeof pub);
  return ok;
}

/* Validate peer public key on P-256 curve and compute 32-byte big-endian ECDH DHKey (affine X of priv * peer). */
static inline bool bt_p256_dhkey(const uint8_t priv_be[32], const uint8_t peer_xy_be[64], uint8_t dhkey_be[32])
{
  bt_p256_sc sc;
  struct bt_p256_pt peer, shared;
  uint8_t shared_xy[64];
  if (!bt_p256_scalar_valid_be(priv_be, sc)) return false;
  if (!bt_p256_pt_from_be(&peer, peer_xy_be)) {
    bt_wipe(sc, sizeof sc);
    return false;
  }
  bt_p256_pt_mul(&shared, sc, &peer);
  bool ok = bt_p256_pt_to_be(shared_xy, &shared);
  if (ok) memcpy(dhkey_be, shared_xy, 32);
  bt_wipe(sc, sizeof sc);
  bt_wipe(&peer, sizeof peer);
  bt_wipe(&shared, sizeof shared);
  bt_wipe(shared_xy, sizeof shared_xy);
  return ok;
}

#endif /* ERHAI_BT_P256_H */
