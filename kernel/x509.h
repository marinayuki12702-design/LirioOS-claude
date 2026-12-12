/* Certificados X.509 de LirioOS: lector DER, comprobación de la cadena hasta una raíz conocida (rootstore.h),
 * fechas, nombre del servidor y firmas (RSA y ECDSA). Necesita crypto.h y pubkey.h antes.
 * Límites: sin listas de revocación (CRL/OCSP), sin restricciones de nombre ni de longitud de camino,
 * y los nombres se comparan byte a byte (como hacen casi todos los clientes). */

#ifndef LIRIO_X509_H
#define LIRIO_X509_H

enum { KT_NONE = 0, KT_RSA = 1, KT_P256 = 2, KT_P384 = 3 };
enum { XE_OK = 0, XE_PARSE = 1, XE_NOROOT = 2, XE_SIG = 3, XE_DATE = 4, XE_NAME = 5, XE_CA = 6, XE_ALG = 7 };

struct pubkey { int type; const u8 *key; u32 keyn; const u8 *e; u32 en; };     /* RSA: key = módulo; EC: 04||X||Y */

struct cert {
    const u8 *tbs; u32 tbsn;
    const u8 *issuer, *subject; u32 issn, subn;
    struct pubkey pk;
    int sigalg;                         /* 1..3 RSA PKCS1 con SHA-256/384/512; 4..6 ECDSA con SHA-256/384/512 */
    const u8 *sig; u32 sign;
    u32 nb, na;                         /* validez en días desde 1970 */
    int has_bc, is_ca;
    const u8 *san; u32 sann;            /* contenido de la extensión subjectAltName */
};

/* Lee un elemento DER: etiqueta, contenido y el siguiente elemento. */
static int der_next(const u8 *p, const u8 *end, u32 *tag, const u8 **val, u32 *vn, const u8 **next)
{
    if (p + 2 > end) return 0;
    *tag = p[0];
    u32 l = p[1];
    const u8 *v = p + 2;
    if (l & 0x80) {
        u32 nb = l & 0x7f;
        if (nb == 0 || nb > 3 || p + 2 + nb > end) return 0;
        l = 0;
        for (u32 i = 0; i < nb; i++) l = (l << 8) | p[2 + i];
        v = p + 2 + nb;
    }
    if (v > end || l > (u32)(end - v)) return 0;
    *val = v; *vn = l; *next = v + l;
    return 1;
}

static int oid_is(const u8 *v, u32 n, const u8 *o, u32 on) { if (n != on) return 0; for (u32 i = 0; i < n; i++) if (v[i] != o[i]) return 0; return 1; }

static const u8 OID_RSA_ENC[9] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01 };
static const u8 OID_RSA_S256[9] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b };
static const u8 OID_RSA_S384[9] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0c };
static const u8 OID_RSA_S512[9] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0d };
static const u8 OID_EC_PUB[7] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01 };
static const u8 OID_EC_S256[8] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02 };
static const u8 OID_EC_S384[8] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x03 };
static const u8 OID_EC_S512[8] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x04 };
static const u8 OID_P256[8] = { 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07 };
static const u8 OID_P384[5] = { 0x2b, 0x81, 0x04, 0x00, 0x22 };
static const u8 OID_BC[3] = { 0x55, 0x1d, 0x13 };
static const u8 OID_SAN[3] = { 0x55, 0x1d, 0x11 };

static int sigalg_from_oid(const u8 *v, u32 n)
{
    if (oid_is(v, n, OID_RSA_S256, 9)) return 1;
    if (oid_is(v, n, OID_RSA_S384, 9)) return 2;
    if (oid_is(v, n, OID_RSA_S512, 9)) return 3;
    if (oid_is(v, n, OID_EC_S256, 8)) return 4;
    if (oid_is(v, n, OID_EC_S384, 8)) return 5;
    if (oid_is(v, n, OID_EC_S512, 8)) return 6;
    return 0;
}

/* días desde 1970-01-01 de una fecha civil */
static u32 days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = y / 400;
    int yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (u32)(era * 146097 + doe - 719468);
}

static int parse_time(u32 tag, const u8 *v, u32 n, u32 *days)
{
    int y, o;
    if (tag == 0x17 && n >= 11) { y = (v[0] - '0') * 10 + (v[1] - '0'); y += y >= 50 ? 1900 : 2000; o = 2; }
    else if (tag == 0x18 && n >= 13) { y = (v[0] - '0') * 1000 + (v[1] - '0') * 100 + (v[2] - '0') * 10 + (v[3] - '0'); o = 4; }
    else return 0;
    int mo = (v[o] - '0') * 10 + (v[o + 1] - '0'), d = (v[o + 2] - '0') * 10 + (v[o + 3] - '0');
    if (mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    *days = days_from_civil(y, mo, d);
    return 1;
}

/* Lee un certificado DER. 1 = bien. Los punteros apuntan dentro de 'd'. */
static int x509_parse(const u8 *d, u32 n, struct cert *c)
{
    u32 tag, vn;
    const u8 *v, *nx, *end = d + n;
    const u8 *cv; u32 cn;
    if (!der_next(d, end, &tag, &cv, &cn, &nx) || tag != 0x30) return 0;
    const u8 *cend = cv + cn;
    const u8 *tv; u32 tn;
    if (!der_next(cv, cend, &tag, &tv, &tn, &nx) || tag != 0x30) return 0;      /* TBSCertificate */
    c->tbs = cv; c->tbsn = (u32)(nx - cv);
    const u8 *sp = nx;
    if (!der_next(sp, cend, &tag, &v, &vn, &nx) || tag != 0x30) return 0;      /* algoritmo de firma */
    { u32 t2, on; const u8 *ov, *x2; if (!der_next(v, v + vn, &t2, &ov, &on, &x2) || t2 != 6) return 0; c->sigalg = sigalg_from_oid(ov, on); }
    sp = nx;
    if (!der_next(sp, cend, &tag, &v, &vn, &nx) || tag != 3 || vn < 1) return 0; /* firma */
    c->sig = v + 1; c->sign = vn - 1;

    const u8 *p = tv, *tend = tv + tn;
    if (!der_next(p, tend, &tag, &v, &vn, &nx)) return 0;
    if (tag == 0xA0) { p = nx; if (!der_next(p, tend, &tag, &v, &vn, &nx)) return 0; }     /* versión */
    if (tag != 2) return 0;                                                                    /* número de serie */
    p = nx;
    if (!der_next(p, tend, &tag, &v, &vn, &nx) || tag != 0x30) return 0;                      /* algoritmo (otra vez) */
    p = nx;
    if (!der_next(p, tend, &tag, &v, &vn, &nx) || tag != 0x30) return 0;                      /* emisor */
    c->issuer = p; c->issn = (u32)(nx - p);
    p = nx;
    if (!der_next(p, tend, &tag, &v, &vn, &nx) || tag != 0x30) return 0;                      /* validez */
    {
        const u8 *a, *b, *x2, *x3; u32 ta, tb, an, bn;
        if (!der_next(v, v + vn, &ta, &a, &an, &x2) || !der_next(x2, v + vn, &tb, &b, &bn, &x3)) return 0;
        if (!parse_time(ta, a, an, &c->nb) || !parse_time(tb, b, bn, &c->na)) return 0;
    }
    p = nx;
    if (!der_next(p, tend, &tag, &v, &vn, &nx) || tag != 0x30) return 0;                      /* sujeto */
    c->subject = p; c->subn = (u32)(nx - p);
    p = nx;
    if (!der_next(p, tend, &tag, &v, &vn, &nx) || tag != 0x30) return 0;                      /* clave pública */
    {
        const u8 *alg, *bits; u32 algn, bitsn, t2;
        const u8 *x2, *x3;
        if (!der_next(v, v + vn, &t2, &alg, &algn, &x2) || t2 != 0x30) return 0;
        if (!der_next(x2, v + vn, &t2, &bits, &bitsn, &x3) || t2 != 3 || bitsn < 2) return 0;
        const u8 *ov, *pv; u32 on, pn, to, tp;
        const u8 *y2, *y3;
        if (!der_next(alg, alg + algn, &to, &ov, &on, &y2) || to != 6) return 0;
        c->pk.type = KT_NONE;
        if (oid_is(ov, on, OID_RSA_ENC, 9)) {
            const u8 *k = bits + 1, *kend = bits + bitsn;
            u32 tq; const u8 *sv, *z1; u32 sn;
            if (!der_next(k, kend, &tq, &sv, &sn, &z1) || tq != 0x30) return 0;
            const u8 *iv, *z2; u32 in;
            if (!der_next(sv, sv + sn, &tq, &iv, &in, &z2) || tq != 2) return 0;
            while (in > 1 && iv[0] == 0) { iv++; in--; }
            c->pk.key = iv; c->pk.keyn = in;
            const u8 *ev, *z3; u32 en;
            if (!der_next(z2, sv + sn, &tq, &ev, &en, &z3) || tq != 2) return 0;
            c->pk.e = ev; c->pk.en = en;
            c->pk.type = KT_RSA;
        } else if (oid_is(ov, on, OID_EC_PUB, 7)) {
            if (!der_next(y2, alg + algn, &tp, &pv, &pn, &y3) || tp != 6) return 0;
            if (bits[0] != 0) return 0;
            c->pk.key = bits + 1; c->pk.keyn = bitsn - 1;
            if (oid_is(pv, pn, OID_P256, 8)) c->pk.type = KT_P256;
            else if (oid_is(pv, pn, OID_P384, 5)) c->pk.type = KT_P384;
        }
    }
    p = nx;
    c->has_bc = c->is_ca = 0; c->san = 0; c->sann = 0;
    while (p < tend) {                                                                         /* [3] extensiones */
        if (!der_next(p, tend, &tag, &v, &vn, &nx)) return 0;
        if (tag == 0xA3) {
            u32 t2; const u8 *ev, *x2; u32 en;
            if (!der_next(v, v + vn, &t2, &ev, &en, &x2) || t2 != 0x30) return 0;
            const u8 *q = ev;
            while (q < ev + en) {
                const u8 *xv, *xn; u32 xl;
                if (!der_next(q, ev + en, &t2, &xv, &xl, &xn) || t2 != 0x30) return 0;
                const u8 *ov, *o2; u32 on;
                if (!der_next(xv, xv + xl, &t2, &ov, &on, &o2) || t2 != 6) return 0;
                const u8 *r = o2; u32 rt;
                const u8 *bv, *b2; u32 bn;
                if (r < xv + xl) { if (!der_next(r, xv + xl, &rt, &bv, &bn, &b2)) return 0; if (rt == 1) r = b2; }   /* critical */
                if (!der_next(r, xv + xl, &rt, &bv, &bn, &b2) || rt != 4) return 0;
                if (oid_is(ov, on, OID_BC, 3)) {
                    c->has_bc = 1;
                    u32 t3; const u8 *sv, *s2; u32 sn;
                    if (der_next(bv, bv + bn, &t3, &sv, &sn, &s2) && t3 == 0x30 && sn >= 3 && sv[0] == 1 && sv[1] == 1 && sv[2] != 0) c->is_ca = 1;
                } else if (oid_is(ov, on, OID_SAN, 3)) { c->san = bv; c->sann = bn; }
                q = xn;
            }
        }
        p = nx;
    }
    return c->pk.type != KT_NONE || 1;
}

/* Comprueba la firma de 'sig' sobre 'msg' con la clave 'k'. alg: 1..3 RSA PKCS1, 4..6 ECDSA (hash 256/384/512). */
static int pk_verify_alg(const struct pubkey *k, int alg, const u8 *msg, u32 mn, const u8 *sig, u32 sn)
{
    int hb = ((alg - 1) % 3 == 0) ? 256 : ((alg - 1) % 3 == 1) ? 384 : 512;
    if (alg >= 1 && alg <= 3) return k->type == KT_RSA && rsa_verify_pkcs1(k->key, k->keyn, k->e, k->en, hb, msg, mn, sig, sn);
    if (alg >= 4 && alg <= 6) {
        if (k->type == KT_P256) return ecdsa_verify(&curve_p256, k->key, k->keyn, hb, msg, mn, sig, sn);
        if (k->type == KT_P384) return ecdsa_verify(&curve_p384, k->key, k->keyn, hb, msg, mn, sig, sn);
    }
    return 0;
}

/* Firma TLS (SignatureAndHashAlgorithm) -> true si es válida con la clave del servidor */
static int pk_verify_tls(const struct pubkey *k, u32 tlsalg, const u8 *msg, u32 mn, const u8 *sig, u32 sn)
{
    switch (tlsalg) {
    case 0x0401: return k->type == KT_RSA && rsa_verify_pkcs1(k->key, k->keyn, k->e, k->en, 256, msg, mn, sig, sn);
    case 0x0501: return k->type == KT_RSA && rsa_verify_pkcs1(k->key, k->keyn, k->e, k->en, 384, msg, mn, sig, sn);
    case 0x0601: return k->type == KT_RSA && rsa_verify_pkcs1(k->key, k->keyn, k->e, k->en, 512, msg, mn, sig, sn);
    case 0x0804: return k->type == KT_RSA && rsa_verify_pss(k->key, k->keyn, k->e, k->en, 256, msg, mn, sig, sn);
    case 0x0805: return k->type == KT_RSA && rsa_verify_pss(k->key, k->keyn, k->e, k->en, 384, msg, mn, sig, sn);
    case 0x0806: return k->type == KT_RSA && rsa_verify_pss(k->key, k->keyn, k->e, k->en, 512, msg, mn, sig, sn);
    case 0x0403: return k->type == KT_P256 && ecdsa_verify(&curve_p256, k->key, k->keyn, 256, msg, mn, sig, sn);
    case 0x0503: return k->type == KT_P384 && ecdsa_verify(&curve_p384, k->key, k->keyn, 384, msg, mn, sig, sn);
    }
    return 0;
}

static int bytes_eq(const u8 *a, const u8 *b, u32 n) { for (u32 i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }

/* ---------- Nombre del servidor ---------- */

static int host_is_ipv4(const char *h, u8 *ip)
{
    u32 part = 0, digits = 0, k = 0;
    for (const char *p = h;; p++) {
        if (*p >= '0' && *p <= '9') { part = part * 10 + (u32)(*p - '0'); digits++; if (part > 255 || digits > 3) return 0; }
        else if (*p == '.' || *p == 0) {
            if (!digits || k >= 4) return 0;
            ip[k++] = (u8)part; part = digits = 0;
            if (!*p) break;
        } else return 0;
    }
    return k == 4;
}

static int dns_match(const u8 *pat, u32 pn, const char *host)
{
    u32 hn = 0;
    while (host[hn]) hn++;
    if (pn == 0 || hn == 0) return 0;
    u32 hoff = 0, poff = 0;
    if (pn > 2 && pat[0] == '*' && pat[1] == '.') {               /* comodín: solo la primera etiqueta */
        while (hoff < hn && host[hoff] != '.') hoff++;
        if (hoff == 0 || hoff >= hn) return 0;
        poff = 1;
    }
    if (pn - poff != hn - hoff) return 0;
    for (u32 i = 0; i < pn - poff; i++) {
        u8 a = pat[poff + i], b = (u8)host[hoff + i];
        if (a >= 'A' && a <= 'Z') a = (u8)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (u8)(b + 32);
        if (a != b) return 0;
    }
    return 1;
}

static int cert_matches_host(const struct cert *c, const char *host)
{
    u8 ip[4];
    int isip = host_is_ipv4(host, ip);
    if (!c->san) return 0;
    const u8 *p = c->san, *end = c->san + c->sann;
    u32 tag, vn; const u8 *v, *nx;
    if (!der_next(p, end, &tag, &v, &vn, &nx) || tag != 0x30) return 0;
    p = v; end = v + vn;
    while (p < end) {
        if (!der_next(p, end, &tag, &v, &vn, &nx)) return 0;
        if (isip && tag == 0x87 && vn == 4 && bytes_eq(v, ip, 4)) return 1;
        if (!isip && tag == 0x82 && dns_match(v, vn, host)) return 1;
        p = nx;
    }
    return 0;
}

/* ---------- Cadena ---------- */

#include "rootstore.h"

static u32 (*x509_today)(void);                                   /* días desde 1970 (NULL = no se comprueban las fechas) */

static int cert_date_ok(const struct cert *c)
{
    if (!x509_today) return 1;
    u32 t = x509_today();
    return t + 1 >= c->nb && t <= c->na + 1;                       /* un día de margen por la zona horaria */
}

static const u8 *root_blob(u32 off) { return root_data + off; }

static void root_key(const struct root_ent *r, struct pubkey *k, u8 *ebuf)
{
    k->type = r->type; k->key = root_blob(r->key_off); k->keyn = r->key_len;
    ebuf[0] = (u8)(r->e >> 24); ebuf[1] = (u8)(r->e >> 16); ebuf[2] = (u8)(r->e >> 8); ebuf[3] = (u8)r->e;
    k->e = ebuf; k->en = 4;
}

#define X509_MAX_CHAIN 8
static struct cert x509_cs[X509_MAX_CHAIN];

/* certs[0] es el del servidor. Devuelve XE_OK o la razón del fallo. */
static int x509_verify_chain(const u8 *const *der, const u32 *dn, int count, const char *host)
{
    struct cert *cs = x509_cs;
    if (count < 1) return XE_PARSE;
    if (count > X509_MAX_CHAIN) count = X509_MAX_CHAIN;
    for (int i = 0; i < count; i++) if (!x509_parse(der[i], dn[i], &cs[i])) return XE_PARSE;
    if (host && !cert_matches_host(&cs[0], host)) return XE_NAME;
    int cur = 0, fail = XE_NOROOT;
    for (int depth = 0; depth < count + 1; depth++) {
        struct cert *c = &cs[cur];
        if (!cert_date_ok(c)) return XE_DATE;
        if (c->sigalg == 0) return XE_ALG;
        for (u32 r = 0; r < ROOT_COUNT; r++) {                      /* ¿la firma una raíz de confianza? */
            const struct root_ent *re = &roots[r];
            if (re->subj_len != c->issn || !bytes_eq(root_blob(re->subj_off), c->issuer, c->issn)) continue;
            struct pubkey k; u8 eb[4];
            root_key(re, &k, eb);
            if (pk_verify_alg(&k, c->sigalg, c->tbs, c->tbsn, c->sig, c->sign)) return XE_OK;
            fail = XE_SIG;
        }
        int next = -1;                                              /* ¿la firma un intermedio que envió el servidor? */
        for (int i = 0; i < count; i++) {
            if (i == cur || cs[i].subn != c->issn || !bytes_eq(cs[i].subject, c->issuer, c->issn)) continue;
            if (!cs[i].has_bc || !cs[i].is_ca) { fail = XE_CA; continue; }
            if (pk_verify_alg(&cs[i].pk, c->sigalg, c->tbs, c->tbsn, c->sig, c->sign)) { next = i; break; }
            fail = XE_SIG;
        }
        if (next < 0) return fail;
        cur = next;
    }
    return fail;
}

#endif
