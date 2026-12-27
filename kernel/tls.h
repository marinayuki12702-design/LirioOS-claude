/* TLS 1.2 para LirioOS (solo cliente): ECDHE con X25519 y AES-128-GCM, es decir los conjuntos
 *   TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256 (0xC02F) y TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256 (0xC02B).
 * Se verifica el certificado del servidor (cadena hasta una raíz de rootstore.h, fechas, nombre) y la firma del
 * intercambio de claves. Si algo falla, la conexión se corta (salvo que se pida lo contrario con tls_strict = 0).
 * No hay reanudación de sesión, renegociación ni revocación de certificados (CRL/OCSP).
 */

#ifndef LIRIO_TLS_H
#define LIRIO_TLS_H

#include "crypto.h"
#include "pubkey.h"
#include "x509.h"

/* Los cálculos largos (curva 25519) los hace quien incluye este archivo con las interrupciones activas */
#ifndef TLS_HEAVY_BEGIN
#define TLS_HEAVY_BEGIN
#define TLS_HEAVY_END
#endif

/* El transporte lo pone quien usa TLS (en el kernel, TCP; en las pruebas, un socket) */
static int (*tls_tx)(const u8 *d, u32 n);                /* 1 = enviado */
static int (*tls_rx)(u8 *d, u32 max, u32 timeout);       /* >0 bytes, 0 = cerrado, -1 = se acabó el tiempo */

#define TLS_REC_MAX 16640
#define TLS_HB_MAX  20000
#define TLS_TIMEOUT 600

static u8 tls_rec[TLS_REC_MAX + 16];
static u8 tls_app[16400];
static u32 tls_app_off, tls_app_n;
static u8 tls_out[4200 + 64];
static const u8 *tls_pt;
static u32 tls_ptn;

static struct aes128 tls_cw, tls_sw;
static u8 tls_civ[4], tls_siv[4];
static u32 tls_cseq_hi, tls_cseq_lo, tls_sseq_hi, tls_sseq_lo;
static int tls_enc_out, tls_enc_in, tls_eof, tls_open;

static struct sha256 tls_hs, tls_hs_snap;
/* TLS 1.3 */
static int tls_v13, tls_got_ks13;
static u8 tls_ks13[32], tls_civ13[12], tls_siv13[12], tls_chs[32], tls_shs[32];
static u8 tls_master[48], tls_crand[32], tls_srand[32], tls_spub[32];
static u32 tls_suite;
static int tls_got_sh, tls_got_ske, tls_got_done, tls_fin_ok, tls_fin_seen;
static int tls_strict = 1;                              /* 1 = cortar si el certificado no se puede verificar */
static const char *tls_host_name;
static int tls_got_cert, tls_sig_ok;
static u32 tls_cert_err;                                /* 0 = bien; si no, un X_* de x509.h */
static u32 tls_fail_reason;                             /* por qué se cortó la última conexión (X_*) */
static struct pubkey tls_leaf;
static u8 tls_leaf_key[520], tls_leaf_e[8];

/* ensamblador de mensajes de saludo (pueden llegar partidos en varios registros o varios en uno) */
static u8 tls_hdr[4], tls_hb[TLS_HB_MAX];
static u32 tls_hdr_n, tls_body_left, tls_body_n, tls_cur_type, tls_cur_len;

static int tls_get(u8 *d, u32 n, u32 timeout)
{
    while (n) {
        int r = tls_rx(d, n, timeout);
        if (r == 0) tls_eof = 1;
        if (r <= 0) return 0;
        d += r; n -= (u32)r;
    }
    return 1;
}

static void tls_be64(u8 *o, u32 hi, u32 lo)
{
    o[0] = (u8)(hi >> 24); o[1] = (u8)(hi >> 16); o[2] = (u8)(hi >> 8); o[3] = (u8)hi;
    o[4] = (u8)(lo >> 24); o[5] = (u8)(lo >> 16); o[6] = (u8)(lo >> 8); o[7] = (u8)lo;
}

/* Lee un registro. Devuelve su tipo (el contenido queda en tls_pt/tls_ptn) o -1 si falla. */
static int tls_read_record(u32 timeout)
{
    u8 h[5];
    if (!tls_get(h, 5, timeout)) return -1;
    u32 type = h[0], len = ((u32)h[3] << 8) | h[4];
    if (len > TLS_REC_MAX || h[1] != 3) return -1;
    if (!tls_get(tls_rec, len, timeout)) return -1;
    tls_pt = tls_rec; tls_ptn = len;
    if (tls_v13 && tls_enc_in && type == 23) {                                  /* TLS 1.3: el tipo real va dentro */
        if (len < 17) return -1;
        u8 nonce[12];
        cr_copy(nonce, tls_siv13, 12);
        u8 sq[8]; tls_be64(sq, tls_sseq_hi, tls_sseq_lo);
        for (int i = 0; i < 8; i++) nonce[4 + i] ^= sq[i];
        u32 pl = len - 16;
        if (!gcm_open(&tls_sw, nonce, h, 5, tls_rec, tls_rec, pl, tls_rec + pl)) return -1;
        if (++tls_sseq_lo == 0) tls_sseq_hi++;
        while (pl && tls_rec[pl - 1] == 0) pl--;
        if (!pl) return -1;
        tls_pt = tls_rec; tls_ptn = pl - 1;
        return tls_rec[pl - 1];
    }
    if (!tls_v13 && tls_enc_in && type != 20) {
        if (len < 24) return -1;
        u8 iv[12], aad[13];
        cr_copy(iv, tls_siv, 4); cr_copy(iv + 4, tls_rec, 8);
        u32 pl = len - 24;
        tls_be64(aad, tls_sseq_hi, tls_sseq_lo);
        aad[8] = (u8)type; aad[9] = 3; aad[10] = 3; aad[11] = (u8)(pl >> 8); aad[12] = (u8)pl;
        if (!gcm_open(&tls_sw, iv, aad, 13, tls_rec + 8, tls_rec + 8, pl, tls_rec + 8 + pl)) return -1;   /* etiqueta mala */
        if (++tls_sseq_lo == 0) tls_sseq_hi++;
        tls_pt = tls_rec + 8; tls_ptn = pl;
    }
    return (int)type;
}

static int tls_send_rec(u32 type, const u8 *d, u32 n)
{
    if (n > 4200) return 0;
    tls_out[0] = (u8)type; tls_out[1] = 3; tls_out[2] = 3;
    if (!tls_enc_out) {
        tls_out[3] = (u8)(n >> 8); tls_out[4] = (u8)n;
        cr_copy(tls_out + 5, d, n);
        return tls_tx(tls_out, 5 + n);
    }
    if (tls_v13) {
        static u8 inner[4300];
        u8 nonce[12], sq[8], hdr[5];
        cr_copy(inner, d, n); inner[n] = (u8)type;
        cr_copy(nonce, tls_civ13, 12);
        tls_be64(sq, tls_cseq_hi, tls_cseq_lo);
        for (int i = 0; i < 8; i++) nonce[4 + i] ^= sq[i];
        u32 l13 = n + 1 + 16;
        hdr[0] = 23; hdr[1] = 3; hdr[2] = 3; hdr[3] = (u8)(l13 >> 8); hdr[4] = (u8)l13;
        cr_copy(tls_out, hdr, 5);
        gcm_seal(&tls_cw, nonce, hdr, 5, inner, tls_out + 5, n + 1, tls_out + 5 + n + 1);
        if (++tls_cseq_lo == 0) tls_cseq_hi++;
        return tls_tx(tls_out, 5 + l13);
    }
    u8 iv[12], aad[13];
    cr_copy(iv, tls_civ, 4);
    tls_be64(iv + 4, tls_cseq_hi, tls_cseq_lo);
    tls_be64(aad, tls_cseq_hi, tls_cseq_lo);
    aad[8] = (u8)type; aad[9] = 3; aad[10] = 3; aad[11] = (u8)(n >> 8); aad[12] = (u8)n;
    u32 len = n + 24;
    tls_out[3] = (u8)(len >> 8); tls_out[4] = (u8)len;
    cr_copy(tls_out + 5, iv + 4, 8);
    gcm_seal(&tls_cw, iv, aad, 13, d, tls_out + 13, n, tls_out + 13 + n);
    if (++tls_cseq_lo == 0) tls_cseq_hi++;
    return tls_tx(tls_out, 5 + len);
}

/* Envía un mensaje de saludo (y lo apunta en el resumen de la conversación) */
static int tls_send_hs(u32 type, const u8 *body, u32 n)
{
    static u8 m[1200];
    if (n + 4 > sizeof(m)) return 0;
    m[0] = (u8)type; m[1] = (u8)(n >> 16); m[2] = (u8)(n >> 8); m[3] = (u8)n;
    cr_copy(m + 4, body, n);
    sha256_update(&tls_hs, m, n + 4);
    return tls_send_rec(22, m, n + 4);
}

static void tls_finished_data(const char *label, const struct sha256 *ctx, u8 *out12)
{
    struct sha256 c = *ctx;
    u8 h[32];
    sha256_final(&c, h);
    tls_prf(tls_master, 48, label, h, 32, out12, 12);
}

/* HKDF-Expand-Label de TLS 1.3 con SHA-256 (salida de hasta 32 bytes) */
static void tls13_label(const u8 *secret, const char *label, const u8 *ctx, u32 cn, u8 *out, u32 olen)
{
    u8 info[80], t[32], one = 1;
    u32 n = 0, ll = 0;
    while (label[ll]) ll++;
    info[n++] = (u8)(olen >> 8); info[n++] = (u8)olen; info[n++] = (u8)(6 + ll);
    cr_copy(info + n, "tls13 ", 6); n += 6;
    cr_copy(info + n, label, ll); n += ll;
    info[n++] = (u8)cn; cr_copy(info + n, ctx, cn); n += cn;
    hmac256_2(secret, 32, info, n, &one, 1, t);
    cr_copy(out, t, olen);
}
static void tls13_traffic(const u8 *secret, struct aes128 *a, u8 *iv)
{
    u8 k[16];
    tls13_label(secret, "key", 0, 0, k, 16);
    aes128_key(a, k);
    tls13_label(secret, "iv", 0, 0, iv, 12);
    cr_zero(k, 16);
}

static void tls_on_msg13(u32 type, const u8 *b, u32 n)
{
    if (type == 11) {                                                        /* Certificate (TLS 1.3) */
        tls_got_cert = 1;
        tls_cert_err = XE_PARSE;
        if (n < 4 || (u32)b[0] + 1 > n) return;
        u32 pos = 1 + b[0];
        if (pos + 3 > n || ((u32)b[pos] << 16 | (u32)b[pos + 1] << 8 | b[pos + 2]) + pos + 3 != n) return;
        pos += 3;
        const u8 *der[X509_MAX_CHAIN]; u32 dn[X509_MAX_CHAIN];
        int cnt = 0;
        while (pos + 3 <= n && cnt < X509_MAX_CHAIN) {
            u32 l = (u32)b[pos] << 16 | (u32)b[pos + 1] << 8 | b[pos + 2];
            pos += 3;
            if (l > n - pos) return;
            der[cnt] = b + pos; dn[cnt] = l; cnt++;
            pos += l;
            if (pos + 2 > n) return;
            u32 el = ((u32)b[pos] << 8) | b[pos + 1];
            pos += 2;
            if (el > n - pos) return;
            pos += el;
        }
        if (!cnt) return;
        { TLS_HEAVY_BEGIN
          tls_cert_err = (u32)x509_verify_chain(der, dn, cnt, tls_host_name);
          TLS_HEAVY_END }
        if (x509_cs[0].pk.keyn <= sizeof(tls_leaf_key) && x509_cs[0].pk.en <= sizeof(tls_leaf_e)) {
            cr_copy(tls_leaf_key, x509_cs[0].pk.key, x509_cs[0].pk.keyn);
            if (x509_cs[0].pk.en) cr_copy(tls_leaf_e, x509_cs[0].pk.e, x509_cs[0].pk.en);
            tls_leaf = x509_cs[0].pk; tls_leaf.key = tls_leaf_key; tls_leaf.e = tls_leaf_e;
        } else tls_leaf.type = KT_NONE;
    } else if (type == 15) {                                                 /* CertificateVerify */
        tls_sig_ok = 0;
        if (n < 4 || !tls_got_cert || tls_leaf.type == KT_NONE) return;
        u32 alg = ((u32)b[0] << 8) | b[1], sl = ((u32)b[2] << 8) | b[3];
        if (4 + sl != n || alg == 0x0401 || alg == 0x0501 || alg == 0x0601) return;   /* PKCS#1 no vale en TLS 1.3 */
        static u8 sd[130];
        struct sha256 c = tls_hs_snap;
        u8 h[32];
        sha256_final(&c, h);
        for (int i = 0; i < 64; i++) sd[i] = 0x20;
        cr_copy(sd + 64, "TLS 1.3, server CertificateVerify", 33);
        sd[97] = 0; cr_copy(sd + 98, h, 32);
        TLS_HEAVY_BEGIN
        tls_sig_ok = pk_verify_tls(&tls_leaf, alg, sd, 130, b + 4, sl);
        TLS_HEAVY_END
    } else if (type == 20) {                                                 /* Finished del servidor */
        u8 fk[32], h[32], want[32];
        struct sha256 c = tls_hs_snap;
        sha256_final(&c, h);
        tls13_label(tls_shs, "finished", 0, 0, fk, 32);
        hmac256_2(fk, 32, h, 32, 0, 0, want);
        tls_fin_seen = 1;
        if (n == 32 && cr_equal(want, b, 32)) tls_fin_ok = 1;
    }
}

static void tls_on_msg(u32 type, const u8 *b, u32 n)
{
    if (tls_v13 && tls_enc_in) { tls_on_msg13(type, b, n); return; }
    if (type == 2 && n >= 38 && b[0] == 3 && b[1] == 3) {                 /* ServerHello */
        cr_copy(tls_srand, b + 2, 32);
        u32 sid = b[34];
        if (35 + sid + 3 > n) return;
        tls_suite = ((u32)b[35 + sid] << 8) | b[36 + sid];
        if (b[37 + sid] != 0) return;                                       /* sin compresión */
        u32 p = 38 + sid;
        int v13 = 0;
        static const u8 hrr[32] = { 0xCF,0x21,0xAD,0x74,0xE5,0x9A,0x61,0x11,0xBE,0x1D,0x8C,0x02,0x1E,0x65,0xB8,0x91,0xC2,0xA2,0x11,0x16,0x7A,0xBB,0x8C,0x5E,0x07,0x9E,0x09,0xE2,0xC8,0xA8,0x33,0x9C };
        if (cr_equal(b + 2, hrr, 32)) return;                               /* HelloRetryRequest: no se admite */
        if (p + 2 <= n) {
            u32 el = ((u32)b[p] << 8) | b[p + 1];
            p += 2;
            u32 end = p + el < n ? p + el : n;
            while (p + 4 <= end) {
                u32 et = ((u32)b[p] << 8) | b[p + 1], l = ((u32)b[p + 2] << 8) | b[p + 3];
                p += 4;
                if (p + l > end) break;
                if (et == 0x2b && l == 2 && b[p] == 3 && b[p + 1] == 4) v13 = 1;
                if (et == 0x33 && l == 36 && b[p] == 0 && b[p + 1] == 0x1d && b[p + 2] == 0 && b[p + 3] == 32) { cr_copy(tls_ks13, b + p + 4, 32); tls_got_ks13 = 1; }
                p += l;
            }
        }
        if (v13) { if (tls_suite == 0x1301 && tls_got_ks13) { tls_v13 = 1; tls_got_sh = 1; } return; }
        if (tls_suite == 0xC02F || tls_suite == 0xC02B) tls_got_sh = 1;
    } else if (type == 11) {                                                 /* Certificate */
        tls_got_cert = 1;
        tls_cert_err = XE_PARSE;
        if (n < 6 || ((u32)b[0] << 16 | (u32)b[1] << 8 | b[2]) + 3 != n) return;
        const u8 *der[X509_MAX_CHAIN]; u32 dn[X509_MAX_CHAIN];
        int cnt = 0;
        u32 pos = 3;
        while (pos + 3 <= n && cnt < X509_MAX_CHAIN) {
            u32 l = (u32)b[pos] << 16 | (u32)b[pos + 1] << 8 | b[pos + 2];
            pos += 3;
            if (l > n - pos) return;
            der[cnt] = b + pos; dn[cnt] = l; cnt++;
            pos += l;
        }
        if (!cnt) return;
        { TLS_HEAVY_BEGIN
          tls_cert_err = (u32)x509_verify_chain(der, dn, cnt, tls_host_name);
          TLS_HEAVY_END }
        if (x509_cs[0].pk.keyn <= sizeof(tls_leaf_key) && x509_cs[0].pk.en <= sizeof(tls_leaf_e)) {
            cr_copy(tls_leaf_key, x509_cs[0].pk.key, x509_cs[0].pk.keyn);
            if (x509_cs[0].pk.en) cr_copy(tls_leaf_e, x509_cs[0].pk.e, x509_cs[0].pk.en);
            tls_leaf = x509_cs[0].pk; tls_leaf.key = tls_leaf_key; tls_leaf.e = tls_leaf_e;
        } else tls_leaf.type = KT_NONE;
    } else if (type == 12 && n >= 36 && b[0] == 3 && b[1] == 0 && b[2] == 0x1d && b[3] == 32) {   /* ServerKeyExchange: curva x25519 */
        cr_copy(tls_spub, b + 4, 32);
        tls_got_ske = 1;
        tls_sig_ok = 0;
        if (n >= 40) {                                                        /* firma de (random cliente, random servidor, parámetros) */
            u32 alg = ((u32)b[36] << 8) | b[37], sl = ((u32)b[38] << 8) | b[39];
            static u8 signed_data[100];
            cr_copy(signed_data, tls_crand, 32); cr_copy(signed_data + 32, tls_srand, 32); cr_copy(signed_data + 64, b, 36);
            if (40 + sl == n && tls_got_cert && tls_leaf.type != KT_NONE) {
                TLS_HEAVY_BEGIN
                tls_sig_ok = pk_verify_tls(&tls_leaf, alg, signed_data, 100, b + 40, sl);
                TLS_HEAVY_END
            }
        }
    } else if (type == 14) {
        tls_got_done = 1;
    } else if (type == 20 && tls_enc_in) {                                   /* Finished del servidor */
        u8 want[12];
        tls_fin_seen = 1;
        tls_finished_data("server finished", &tls_hs_snap, want);
        if (n == 12 && b && cr_equal(want, b, 12)) tls_fin_ok = 1;
    }
}

static void tls_feed(const u8 *d, u32 n)
{
    while (n) {
        if (tls_hdr_n == 0) tls_hs_snap = tls_hs;                          /* resumen justo antes de este mensaje */
        if (tls_hdr_n < 4) {
            u32 k = 4 - tls_hdr_n;
            if (k > n) k = n;
            cr_copy(tls_hdr + tls_hdr_n, d, k);
            sha256_update(&tls_hs, d, k);
            tls_hdr_n += k; d += k; n -= k;
            if (tls_hdr_n < 4) return;
            tls_cur_type = tls_hdr[0];
            tls_cur_len = ((u32)tls_hdr[1] << 16) | ((u32)tls_hdr[2] << 8) | tls_hdr[3];
            tls_body_left = tls_cur_len; tls_body_n = 0;
            if (tls_cur_len == 0) { tls_on_msg(tls_cur_type, tls_hb, 0); tls_hdr_n = 0; }
            continue;
        }
        u32 k = tls_body_left < n ? tls_body_left : n;
        sha256_update(&tls_hs, d, k);
        for (u32 i = 0; i < k && tls_body_n < TLS_HB_MAX; i++) tls_hb[tls_body_n++] = d[i];
        d += k; n -= k; tls_body_left -= k;
        if (tls_body_left == 0) {
            tls_on_msg(tls_cur_type, tls_hb, tls_cur_len <= TLS_HB_MAX ? tls_cur_len : 0);
            tls_hdr_n = 0;
        }
    }
}

static u32 tls_put16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; return 2; }

/* Segunda mitad del saludo TLS 1.3, tras el ServerHello */
static int tls13_finish(u8 *priv)
{
    u8 shared[32], zero[32], early[32], derived[32], emp[32], th[32], hsec[32], msec[32], ch_[32];
    for (u32 i = 0; i < 32; i++) zero[i] = 0;
    TLS_HEAVY_BEGIN
    x25519(shared, priv, tls_ks13);
    TLS_HEAVY_END
    cr_zero(priv, 32);
    if (cr_equal(shared, zero, 32)) return 0;
    { struct sha256 c = tls_hs; sha256_final(&c, th); }                      /* ClientHello..ServerHello */
    sha256(0, 0, emp);
    hmac256_2(zero, 32, zero, 32, 0, 0, early);
    tls13_label(early, "derived", emp, 32, derived, 32);
    hmac256_2(derived, 32, shared, 32, 0, 0, hsec);
    cr_zero(shared, 32);
    tls13_label(hsec, "c hs traffic", th, 32, tls_chs, 32);
    tls13_label(hsec, "s hs traffic", th, 32, tls_shs, 32);
    tls13_traffic(tls_shs, &tls_sw, tls_siv13);
    tls_sseq_hi = tls_sseq_lo = 0; tls_enc_in = 1;
    while (!tls_fin_seen) {
        int t = tls_read_record(TLS_TIMEOUT);
        if (t == 20) continue;                                                /* ChangeCipherSpec de compatibilidad */
        if (t != 22) return 0;
        tls_feed(tls_pt, tls_ptn);
    }
    if (!tls_fin_ok) return 0;
    if (tls_strict) {
        if (!tls_got_cert) { tls_fail_reason = XE_PARSE; return 0; }
        if (tls_cert_err) { tls_fail_reason = tls_cert_err; return 0; }
        if (!tls_sig_ok) { tls_fail_reason = XE_SIG; return 0; }
    }
    { struct sha256 c = tls_hs; sha256_final(&c, ch_); }                      /* hasta el Finished del servidor */
    /* Finished del cliente (con las claves del saludo) */
    u8 fk[32], vd[32];
    tls13_label(tls_chs, "finished", 0, 0, fk, 32);
    hmac256_2(fk, 32, ch_, 32, 0, 0, vd);
    tls13_traffic(tls_chs, &tls_cw, tls_civ13);
    tls_cseq_hi = tls_cseq_lo = 0; tls_enc_out = 1;
    if (!tls_send_hs(20, vd, 32)) return 0;
    /* claves de la aplicación */
    u8 cap[32], sap[32];
    tls13_label(hsec, "derived", emp, 32, derived, 32);
    hmac256_2(derived, 32, zero, 32, 0, 0, msec);
    tls13_label(msec, "c ap traffic", ch_, 32, cap, 32);
    tls13_label(msec, "s ap traffic", ch_, 32, sap, 32);
    tls13_traffic(cap, &tls_cw, tls_civ13); tls_cseq_hi = tls_cseq_lo = 0;
    tls13_traffic(sap, &tls_sw, tls_siv13); tls_sseq_hi = tls_sseq_lo = 0;
    cr_zero(hsec, 32); cr_zero(msec, 32); cr_zero(cap, 32); cr_zero(sap, 32);
    tls_open = 1;
    return 1;
}

/* Hace el saludo TLS con el servidor 'host' sobre el transporte ya conectado. 1 = bien. */
static int tls_connect(const char *host)
{
    static u8 ch[560];
    u8 priv[32], pub[32], pms[32], kb[40], zero[32];
    u32 n = 0;

    tls_enc_out = tls_enc_in = tls_eof = 0;
    tls_open = 0;
    tls_cseq_hi = tls_cseq_lo = tls_sseq_hi = tls_sseq_lo = 0;
    tls_got_sh = tls_got_ske = tls_got_done = tls_fin_ok = tls_fin_seen = 0;
    tls_got_cert = tls_sig_ok = 0; tls_cert_err = 0; tls_fail_reason = 0; tls_leaf.type = KT_NONE; tls_host_name = host;
    tls_hdr_n = 0; tls_app_off = tls_app_n = 0; tls_v13 = tls_got_ks13 = 0;
    sha256_init(&tls_hs);
    rng_bytes(tls_crand, 32);
    rng_bytes(priv, 32);

    u32 hl = 0;
    while (host[hl]) hl++;
    if (hl == 0 || hl > 200) return 0;

    ch[n++] = 3; ch[n++] = 3;
    cr_copy(ch + n, tls_crand, 32); n += 32;
    ch[n++] = 0;                                                            /* sin sesión */
    n += tls_put16(ch + n, 6); ch[n++] = 0x13; ch[n++] = 0x01; ch[n++] = 0xC0; ch[n++] = 0x2F; ch[n++] = 0xC0; ch[n++] = 0x2B;
    ch[n++] = 1; ch[n++] = 0;                                               /* sin compresión */
    u32 ext = n; n += 2;
    n += tls_put16(ch + n, 0); n += tls_put16(ch + n, hl + 5); n += tls_put16(ch + n, hl + 3); ch[n++] = 0;
    n += tls_put16(ch + n, hl); cr_copy(ch + n, host, hl); n += hl;         /* nombre del servidor (SNI) */
    n += tls_put16(ch + n, 10); n += tls_put16(ch + n, 6); n += tls_put16(ch + n, 4); n += tls_put16(ch + n, 0x001d); n += tls_put16(ch + n, 0x0017);   /* x25519 y (solo para aceptar certificados ECDSA) secp256r1 */
    n += tls_put16(ch + n, 11); n += tls_put16(ch + n, 2); ch[n++] = 1; ch[n++] = 0;
    n += tls_put16(ch + n, 13); n += tls_put16(ch + n, 16); n += tls_put16(ch + n, 14);
    n += tls_put16(ch + n, 0x0403); n += tls_put16(ch + n, 0x0503); n += tls_put16(ch + n, 0x0804); n += tls_put16(ch + n, 0x0805);
    n += tls_put16(ch + n, 0x0806); n += tls_put16(ch + n, 0x0401); n += tls_put16(ch + n, 0x0501);
    n += tls_put16(ch + n, 0xff01); n += tls_put16(ch + n, 1); ch[n++] = 0;
    n += tls_put16(ch + n, 0x2b); n += tls_put16(ch + n, 5); ch[n++] = 4; n += tls_put16(ch + n, 0x0304); n += tls_put16(ch + n, 0x0303);     /* TLS 1.3 y 1.2 */
    {   u8 bs[32];
        for (u32 i = 0; i < 32; i++) bs[i] = 0;
        bs[0] = 9;
        x25519(pub, priv, bs);
        n += tls_put16(ch + n, 0x33); n += tls_put16(ch + n, 38); n += tls_put16(ch + n, 36); n += tls_put16(ch + n, 0x001d); n += tls_put16(ch + n, 32);
        cr_copy(ch + n, pub, 32); n += 32; }
    tls_put16(ch + ext, n - ext - 2);
    if (!tls_send_hs(1, ch, n)) return 0;

    while (!tls_got_sh) {
        int t = tls_read_record(TLS_TIMEOUT);
        if (t != 22) return 0;
        tls_feed(tls_pt, tls_ptn);
    }
    if (tls_v13) return tls13_finish(priv);
    while (!tls_got_done) {
        int t = tls_read_record(TLS_TIMEOUT);
        if (t != 22) return 0;
        tls_feed(tls_pt, tls_ptn);
    }
    if (!tls_got_sh || !tls_got_ske) return 0;
    if (tls_strict) {
        if (!tls_got_cert) { tls_fail_reason = XE_PARSE; return 0; }
        if (tls_cert_err) { tls_fail_reason = tls_cert_err; return 0; }
        if (!tls_sig_ok) { tls_fail_reason = XE_SIG; return 0; }
    }

    for (u32 i = 0; i < 32; i++) zero[i] = 0;
    TLS_HEAVY_BEGIN
    x25519(pms, priv, tls_spub);
    TLS_HEAVY_END
    cr_zero(priv, 32);
    if (cr_equal(pms, zero, 32)) return 0;                                  /* punto del servidor no válido */

    u8 seed[64];
    cr_copy(seed, tls_crand, 32); cr_copy(seed + 32, tls_srand, 32);
    tls_prf(pms, 32, "master secret", seed, 64, tls_master, 48);
    cr_zero(pms, 32);
    cr_copy(seed, tls_srand, 32); cr_copy(seed + 32, tls_crand, 32);
    tls_prf(tls_master, 48, "key expansion", seed, 64, kb, 40);
    aes128_key(&tls_cw, kb); aes128_key(&tls_sw, kb + 16);
    cr_copy(tls_civ, kb + 32, 4); cr_copy(tls_siv, kb + 36, 4);
    cr_zero(kb, 40);

    u8 cke[33];
    cke[0] = 32; cr_copy(cke + 1, pub, 32);
    if (!tls_send_hs(16, cke, 33)) return 0;
    u8 one = 1;
    if (!tls_send_rec(20, &one, 1)) return 0;                               /* ChangeCipherSpec */
    tls_enc_out = 1;
    u8 fin[12];
    tls_finished_data("client finished", &tls_hs, fin);
    if (!tls_send_hs(20, fin, 12)) return 0;

    int ccs = 0;
    while (!tls_fin_seen) {
        int t = tls_read_record(TLS_TIMEOUT);
        if (t == 20) { if (ccs || tls_ptn != 1) return 0; ccs = 1; tls_enc_in = 1; tls_hdr_n = 0; continue; }
        if (t != 22) return 0;
        tls_feed(tls_pt, tls_ptn);
    }
    if (!tls_fin_ok) return 0;
    tls_open = 1;
    return 1;
}

static int tls_write(const u8 *d, u32 n)
{
    if (!tls_open) return 0;
    while (n) {
        u32 k = n < 4000 ? n : 4000;
        if (!tls_send_rec(23, d, k)) return 0;
        d += k; n -= k;
    }
    return 1;
}

/* >0 bytes leídos, 0 = el servidor cerró, -1 = tiempo agotado o error */
static int tls_read(u8 *buf, u32 max, u32 timeout)
{
    while (tls_app_off >= tls_app_n) {
        if (!tls_open) return tls_eof ? 0 : -1;
        int t = tls_read_record(timeout);
        if (t < 0) { tls_open = 0; return tls_eof ? 0 : -1; }
        if (t == 23) {
            if (tls_ptn > sizeof(tls_app)) return -1;
            cr_copy(tls_app, tls_pt, tls_ptn);
            tls_app_off = 0; tls_app_n = tls_ptn;
        } else if (t == 21) {
            tls_open = 0;
            return (tls_ptn >= 2 && tls_pt[1] == 0) ? 0 : -1;               /* close_notify = fin normal */
        }                                                                    /* otros registros: se ignoran */
    }
    u32 k = tls_app_n - tls_app_off;
    if (k > max) k = max;
    cr_copy(buf, tls_app + tls_app_off, k);
    tls_app_off += k;
    return (int)k;
}

static void tls_close(void)
{
    if (tls_open) {
        u8 al[2] = { 1, 0 };
        tls_send_rec(21, al, 2);
    }
    tls_open = 0;
}

#endif
