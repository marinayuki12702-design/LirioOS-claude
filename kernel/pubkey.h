/* Criptografía de clave pública de LirioOS (escrita desde cero): SHA-384/512, aritmética de enteros grandes
 * (Montgomery), firmas RSA (PKCS#1 v1.5 y PSS) y ECDSA con P-256 y P-384. Solo VERIFICA firmas (datos públicos),
 * así que no se ha endurecido contra ataques de tiempos. Necesita crypto.h antes. */

#ifndef LIRIO_PUBKEY_H
#define LIRIO_PUBKEY_H

typedef unsigned long long pk_u64;

/* ---------- SHA-384 / SHA-512 ---------- */

struct sha512 { pk_u64 h[8]; pk_u64 len; u8 buf[128]; u32 n; int bits; };

static const pk_u64 sha512_k[80] = {
    0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL, 0xb5c0fbcfec4d3b2fULL,
    0xe9b5dba58189dbbcULL, 0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
    0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL, 0xd807aa98a3030242ULL,
    0x12835b0145706fbeULL, 0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL, 0x9bdc06a725c71235ULL,
    0xc19bf174cf692694ULL, 0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
    0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL, 0x2de92c6f592b0275ULL,
    0x4a7484aa6ea6e483ULL, 0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL, 0xb00327c898fb213fULL,
    0xbf597fc7beef0ee4ULL, 0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
    0x06ca6351e003826fULL, 0x142929670a0e6e70ULL, 0x27b70a8546d22ffcULL,
    0x2e1b21385c26c926ULL, 0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
    0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL, 0x81c2c92e47edaee6ULL,
    0x92722c851482353bULL, 0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
    0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL, 0xd192e819d6ef5218ULL,
    0xd69906245565a910ULL, 0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL, 0x2748774cdf8eeb99ULL,
    0x34b0bcb5e19b48a8ULL, 0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
    0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL, 0x748f82ee5defb2fcULL,
    0x78a5636f43172f60ULL, 0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL, 0xbef9a3f7b2c67915ULL,
    0xc67178f2e372532bULL, 0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
    0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL, 0x06f067aa72176fbaULL,
    0x0a637dc5a2c898a6ULL, 0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
    0x28db77f523047d84ULL, 0x32caab7b40c72493ULL, 0x3c9ebe0a15c9bebcULL,
    0x431d67c49c100d4cULL, 0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
    0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL
};

#define R64(x, n) (((x) >> (n)) | ((x) << (64 - (n))))

static void sha512_init(struct sha512 *c, int bits)
{
    static const pk_u64 i512[8] = { 0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL, 0x3c6ef372fe94f82bULL,
        0xa54ff53a5f1d36f1ULL, 0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
        0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL };
    static const pk_u64 i384[8] = { 0xcbbb9d5dc1059ed8ULL, 0x629a292a367cd507ULL, 0x9159015a3070dd17ULL,
    0x152fecd8f70e5939ULL, 0x67332667ffc00b31ULL, 0x8eb44a8768581511ULL,
    0xdb0c2e0d64f98fa7ULL, 0x47b5481dbefa4fa4ULL };
    for (int i = 0; i < 8; i++) c->h[i] = bits == 384 ? i384[i] : i512[i];
    c->len = 0; c->n = 0; c->bits = bits;
}

static void sha512_block(struct sha512 *c, const u8 *p)
{
    pk_u64 w[80], a, b, cc, d, e, f, g, h;
    for (int i = 0; i < 16; i++) {
        w[i] = 0;
        for (int j = 0; j < 8; j++) w[i] = (w[i] << 8) | p[8 * i + j];
    }
    for (int i = 16; i < 80; i++) {
        pk_u64 s0 = R64(w[i - 15], 1) ^ R64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        pk_u64 s1 = R64(w[i - 2], 19) ^ R64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (int i = 0; i < 80; i++) {
        pk_u64 S1 = R64(e, 14) ^ R64(e, 18) ^ R64(e, 41), ch = (e & f) ^ (~e & g);
        pk_u64 t1 = h + S1 + ch + sha512_k[i] + w[i];
        pk_u64 S0 = R64(a, 28) ^ R64(a, 34) ^ R64(a, 39), mj = (a & b) ^ (a & cc) ^ (b & cc);
        pk_u64 t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha512_update(struct sha512 *c, const u8 *p, u32 n)
{
    c->len += n;
    while (n) {
        u32 k = 128 - c->n;
        if (k > n) k = n;
        cr_copy(c->buf + c->n, p, k);
        c->n += k; p += k; n -= k;
        if (c->n == 128) { sha512_block(c, c->buf); c->n = 0; }
    }
}

static void sha512_final(struct sha512 *c, u8 *out)
{
    pk_u64 bits = c->len * 8;
    c->buf[c->n++] = 0x80;
    if (c->n > 112) { while (c->n < 128) c->buf[c->n++] = 0; sha512_block(c, c->buf); c->n = 0; }
    while (c->n < 120) c->buf[c->n++] = 0;
    for (int i = 0; i < 8; i++) c->buf[120 + i] = (u8)(bits >> (56 - 8 * i));
    sha512_block(c, c->buf);
    u32 words = c->bits == 384 ? 6 : 8;
    for (u32 i = 0; i < words; i++)
        for (int j = 0; j < 8; j++) out[8 * i + j] = (u8)(c->h[i] >> (56 - 8 * j));
}

/* hash de 256, 384 o 512 bits; devuelve el largo del resultado en bytes (0 si no se conoce) */
static u32 pk_hash(int bits, const u8 *m, u32 n, u8 *out)
{
    if (bits == 256) { sha256(m, n, out); return 32; }
    if (bits == 384 || bits == 512) { struct sha512 c; sha512_init(&c, bits); sha512_update(&c, m, n); sha512_final(&c, out); return (u32)bits / 8; }
    return 0;
}

/* ---------- Enteros grandes (Montgomery, palabras de 32 bits, hasta 4096 bits) ---------- */

#define BN_MAX 130

struct mont { u32 n[BN_MAX], rr[BN_MAX]; u32 len, ninv; };

static void bn_zero(u32 *a, u32 l) { for (u32 i = 0; i < l; i++) a[i] = 0; }
static void bn_copy(u32 *d, const u32 *s, u32 l) { for (u32 i = 0; i < l; i++) d[i] = s[i]; }

static int bn_cmp(const u32 *a, const u32 *b, u32 l)
{
    for (u32 i = l; i-- > 0;) { if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1; }
    return 0;
}

static u32 bn_sub(u32 *r, const u32 *a, const u32 *b, u32 l)          /* r = a - b, devuelve el préstamo */
{
    u32 br = 0;
    for (u32 i = 0; i < l; i++) {
        pk_u64 d = (pk_u64)a[i] - b[i] - br;
        r[i] = (u32)d; br = (u32)(d >> 63);
    }
    return br;
}

static void bn_from_bytes(u32 *a, u32 l, const u8 *b, u32 n)            /* big-endian -> palabras (n <= 4*l) */
{
    bn_zero(a, l);
    for (u32 i = 0; i < n; i++) a[(n - 1 - i) / 4] |= (u32)b[i] << (8 * ((n - 1 - i) % 4));
}

static void bn_to_bytes(u8 *b, u32 n, const u32 *a)
{
    for (u32 i = 0; i < n; i++) b[n - 1 - i] = (u8)(a[i / 4] >> (8 * (i % 4)));
}

/* Prepara el módulo (big-endian). 0 si no vale (par, vacío o demasiado grande). */
static int mont_setup(struct mont *m, const u8 *nb, u32 nn)
{
    while (nn && nb[0] == 0) { nb++; nn--; }
    if (!nn || nn > 4 * (BN_MAX - 2)) return 0;
    m->len = (nn + 3) / 4;
    bn_from_bytes(m->n, m->len, nb, nn);
    if (!(m->n[0] & 1)) return 0;
    u32 x = m->n[0];
    for (int i = 0; i < 5; i++) x *= 2 - m->n[0] * x;
    m->ninv = (u32)0 - x;
    u32 L = m->len;
    bn_zero(m->rr, L);
    m->rr[0] = 1;                                                      /* se duplica 64*L veces: 2^(64L) mod n = R^2 mod n */
    for (u32 i = 0; i < 64 * L; i++) {
        u32 carry = 0;
        for (u32 j = 0; j < L; j++) { u32 nc = m->rr[j] >> 31; m->rr[j] = (m->rr[j] << 1) | carry; carry = nc; }
        if (carry || bn_cmp(m->rr, m->n, L) >= 0) bn_sub(m->rr, m->rr, m->n, L);
    }
    return 1;
}

static void mont_mul(const struct mont *m, u32 *r, const u32 *a, const u32 *b)
{
    u32 L = m->len, t[BN_MAX + 2];
    for (u32 i = 0; i < L + 2; i++) t[i] = 0;
    for (u32 i = 0; i < L; i++) {
        pk_u64 c = 0, s;
        u32 bi = b[i];
        for (u32 j = 0; j < L; j++) { s = (pk_u64)t[j] + (pk_u64)a[j] * bi + c; t[j] = (u32)s; c = s >> 32; }
        s = (pk_u64)t[L] + c; t[L] = (u32)s; t[L + 1] = (u32)(s >> 32);
        u32 mq = t[0] * m->ninv;
        c = ((pk_u64)t[0] + (pk_u64)m->n[0] * mq) >> 32;
        for (u32 j = 1; j < L; j++) { s = (pk_u64)t[j] + (pk_u64)m->n[j] * mq + c; t[j - 1] = (u32)s; c = s >> 32; }
        s = (pk_u64)t[L] + c; t[L - 1] = (u32)s; t[L] = t[L + 1] + (u32)(s >> 32);
    }
    if (t[L] || bn_cmp(t, m->n, L) >= 0) bn_sub(t, t, m->n, L);
    bn_copy(r, t, L);
}

static void mont_to(const struct mont *m, u32 *r, const u32 *a) { mont_mul(m, r, a, m->rr); }
static void mont_from(const struct mont *m, u32 *r, const u32 *a)
{
    u32 one[BN_MAX];
    bn_zero(one, m->len); one[0] = 1;
    mont_mul(m, r, a, one);
}

/* r = base^exp mod n  (base y resultado en forma normal; exp en bytes big-endian) */
static void mont_exp(const struct mont *m, u32 *r, const u32 *base, const u8 *exp, u32 en)
{
    u32 L = m->len, acc[BN_MAX], bm[BN_MAX], one[BN_MAX];
    bn_zero(one, L); one[0] = 1;
    mont_to(m, bm, base);
    mont_mul(m, acc, m->rr, one);                                      /* 1 en forma Montgomery */
    for (u32 i = 0; i < en; i++)
        for (int b = 7; b >= 0; b--) {
            mont_mul(m, acc, acc, acc);
            if ((exp[i] >> b) & 1) mont_mul(m, acc, acc, bm);
        }
    mont_from(m, r, acc);
}

/* ---------- RSA ---------- */

static const u8 rsa_di256[19] = { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };
static const u8 rsa_di384[19] = { 0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30 };
static const u8 rsa_di512[19] = { 0x30, 0x51, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03, 0x05, 0x00, 0x04, 0x40 };

static struct mont pk_m;
static u8 pk_em[520];

/* s^e mod n -> pk_em (k bytes). 0 si los datos no valen. */
static int rsa_public(const u8 *nb, u32 nn, const u8 *eb, u32 en, const u8 *sig, u32 sn, u32 *k_out)
{
    u32 s[BN_MAX], r[BN_MAX];
    while (nn && nb[0] == 0) { nb++; nn--; }
    if (nn < 128 || nn > 512 || !mont_setup(&pk_m, nb, nn)) return 0;       /* 1024..4096 bits */
    if (sn != nn) return 0;
    while (en && eb[0] == 0) { eb++; en--; }
    if (!en || en > 4 || (en == 1 && eb[0] < 3)) return 0;
    bn_from_bytes(s, pk_m.len, sig, sn);
    if (bn_cmp(s, pk_m.n, pk_m.len) >= 0) return 0;
    mont_exp(&pk_m, r, s, eb, en);
    bn_to_bytes(pk_em, nn, r);
    *k_out = nn;
    return 1;
}

static int rsa_verify_pkcs1(const u8 *nb, u32 nn, const u8 *eb, u32 en, int hbits, const u8 *msg, u32 mn, const u8 *sig, u32 sn)
{
    u8 h[64];
    u32 k, hl = pk_hash(hbits, msg, mn, h);
    const u8 *di = hbits == 256 ? rsa_di256 : hbits == 384 ? rsa_di384 : rsa_di512;
    if (!hl || !rsa_public(nb, nn, eb, en, sig, sn, &k)) return 0;
    u32 tl = 19 + hl;
    if (k < tl + 11) return 0;
    u32 ps = k - 3 - tl;
    if (pk_em[0] != 0 || pk_em[1] != 1) return 0;
    for (u32 i = 0; i < ps; i++) if (pk_em[2 + i] != 0xFF) return 0;
    if (pk_em[2 + ps] != 0) return 0;
    for (u32 i = 0; i < 19; i++) if (pk_em[3 + ps + i] != di[i]) return 0;
    return cr_equal(pk_em + 3 + ps + 19, h, hl);
}

static void mgf1(int hbits, const u8 *seed, u32 sn, u8 *out, u32 n)
{
    u8 buf[64 + 4], h[64];
    u32 hl = (u32)hbits / 8;
    for (u32 c = 0, o = 0; o < n; c++) {
        cr_copy(buf, seed, sn);
        buf[sn] = (u8)(c >> 24); buf[sn + 1] = (u8)(c >> 16); buf[sn + 2] = (u8)(c >> 8); buf[sn + 3] = (u8)c;
        pk_hash(hbits, buf, sn + 4, h);
        for (u32 i = 0; i < hl && o < n; i++) out[o++] = h[i];
    }
}

/* RSASSA-PSS con MGF1 del mismo hash y sal del tamaño del hash (lo que usa TLS 1.2 / 1.3) */
static int rsa_verify_pss(const u8 *nb, u32 nn, const u8 *eb, u32 en, int hbits, const u8 *msg, u32 mn, const u8 *sig, u32 sn)
{
    u8 mh[64], hh[64], db[520], m2[8 + 64 + 64];
    u32 k, hl = pk_hash(hbits, msg, mn, mh);
    if (!hl || !rsa_public(nb, nn, eb, en, sig, sn, &k)) return 0;
    u32 modbits = 8 * k;
    { const u8 *q = nb; while (*q == 0) q++; u8 top = *q; int z = 0; while (z < 8 && !((top << z) & 0x80)) z++; modbits -= (u32)z; }
    if (k == 0 || k < hl + hl + 2) return 0;
    const u8 *em = pk_em;
    u32 emlen = k;
    if (((modbits - 1) & 7) == 0) { em++; emlen--; }                    /* emBits múltiplo de 8: se pierde el primer byte */
    if (emlen < hl + hl + 2 || em[emlen - 1] != 0xBC) return 0;
    u32 dbl = emlen - hl - 1;
    const u8 *H = em + dbl;
    u32 extra = 8 * emlen - (modbits - 1);
    if (extra && (em[0] >> (8 - extra))) return 0;
    mgf1(hbits, H, hl, db, dbl);
    for (u32 i = 0; i < dbl; i++) db[i] ^= em[i];
    if (extra) db[0] &= (u8)(0xFF >> extra);
    u32 ps = dbl - hl - 1;
    for (u32 i = 0; i < ps; i++) if (db[i]) return 0;
    if (db[ps] != 1) return 0;
    for (int i = 0; i < 8; i++) m2[i] = 0;
    cr_copy(m2 + 8, mh, hl); cr_copy(m2 + 8 + hl, db + ps + 1, hl);
    pk_hash(hbits, m2, 8 + 2 * hl, hh);
    return cr_equal(hh, H, hl);
}

/* ---------- ECDSA (P-256 y P-384, puntos Jacobianos con a = -3) ---------- */

#define EC_MAXL 13                                              /* palabras de una coordenada de P-384 (+1) */

struct curve { u32 size; const char *p, *b, *gx, *gy, *n; };       /* constantes en hexadecimal */

static const struct curve curve_p256 = { 32,
    "ffffffff00000001000000000000000000000000ffffffffffffffffffffffff",
    "5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b",
    "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296",
    "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5",
    "ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551" };
static const struct curve curve_p384 = { 48,
    "fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffeffffffff0000000000000000ffffffff",
    "b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875ac656398d8a2ed19d2a85c8edd3ec2aef",
    "aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a385502f25dbf55296c3a545e3872760ab7",
    "3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c00a60b1ce1d7e819d7a431d7c90ea0e5f",
    "ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf581a0db248b0a77aecec196accc52973" };

static struct mont ec_p, ec_n;
static u32 ec_L, ec_b[EC_MAXL], ec_one[EC_MAXL];               /* b y 1 en forma Montgomery (mod p) */
static u8 ec_pm2[48], ec_nm2[48];                            /* p-2 y n-2 (para inversos) */

static int hexval2(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 0; }
static void hex_bytes(const char *h, u8 *out, u32 n) { for (u32 i = 0; i < n; i++) out[i] = (u8)(hexval2(h[2 * i]) * 16 + hexval2(h[2 * i + 1])); }

static void be_sub2(u8 *x, u32 n) { for (u32 i = n; i-- > 0;) { if (x[i] >= 2) { x[i] -= 2; return; } x[i] = (u8)(x[i] + 254);} }

static int ec_setup(const struct curve *c)
{
    u8 t[48], pb[48], nb[48];
    hex_bytes(c->p, pb, c->size); hex_bytes(c->n, nb, c->size);
    if (!mont_setup(&ec_p, pb, c->size) || !mont_setup(&ec_n, nb, c->size)) return 0;
    ec_L = ec_p.len;
    hex_bytes(c->b, t, c->size);
    { u32 x[EC_MAXL]; bn_from_bytes(x, ec_L, t, c->size); mont_to(&ec_p, ec_b, x); }
    { u32 x[EC_MAXL]; bn_zero(x, ec_L); x[0] = 1; mont_to(&ec_p, ec_one, x); }
    cr_copy(ec_pm2, pb, c->size); cr_copy(ec_nm2, nb, c->size);
    be_sub2(ec_pm2, c->size); be_sub2(ec_nm2, c->size);
    return 1;
}

struct pt { u32 x[EC_MAXL], y[EC_MAXL], z[EC_MAXL]; };          /* forma Montgomery; z = 0 es el infinito */

static void f_add(u32 *r, const u32 *a, const u32 *b)
{
    u32 t[EC_MAXL], L = ec_L;
    u32 carry = 0;
    for (u32 i = 0; i < L; i++) { pk_u64 s = (pk_u64)a[i] + b[i] + carry; t[i] = (u32)s; carry = (u32)(s >> 32); }
    if (carry || bn_cmp(t, ec_p.n, L) >= 0) bn_sub(t, t, ec_p.n, L);
    bn_copy(r, t, L);
}
static void f_sub(u32 *r, const u32 *a, const u32 *b)
{
    u32 t[EC_MAXL], L = ec_L;
    if (bn_sub(t, a, b, L)) {
        u32 carry = 0;
        for (u32 i = 0; i < L; i++) { pk_u64 s = (pk_u64)t[i] + ec_p.n[i] + carry; t[i] = (u32)s; carry = (u32)(s >> 32); }
    }
    bn_copy(r, t, L);
}
static void f_mul(u32 *r, const u32 *a, const u32 *b) { mont_mul(&ec_p, r, a, b); }
static int f_zero(const u32 *a) { for (u32 i = 0; i < ec_L; i++) if (a[i]) return 0; return 1; }

static void pt_double(struct pt *r, const struct pt *p)
{
    u32 delta[EC_MAXL], gamma[EC_MAXL], beta[EC_MAXL], alpha[EC_MAXL], t1[EC_MAXL], t2[EC_MAXL], x3[EC_MAXL], y3[EC_MAXL], z3[EC_MAXL];
    if (f_zero(p->z)) { *r = *p; return; }
    f_mul(delta, p->z, p->z);
    f_mul(gamma, p->y, p->y);
    f_mul(beta, p->x, gamma);
    f_sub(t1, p->x, delta); f_add(t2, p->x, delta); f_mul(alpha, t1, t2);
    f_add(t1, alpha, alpha); f_add(alpha, t1, alpha);                  /* 3 * (x-d)(x+d) */
    f_mul(x3, alpha, alpha);
    f_add(t1, beta, beta); f_add(t1, t1, t1); f_add(t2, t1, t1);       /* t1 = 4 beta, t2 = 8 beta */
    f_sub(x3, x3, t2);
    f_add(t2, p->y, p->z); f_mul(z3, t2, t2); f_sub(z3, z3, gamma); f_sub(z3, z3, delta);
    f_sub(t1, t1, x3); f_mul(y3, alpha, t1);
    f_mul(t2, gamma, gamma); f_add(t2, t2, t2); f_add(t2, t2, t2); f_add(t2, t2, t2);   /* 8 gamma^2 */
    f_sub(y3, y3, t2);
    bn_copy(r->x, x3, ec_L); bn_copy(r->y, y3, ec_L); bn_copy(r->z, z3, ec_L);
}

static void pt_add(struct pt *r, const struct pt *p, const struct pt *q)
{
    u32 z1z1[EC_MAXL], z2z2[EC_MAXL], u1[EC_MAXL], u2[EC_MAXL], s1[EC_MAXL], s2[EC_MAXL], h[EC_MAXL], i[EC_MAXL], j[EC_MAXL], rr[EC_MAXL], v[EC_MAXL], t[EC_MAXL];
    u32 x3[EC_MAXL], y3[EC_MAXL], z3[EC_MAXL];
    if (f_zero(p->z)) { *r = *q; return; }
    if (f_zero(q->z)) { *r = *p; return; }
    f_mul(z1z1, p->z, p->z); f_mul(z2z2, q->z, q->z);
    f_mul(u1, p->x, z2z2); f_mul(u2, q->x, z1z1);
    f_mul(t, q->z, z2z2); f_mul(s1, p->y, t);
    f_mul(t, p->z, z1z1); f_mul(s2, q->y, t);
    f_sub(h, u2, u1);
    f_sub(rr, s2, s1);
    if (f_zero(h)) {
        if (f_zero(rr)) { pt_double(r, p); return; }
        bn_zero(r->x, ec_L); bn_zero(r->y, ec_L); bn_zero(r->z, ec_L);   /* P + (-P) = infinito */
        return;
    }
    f_add(t, h, h); f_mul(i, t, t);
    f_mul(j, h, i);
    f_add(rr, rr, rr);
    f_mul(v, u1, i);
    f_mul(x3, rr, rr); f_sub(x3, x3, j); f_sub(x3, x3, v); f_sub(x3, x3, v);
    f_sub(t, v, x3); f_mul(y3, rr, t);
    f_mul(t, s1, j); f_add(t, t, t); f_sub(y3, y3, t);
    f_add(t, p->z, q->z); f_mul(z3, t, t); f_sub(z3, z3, z1z1); f_sub(z3, z3, z2z2); f_mul(z3, z3, h);
    bn_copy(r->x, x3, ec_L); bn_copy(r->y, y3, ec_L); bn_copy(r->z, z3, ec_L);
}

static void f_inv(u32 *r, const u32 *a, u32 size)               /* a^(p-2) en forma Montgomery */
{
    u32 acc[EC_MAXL];
    bn_copy(acc, ec_one, ec_L);
    for (u32 i = 0; i < size; i++)
        for (int b = 7; b >= 0; b--) {
            f_mul(acc, acc, acc);
            if ((ec_pm2[i] >> b) & 1) f_mul(acc, acc, a);
        }
    bn_copy(r, acc, ec_L);
}

/* Lee un entero DER (INTEGER) de p (dentro de end). Deja los bytes sin ceros delante. */
static int der_int(const u8 *p, const u8 *end, const u8 **val, u32 *vn, const u8 **next)
{
    if (p + 2 > end || p[0] != 0x02) return 0;
    u32 l = p[1];
    const u8 *v = p + 2;
    if (l & 0x80) {
        u32 nb = l & 0x7f;
        if (nb == 0 || nb > 2 || p + 2 + nb > end) return 0;
        l = 0; for (u32 i = 0; i < nb; i++) l = (l << 8) | p[2 + i];
        v = p + 2 + nb;
    }
    if (v + l > end || l == 0) return 0;
    if (v[0] & 0x80) return 0;                                   /* negativo */
    while (l > 1 && v[0] == 0) { v++; l--; }
    *val = v; *vn = l; *next = v + l;
    return 1;
}

/* Verifica una firma ECDSA (en DER) de 'msg' con la clave pública q = 04||X||Y. */
static int ecdsa_verify(const struct curve *c, const u8 *q, u32 qn, int hbits, const u8 *msg, u32 mn, const u8 *sig, u32 sn)
{
    static struct pt G, Q, GQ, R;
    u32 L, size = c->size;
    u8 h[64], tmp[48];
    u32 hl = pk_hash(hbits, msg, mn, h);
    if (!hl || qn != 1 + 2 * size || q[0] != 4 || !ec_setup(c)) return 0;
    L = ec_L;
    /* firma: SEQUENCE { INTEGER r, INTEGER s } */
    if (sn < 8 || sig[0] != 0x30) return 0;
    const u8 *sp = sig + 2, *send = sig + sn;
    if (sig[1] & 0x80) { if (sig[1] != 0x81) return 0; sp = sig + 3; if (sn < 3 || sig[2] != sn - 3) return 0; }
    else if (sig[1] != sn - 2) return 0;
    const u8 *rv, *sv, *nx;
    u32 rn, snn;
    if (!der_int(sp, send, &rv, &rn, &nx) || !der_int(nx, send, &sv, &snn, &nx) || nx != send) return 0;
    if (rn > size || snn > size) return 0;
    u32 r[EC_MAXL], s[EC_MAXL], e[EC_MAXL], sinv[EC_MAXL], u1[EC_MAXL], u2[EC_MAXL], t[EC_MAXL], x[EC_MAXL];
    bn_from_bytes(r, L, rv, rn); bn_from_bytes(s, L, sv, snn);
    bn_zero(t, L);
    if (bn_cmp(r, t, L) == 0 || bn_cmp(s, t, L) == 0 || bn_cmp(r, ec_n.n, L) >= 0 || bn_cmp(s, ec_n.n, L) >= 0) return 0;
    /* e = hash (recortado o rellenado a 'size' bytes) mod n */
    { u32 take = hl < size ? hl : size; for (u32 i = 0; i < size; i++) tmp[i] = 0; cr_copy(tmp + (size - take), h, take); }
    bn_from_bytes(e, L, tmp, size);
    if (bn_cmp(e, ec_n.n, L) >= 0) bn_sub(e, e, ec_n.n, L);
    /* s^-1 mod n, u1 = e/s, u2 = r/s */
    mont_exp(&ec_n, sinv, s, ec_nm2, size);
    { u32 a[EC_MAXL]; mont_mul(&ec_n, a, e, sinv); mont_mul(&ec_n, u1, a, ec_n.rr); mont_mul(&ec_n, a, r, sinv); mont_mul(&ec_n, u2, a, ec_n.rr); }
    /* clave pública: en la curva */
    bn_from_bytes(x, L, q + 1, size);
    if (bn_cmp(x, ec_p.n, L) >= 0) return 0;
    mont_to(&ec_p, Q.x, x);
    bn_from_bytes(x, L, q + 1 + size, size);
    if (bn_cmp(x, ec_p.n, L) >= 0) return 0;
    mont_to(&ec_p, Q.y, x);
    bn_copy(Q.z, ec_one, L);
    {   /* y^2 = x^3 - 3x + b */
        u32 y2[EC_MAXL], x3[EC_MAXL], t3[EC_MAXL];
        f_mul(y2, Q.y, Q.y); f_mul(x3, Q.x, Q.x); f_mul(x3, x3, Q.x);
        f_add(t3, Q.x, Q.x); f_add(t3, t3, Q.x);
        f_sub(x3, x3, t3); f_add(x3, x3, ec_b);
        if (bn_cmp(y2, x3, L) != 0) return 0;
    }
    hex_bytes(c->gx, tmp, size); bn_from_bytes(x, L, tmp, size); mont_to(&ec_p, G.x, x);
    hex_bytes(c->gy, tmp, size); bn_from_bytes(x, L, tmp, size); mont_to(&ec_p, G.y, x);
    bn_copy(G.z, ec_one, L);
    pt_add(&GQ, &G, &Q);
    bn_zero(R.x, L); bn_zero(R.y, L); bn_zero(R.z, L);
    u8 b1[48], b2[48];
    bn_to_bytes(b1, size, u1); bn_to_bytes(b2, size, u2);
    for (u32 i = 0; i < size; i++)
        for (int b = 7; b >= 0; b--) {
            pt_double(&R, &R);
            int k = ((b1[i] >> b) & 1) | (((b2[i] >> b) & 1) << 1);
            if (k == 1) pt_add(&R, &R, &G);
            else if (k == 2) pt_add(&R, &R, &Q);
            else if (k == 3) pt_add(&R, &R, &GQ);
        }
    if (f_zero(R.z)) return 0;
    { u32 zi[EC_MAXL], z2[EC_MAXL], ax[EC_MAXL], nx2[EC_MAXL];
      f_inv(zi, R.z, size); f_mul(z2, zi, zi); f_mul(ax, R.x, z2);
      mont_from(&ec_p, nx2, ax);
      if (bn_cmp(nx2, ec_n.n, L) >= 0) bn_sub(nx2, nx2, ec_n.n, L);
      return bn_cmp(nx2, r, L) == 0; }
}

#endif
