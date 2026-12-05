/* Criptografía de LirioOS, escrita desde cero y sin biblioteca: SHA-256, HMAC, AES-128, AES-GCM y X25519.
 * Lo justo para TLS 1.2 (ECDHE con curva 25519 + AES-128-GCM). Código compacto, sin tablas grandes
 * (la caja S de AES se calcula al arrancar). No está pensado para ir rápido: está pensado para ser sencillo de revisar.
 * Aviso: no se ha endurecido contra ataques de canal lateral (tiempos, caché). */

#ifndef LIRIO_CRYPTO_H
#define LIRIO_CRYPTO_H

static void cr_copy(void *d, const void *s, u32 n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; }
static void cr_zero(void *d, u32 n) { volatile u8 *a = d; while (n--) *a++ = 0; }
static void cr_xor(u8 *d, const u8 *s, u32 n) { while (n--) *d++ ^= *s++; }
static int cr_equal(const u8 *a, const u8 *b, u32 n)           /* comparación en tiempo constante */
{
    u8 r = 0;
    while (n--) r |= (u8)(*a++ ^ *b++);
    return r == 0;
}

/* ---------- SHA-256 ---------- */

struct sha256 { u32 h[8]; u32 len_lo, len_hi; u8 buf[64]; u32 n; };

static const u32 sha_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_init(struct sha256 *c)
{
    static const u32 iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    for (u32 i = 0; i < 8; i++) c->h[i] = iv[i];
    c->len_lo = c->len_hi = c->n = 0;
}

static void sha256_block(struct sha256 *c, const u8 *p)
{
    u32 w[64], a, b, cc, d, e, f, g, h;
    for (u32 i = 0; i < 16; i++) w[i] = ((u32)p[4 * i] << 24) | ((u32)p[4 * i + 1] << 16) | ((u32)p[4 * i + 2] << 8) | p[4 * i + 3];
    for (u32 i = 16; i < 64; i++) {
        u32 s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3]; e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
    for (u32 i = 0; i < 64; i++) {
        u32 t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + sha_k[i] + w[i];
        u32 t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha256_update(struct sha256 *c, const u8 *p, u32 n)
{
    u32 old = c->len_lo;
    c->len_lo += n;
    if (c->len_lo < old) c->len_hi++;
    while (n) {
        u32 t = 64 - c->n;
        if (t > n) t = n;
        cr_copy(c->buf + c->n, p, t);
        c->n += t; p += t; n -= t;
        if (c->n == 64) { sha256_block(c, c->buf); c->n = 0; }
    }
}

static void sha256_final(struct sha256 *c, u8 *out)
{
    u32 lo = c->len_lo, hi = c->len_hi;
    u8 pad = 0x80, z = 0;
    sha256_update(c, &pad, 1);
    while (c->n != 56) sha256_update(c, &z, 1);
    u32 bits_hi = (hi << 3) | (lo >> 29), bits_lo = lo << 3;
    u8 l[8] = { (u8)(bits_hi >> 24), (u8)(bits_hi >> 16), (u8)(bits_hi >> 8), (u8)bits_hi, (u8)(bits_lo >> 24), (u8)(bits_lo >> 16), (u8)(bits_lo >> 8), (u8)bits_lo };
    sha256_update(c, l, 8);
    for (u32 i = 0; i < 8; i++) { out[4 * i] = (u8)(c->h[i] >> 24); out[4 * i + 1] = (u8)(c->h[i] >> 16); out[4 * i + 2] = (u8)(c->h[i] >> 8); out[4 * i + 3] = (u8)c->h[i]; }
}

static void sha256(const u8 *p, u32 n, u8 *out) { struct sha256 c; sha256_init(&c); sha256_update(&c, p, n); sha256_final(&c, out); }

/* ---------- HMAC-SHA256 y PRF de TLS 1.2 ---------- */

static void hmac256_2(const u8 *key, u32 kn, const u8 *a, u32 an, const u8 *b, u32 bn, u8 *out)
{
    u8 k[64], ip[64], op[64], inner[32];
    struct sha256 c;
    for (u32 i = 0; i < 64; i++) k[i] = 0;
    if (kn > 64) sha256(key, kn, k); else cr_copy(k, key, kn);
    for (u32 i = 0; i < 64; i++) { ip[i] = k[i] ^ 0x36; op[i] = k[i] ^ 0x5c; }
    sha256_init(&c); sha256_update(&c, ip, 64); sha256_update(&c, a, an); if (bn) sha256_update(&c, b, bn); sha256_final(&c, inner);
    sha256_init(&c); sha256_update(&c, op, 64); sha256_update(&c, inner, 32); sha256_final(&c, out);
}

/* PRF(secret, label, seed) = P_SHA256(secret, label + seed): rellena out con n bytes */
static void tls_prf(const u8 *secret, u32 sn, const char *label, const u8 *seed, u32 seedn, u8 *out, u32 n)
{
    u8 ls[96], a[32], t[32];
    u32 ln = 0;
    while (label[ln]) { ls[ln] = (u8)label[ln]; ln++; }
    if (ln + seedn > sizeof(ls)) return;
    cr_copy(ls + ln, seed, seedn);
    ln += seedn;
    hmac256_2(secret, sn, ls, ln, 0, 0, a);                       /* A(1) */
    while (n) {
        hmac256_2(secret, sn, a, 32, ls, ln, t);
        u32 k = n < 32 ? n : 32;
        cr_copy(out, t, k);
        out += k; n -= k;
        hmac256_2(secret, sn, a, 32, 0, 0, a);                    /* A(i+1) */
    }
}

/* ---------- AES-128 (solo cifrar) ---------- */

static u8 aes_sbox[256];
static int aes_ready;

static u8 aes_xt(u8 x) { return (u8)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }

static void aes_init(void)
{
    if (aes_ready) return;
    u8 p = 1, q = 1;
    do {                                                          /* recorre el grupo multiplicativo de GF(2^8) */
        p = (u8)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1b : 0));         /* p *= 3 */
        q ^= (u8)(q << 1); q ^= (u8)(q << 2); q ^= (u8)(q << 4); if (q & 0x80) q ^= 0x09;   /* q /= 3 */
        u8 x = (u8)(q ^ ((q << 1) | (q >> 7)) ^ ((q << 2) | (q >> 6)) ^ ((q << 3) | (q >> 5)) ^ ((q << 4) | (q >> 4)));
        aes_sbox[p] = (u8)(x ^ 0x63);
    } while (p != 1);
    aes_sbox[0] = 0x63;
    aes_ready = 1;
}

struct aes128 { u8 rk[176]; };

static void aes128_key(struct aes128 *a, const u8 *key)
{
    aes_init();
    cr_copy(a->rk, key, 16);
    u8 rc = 1;
    for (u32 i = 16; i < 176; i += 4) {
        u8 t[4];
        cr_copy(t, a->rk + i - 4, 4);
        if (i % 16 == 0) {
            u8 x = t[0];
            t[0] = (u8)(aes_sbox[t[1]] ^ rc); t[1] = aes_sbox[t[2]]; t[2] = aes_sbox[t[3]]; t[3] = aes_sbox[x];
            rc = aes_xt(rc);
        }
        for (u32 k = 0; k < 4; k++) a->rk[i + k] = (u8)(a->rk[i - 16 + k] ^ t[k]);
    }
}

static void aes128_enc(const struct aes128 *a, const u8 *in, u8 *out)
{
    u8 s[16];
    for (u32 i = 0; i < 16; i++) s[i] = (u8)(in[i] ^ a->rk[i]);
    for (u32 r = 1; r <= 10; r++) {
        u8 t[16];
        for (u32 i = 0; i < 16; i++) t[i] = aes_sbox[s[i]];
        /* ShiftRows (los bytes van por columnas: s[4*c + f]) */
        u8 u[16];
        for (u32 c = 0; c < 4; c++) for (u32 f = 0; f < 4; f++) u[4 * c + f] = t[4 * ((c + f) & 3) + f];
        if (r < 10) {
            for (u32 c = 0; c < 4; c++) {
                u8 *col = u + 4 * c, a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3], all = (u8)(a0 ^ a1 ^ a2 ^ a3);
                col[0] = (u8)(a0 ^ all ^ aes_xt((u8)(a0 ^ a1)));
                col[1] = (u8)(a1 ^ all ^ aes_xt((u8)(a1 ^ a2)));
                col[2] = (u8)(a2 ^ all ^ aes_xt((u8)(a2 ^ a3)));
                col[3] = (u8)(a3 ^ all ^ aes_xt((u8)(a3 ^ a0)));
            }
        }
        for (u32 i = 0; i < 16; i++) s[i] = (u8)(u[i] ^ a->rk[16 * r + i]);
    }
    cr_copy(out, s, 16);
}

/* ---------- AES-128-GCM ---------- */

static void gf128_mul(u8 *x, const u8 *h)                         /* x = x * h en GF(2^128) (bit a bit) */
{
    u8 z[16], v[16];
    for (u32 i = 0; i < 16; i++) z[i] = 0;
    cr_copy(v, h, 16);
    for (u32 i = 0; i < 128; i++) {
        if (x[i >> 3] & (0x80 >> (i & 7))) cr_xor(z, v, 16);
        u8 lsb = v[15] & 1;
        for (int k = 15; k > 0; k--) v[k] = (u8)((v[k] >> 1) | (v[k - 1] << 7));
        v[0] >>= 1;
        if (lsb) v[0] ^= 0xe1;
    }
    cr_copy(x, z, 16);
}

static void ghash_upd(u8 *y, const u8 *h, const u8 *d, u32 n)     /* mete d (relleno con ceros) en el acumulador y */
{
    while (n) {
        u32 k = n < 16 ? n : 16;
        cr_xor(y, d, k);
        gf128_mul(y, h);
        d += k; n -= k;
    }
}

static void gcm_ctr(const struct aes128 *a, const u8 *iv12, u32 ctr0, const u8 *in, u8 *out, u32 n)
{
    u8 cb[16], ks[16];
    cr_copy(cb, iv12, 12);
    u32 ctr = ctr0;
    while (n) {
        cb[12] = (u8)(ctr >> 24); cb[13] = (u8)(ctr >> 16); cb[14] = (u8)(ctr >> 8); cb[15] = (u8)ctr;
        aes128_enc(a, cb, ks);
        u32 k = n < 16 ? n : 16;
        for (u32 i = 0; i < k; i++) out[i] = (u8)(in[i] ^ ks[i]);
        in += k; out += k; n -= k; ctr++;
    }
}

static void gcm_tag(const struct aes128 *a, const u8 *iv12, const u8 *aad, u32 an, const u8 *ct, u32 cn, u8 *tag)
{
    u8 h[16], y[16], lens[16], j0[16], e[16];
    for (u32 i = 0; i < 16; i++) { h[i] = 0; y[i] = 0; }
    aes128_enc(a, h, h);
    ghash_upd(y, h, aad, an);
    ghash_upd(y, h, ct, cn);
    u32 ab = an * 8, cb = cn * 8;
    for (u32 i = 0; i < 16; i++) lens[i] = 0;
    lens[4] = (u8)(ab >> 24); lens[5] = (u8)(ab >> 16); lens[6] = (u8)(ab >> 8); lens[7] = (u8)ab;
    lens[12] = (u8)(cb >> 24); lens[13] = (u8)(cb >> 16); lens[14] = (u8)(cb >> 8); lens[15] = (u8)cb;
    ghash_upd(y, h, lens, 16);
    cr_copy(j0, iv12, 12); j0[12] = 0; j0[13] = 0; j0[14] = 0; j0[15] = 1;
    aes128_enc(a, j0, e);
    for (u32 i = 0; i < 16; i++) tag[i] = (u8)(y[i] ^ e[i]);
}

/* Cifra: out = texto cifrado (n bytes) y tag (16). 'in' y 'out' pueden ser el mismo búfer. */
static void gcm_seal(const struct aes128 *a, const u8 *iv12, const u8 *aad, u32 an, const u8 *in, u8 *out, u32 n, u8 *tag)
{
    gcm_ctr(a, iv12, 2, in, out, n);
    gcm_tag(a, iv12, aad, an, out, n, tag);
}

/* Descifra comprobando la etiqueta. 1 = bien, 0 = el mensaje no es auténtico (out queda sin usar). */
static int gcm_open(const struct aes128 *a, const u8 *iv12, const u8 *aad, u32 an, const u8 *in, u8 *out, u32 n, const u8 *tag)
{
    u8 t[16];
    gcm_tag(a, iv12, aad, an, in, n, t);
    if (!cr_equal(t, tag, 16)) return 0;
    gcm_ctr(a, iv12, 2, in, out, n);
    return 1;
}

/* ---------- X25519 (según TweetNaCl) ---------- */

typedef long long i64;
typedef i64 gf[16];

static void gf_car(gf o)
{
    for (int i = 0; i < 16; i++) {
        o[i] += (1LL << 16);
        i64 c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * 65536;
    }
}

static void gf_sel(gf p, gf q, int b)
{
    i64 c = ~((i64)b - 1);
    for (int i = 0; i < 16; i++) { i64 t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}

static void gf_pack(u8 *o, const gf n)
{
    gf m, t;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    gf_car(t); gf_car(t); gf_car(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        gf_sel(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) { o[2 * i] = (u8)(t[i] & 0xff); o[2 * i + 1] = (u8)(t[i] >> 8); }
}

static void gf_unpack(gf o, const u8 *n)
{
    for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((i64)n[2 * i + 1] << 8);
    o[15] &= 0x7fff;
}

static void gf_add(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void gf_sub(gf o, const gf a, const gf b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }

static void gf_mul(gf o, const gf a, const gf b)
{
    i64 t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    gf_car(o); gf_car(o);
}

static void gf_inv(gf o, const gf in)
{
    gf c;
    for (int a = 0; a < 16; a++) c[a] = in[a];
    for (int a = 253; a >= 0; a--) { gf_mul(c, c, c); if (a != 2 && a != 4) gf_mul(c, c, in); }
    for (int a = 0; a < 16; a++) o[a] = c[a];
}

/* q = n * p (n = escalar de 32 bytes, p = punto de 32 bytes). Con p = 9 se obtiene la clave pública. */
static void x25519(u8 *q, const u8 *n, const u8 *p)
{
    static const gf c121665 = { 0xDB41, 1 };
    u8 z[32];
    i64 x[80];
    gf a, b, c, d, e, f;
    for (int i = 0; i < 31; i++) z[i] = n[i];
    z[31] = (u8)((n[31] & 127) | 64);
    z[0] &= 248;
    gf_unpack(x, p);
    for (int i = 0; i < 16; i++) { b[i] = x[i]; d[i] = a[i] = c[i] = 0; }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        gf_sel(a, b, r); gf_sel(c, d, r);
        gf_add(e, a, c); gf_sub(a, a, c); gf_add(c, b, d); gf_sub(b, b, d);
        gf_mul(d, e, e); gf_mul(f, a, a); gf_mul(a, c, a); gf_mul(c, b, e);
        gf_add(e, a, c); gf_sub(a, a, c); gf_mul(b, a, a); gf_sub(c, d, f);
        gf_mul(a, c, c121665); gf_add(a, a, d); gf_mul(c, c, a);
        gf_mul(a, d, f); gf_mul(d, b, x); gf_mul(b, e, e);
        gf_sel(a, b, r); gf_sel(c, d, r);
    }
    for (int i = 0; i < 16; i++) { x[i + 16] = a[i]; x[i + 32] = c[i]; x[i + 48] = b[i]; x[i + 64] = d[i]; }
    gf_inv(x + 32, x + 32);
    gf_mul(x + 16, x + 16, x + 32);
    gf_pack(q, x + 16);
    cr_zero(z, 32);
}

/* ---------- Números aleatorios ----------
 * La fuente es floja (contador de ciclos, reloj, direcciones de memoria y lo que el sistema vaya mezclando).
 * Sirve para que dos arranques no repitan claves, pero no es entropía de calidad criptográfica de verdad. */

static u8 rng_state[32];
static u32 rng_counter;

static void rng_mix(const u8 *extra, u32 n)
{
    struct sha256 c;
    sha256_init(&c);
    sha256_update(&c, rng_state, 32);
    if (n) sha256_update(&c, extra, n);
    sha256_final(&c, rng_state);
}

static void rng_bytes(u8 *out, u32 n)
{
    u32 t[4];
#ifdef LIRIO_HOST
    t[0] = (u32)(unsigned long)out; t[1] = ticks;
#else
    u32 lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    t[0] = lo; t[1] = hi;
#endif
    t[2] = ticks; t[3] = ++rng_counter;
    rng_mix((const u8 *)t, sizeof(t));
    while (n) {
        u8 blk[32];
        u8 cb[5] = { 'R', (u8)rng_counter, (u8)(rng_counter >> 8), (u8)(rng_counter >> 16), (u8)(rng_counter >> 24) };
        rng_counter++;
        struct sha256 c;
        sha256_init(&c); sha256_update(&c, rng_state, 32); sha256_update(&c, cb, 5); sha256_final(&c, blk);
        u32 k = n < 32 ? n : 32;
        cr_copy(out, blk, k);
        out += k; n -= k;
    }
    rng_mix(0, 0);
}

#endif
