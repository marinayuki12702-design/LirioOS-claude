/* Decodificadores de imagen para el navegador de LirioOS, escritos desde cero: inflate (zlib), PNG y JPEG base.
 *   PNG: profundidad 1, 2, 4, 8 y 16; gris, color, paleta, gris+alfa y color+alfa; sin entrelazado.
 *   JPEG: secuencial (baseline) con Huffman, 1 o 3 componentes, cualquier submuestreo, reinicios. Sin progresivo.
 * Las imágenes se reducen mientras se decodifican (promedio por bloques), así que una foto grande no necesita
 * memoria para el original entero. El resultado son píxeles 0xRRGGBB; la transparencia se mezcla con el fondo.
 * Este archivo se usa tanto en el navegador como en las pruebas del equipo (sin dependencias de LirioOS). */

#ifndef LIRIO_IMAGEN_H
#define LIRIO_IMAGEN_H

#ifndef IMG_RAW_MAX
#define IMG_RAW_MAX (1600u * 1024u)      /* mayor tamaño de píxeles descomprimidos de un PNG */
#endif
#define IMG_MAXW_SRC 4096                /* ancho máximo del original */

enum { IMG_OK = 0, IMG_FORMAT = 1, IMG_UNSUPPORTED = 2, IMG_TOO_BIG = 3, IMG_CORRUPT = 4 };

typedef unsigned char  iu8;
typedef unsigned short iu16;
typedef unsigned int   iu32;

static iu8 img_raw[IMG_RAW_MAX];

/* ---------- Reducción por promedio, fila a fila ---------- */

static struct {
    int sw, sh, dw, dh;
    iu32 *out;
    iu32 bg;
    int cur_dy;
    iu32 acc[IMG_MAXW_SRC > 0 ? 4 * 1024 : 1];       /* r, g, b y cuenta por columna de destino (dw <= 1024) */
} sc;

static void sc_flush(void)
{
    if (sc.cur_dy < 0 || sc.cur_dy >= sc.dh) return;
    for (int x = 0; x < sc.dw; x++) {
        iu32 n = sc.acc[4 * x + 3];
        iu32 r = 0, g = 0, b = 0;
        if (n) { r = sc.acc[4 * x] / n; g = sc.acc[4 * x + 1] / n; b = sc.acc[4 * x + 2] / n; }
        sc.out[(iu32)sc.cur_dy * (iu32)sc.dw + (iu32)x] = (r << 16) | (g << 8) | b;
        sc.acc[4 * x] = sc.acc[4 * x + 1] = sc.acc[4 * x + 2] = sc.acc[4 * x + 3] = 0;
    }
}

static int sc_start(int sw, int sh, int dw, int dh, iu32 *out, iu32 bg)
{
    if (dw < 1 || dw > 1024 || dh < 1 || sw < 1 || sh < 1) return 0;
    sc.sw = sw; sc.sh = sh; sc.dw = dw; sc.dh = dh; sc.out = out; sc.bg = bg; sc.cur_dy = 0;
    for (int i = 0; i < 4 * dw; i++) sc.acc[i] = 0;
    return 1;
}

/* una fila del original: rgb[3*x] = r, g, b */
static void sc_row(int y, const iu8 *rgb)
{
    int dy = (y * sc.dh / sc.sh);
    if (dy != sc.cur_dy) { sc_flush(); sc.cur_dy = dy; }
    for (int x = 0; x < sc.sw; x++) {
        int dx = (x * sc.dw / sc.sw);
        iu32 *a = &sc.acc[4 * dx];
        a[0] += rgb[3 * x]; a[1] += rgb[3 * x + 1]; a[2] += rgb[3 * x + 2]; a[3]++;
    }
}

static void sc_end(void) { sc_flush(); }

/* ---------- Inflate ---------- */

struct huff { iu16 count[16]; iu16 sym[288]; };

static struct {
    const iu8 *src; iu32 n, pos;
    iu32 bitbuf; int bitcnt;
    iu8 *out; iu32 cap, opos;
    int err;
} inf;

static int inf_bits(int need)
{
    while (inf.bitcnt < need) {
        if (inf.pos >= inf.n) { inf.err = 1; return 0; }
        inf.bitbuf |= (iu32)inf.src[inf.pos++] << inf.bitcnt;
        inf.bitcnt += 8;
    }
    int v = (int)(inf.bitbuf & ((1u << need) - 1));
    inf.bitbuf >>= need; inf.bitcnt -= need;
    return v;
}

static void huff_build(struct huff *h, const iu8 *len, int n)
{
    iu16 offs[16];
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int s = 0; s < n; s++) h->count[len[s]]++;
    h->count[0] = 0;
    offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = (iu16)(offs[i] + h->count[i]);
    for (int s = 0; s < n; s++) if (len[s]) h->sym[offs[len[s]]++] = (iu16)s;
}

static int huff_dec(const struct huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= inf_bits(1);
        if (inf.err) return -1;
        int count = h->count[len];
        if (code - count < first) return h->sym[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    return -1;
}

static const iu16 inf_lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const iu8  inf_lext[29]  = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const iu16 inf_dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const iu8  inf_dext[30]  = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

static void inf_codes(const struct huff *lit, const struct huff *dist)
{
    for (;;) {
        int s = huff_dec(lit);
        if (s < 0) { inf.err = 1; return; }
        if (s < 256) {
            if (inf.opos >= inf.cap) { inf.err = 2; return; }
            inf.out[inf.opos++] = (iu8)s;
        } else if (s == 256) {
            return;
        } else {
            s -= 257;
            if (s >= 29) { inf.err = 1; return; }
            iu32 len = inf_lbase[s] + (iu32)inf_bits(inf_lext[s]);
            int d = huff_dec(dist);
            if (d < 0 || d >= 30) { inf.err = 1; return; }
            iu32 off = inf_dbase[d] + (iu32)inf_bits(inf_dext[d]);
            if (inf.err) return;
            if (off > inf.opos) { inf.err = 1; return; }
            if (inf.opos + len > inf.cap) { inf.err = 2; return; }
            for (iu32 i = 0; i < len; i++) { inf.out[inf.opos] = inf.out[inf.opos - off]; inf.opos++; }
        }
    }
}

/* Descomprime datos zlib. Devuelve los bytes producidos, -1 si están mal, -2 si no caben. */
static long inflate_zlib(const iu8 *src, iu32 n, iu8 *out, iu32 cap)
{
    static struct huff lit, dist;
    inf.src = src; inf.n = n; inf.pos = 2; inf.bitbuf = 0; inf.bitcnt = 0;
    inf.out = out; inf.cap = cap; inf.opos = 0; inf.err = 0;
    if (n < 6 || (src[0] & 0x0f) != 8 || ((src[0] << 8) | src[1]) % 31) return -1;
    int last;
    do {
        last = inf_bits(1);
        int type = inf_bits(2);
        if (inf.err) break;
        if (type == 0) {
            inf.bitbuf = 0; inf.bitcnt = 0;
            if (inf.pos + 4 > inf.n) { inf.err = 1; break; }
            iu32 len = inf.src[inf.pos] | ((iu32)inf.src[inf.pos + 1] << 8);
            iu32 nlen = inf.src[inf.pos + 2] | ((iu32)inf.src[inf.pos + 3] << 8);
            inf.pos += 4;
            if ((len ^ 0xffff) != nlen || inf.pos + len > inf.n) { inf.err = 1; break; }
            if (inf.opos + len > inf.cap) { inf.err = 2; break; }
            for (iu32 i = 0; i < len; i++) inf.out[inf.opos++] = inf.src[inf.pos++];
        } else if (type == 1) {
            iu8 l[288];
            int i = 0;
            for (; i < 144; i++) l[i] = 8;
            for (; i < 256; i++) l[i] = 9;
            for (; i < 280; i++) l[i] = 7;
            for (; i < 288; i++) l[i] = 8;
            huff_build(&lit, l, 288);
            for (i = 0; i < 30; i++) l[i] = 5;
            huff_build(&dist, l, 30);
            inf_codes(&lit, &dist);
        } else if (type == 2) {
            static const iu8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
            iu8 lens[320];
            int nlen = inf_bits(5) + 257, ndist = inf_bits(5) + 1, ncode = inf_bits(4) + 4;
            if (inf.err || nlen > 286 || ndist > 30) { inf.err = 1; break; }
            for (int i = 0; i < 19; i++) lens[i] = 0;
            for (int i = 0; i < ncode; i++) lens[order[i]] = (iu8)inf_bits(3);
            huff_build(&lit, lens, 19);
            iu8 all[320];
            int idx = 0;
            while (idx < nlen + ndist && !inf.err) {
                int s = huff_dec(&lit);
                if (s < 0) { inf.err = 1; break; }
                if (s < 16) all[idx++] = (iu8)s;
                else {
                    int rep, val = 0;
                    if (s == 16) { if (idx == 0) { inf.err = 1; break; } val = all[idx - 1]; rep = 3 + inf_bits(2); }
                    else if (s == 17) rep = 3 + inf_bits(3);
                    else rep = 11 + inf_bits(7);
                    if (idx + rep > nlen + ndist) { inf.err = 1; break; }
                    while (rep--) all[idx++] = (iu8)val;
                }
            }
            if (inf.err) break;
            huff_build(&lit, all, nlen);
            huff_build(&dist, all + nlen, ndist);
            inf_codes(&lit, &dist);
        } else { inf.err = 1; }
    } while (!last && !inf.err);
    if (inf.err == 2) return -2;
    if (inf.err) return -1;
    return (long)inf.opos;
}

/* ---------- PNG ---------- */

static iu32 be32i(const iu8 *p) { return ((iu32)p[0] << 24) | ((iu32)p[1] << 16) | ((iu32)p[2] << 8) | p[3]; }

struct want { int max_w, max_h, w; };       /* tamaño pedido: ancho exacto (0 = el del original) y límites */

static void fit_size(int sw, int sh, const struct want *wt, int *dw, int *dh)
{
    int w = wt->w > 0 ? wt->w : sw;
    if (w > wt->max_w) w = wt->max_w;
    int h = sh * w / sw;
    if (h < 1) h = 1;
    if (h > wt->max_h) { h = wt->max_h; w = sw * h / sh; if (w < 1) w = 1; }
    *dw = w; *dh = h;
}

static int png_paeth(int a, int b, int c)
{
    int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
}

static iu8 png_pal[256 * 3], png_alpha[256];

static int png_decode(iu8 *d, iu32 n, const struct want *wt, iu32 bg, iu32 *out, iu32 out_cap, int *ow, int *oh)
{
    if (n < 33 || d[0] != 0x89 || d[1] != 'P' || d[2] != 'N' || d[3] != 'G') return IMG_FORMAT;
    iu32 pos = 8, w = 0, h = 0, idat = 0;
    int depth = 0, ctype = -1, interlace = 0, npal = 0, have_ihdr = 0;
    for (int i = 0; i < 256; i++) png_alpha[i] = 255;
    int trns_gray = -1;
    iu8 *zbuf = d;                                           /* los IDAT se juntan aquí mismo, al principio del archivo */
    while (pos + 12 <= n) {
        iu32 len = be32i(d + pos);
        const iu8 *t = d + pos + 4;
        iu8 *body = d + pos + 8;
        if (len > n || pos + 12 + len > n) break;
        if (t[0] == 'I' && t[1] == 'H' && t[2] == 'D' && t[3] == 'R' && len >= 13) {
            w = be32i(body); h = be32i(body + 4); depth = body[8]; ctype = body[9]; interlace = body[12]; have_ihdr = 1;
        } else if (t[0] == 'P' && t[1] == 'L' && t[2] == 'T' && t[3] == 'E') {
            npal = (int)(len / 3); if (npal > 256) npal = 256;
            for (int i = 0; i < npal * 3; i++) png_pal[i] = body[i];
        } else if (t[0] == 't' && t[1] == 'R' && t[2] == 'N' && t[3] == 'S') {
            if (ctype == 3) { for (iu32 i = 0; i < len && i < 256; i++) png_alpha[i] = body[i]; }
            else if (ctype == 0 && len >= 2) trns_gray = (body[0] << 8) | body[1];
        } else if (t[0] == 'I' && t[1] == 'D' && t[2] == 'A' && t[3] == 'T') {
            for (iu32 i = 0; i < len; i++) zbuf[idat + i] = body[i];     /* idat <= posición actual: no pisa lo que falta leer */
            idat += len;
        } else if (t[0] == 'I' && t[1] == 'E' && t[2] == 'N' && t[3] == 'D') break;
        pos += 12 + len;
    }
    if (!have_ihdr || w == 0 || h == 0) return IMG_CORRUPT;
    if (interlace) return IMG_UNSUPPORTED;
    if (w > IMG_MAXW_SRC) return IMG_TOO_BIG;
    int chans = ctype == 0 ? 1 : ctype == 2 ? 3 : ctype == 3 ? 1 : ctype == 4 ? 2 : ctype == 6 ? 4 : 0;
    if (!chans || (depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16)) return IMG_UNSUPPORTED;
    if (ctype == 3 && depth == 16) return IMG_UNSUPPORTED;
    iu32 bpp_bits = (iu32)chans * (iu32)depth;
    iu32 rowbytes = (w * bpp_bits + 7) / 8;
    if (h > IMG_RAW_MAX || (rowbytes + 1) > IMG_RAW_MAX / h) return IMG_TOO_BIG;
    long got = inflate_zlib(zbuf, idat, img_raw, IMG_RAW_MAX);
    if (got == -2) return IMG_TOO_BIG;
    if (got < 0 || (iu32)got < (rowbytes + 1) * h) return IMG_CORRUPT;

    int dw, dh;
    fit_size((int)w, (int)h, wt, &dw, &dh);
    if ((iu32)(dw * dh) > out_cap) return IMG_TOO_BIG;
    if (!sc_start((int)w, (int)h, dw, dh, out, bg)) return IMG_TOO_BIG;
    static iu8 rgb[IMG_MAXW_SRC * 3];
    iu32 bpp = bpp_bits < 8 ? 1 : bpp_bits / 8;                 /* bytes por píxel para los filtros */
    iu8 *prev = 0;
    int bgr = (int)((bg >> 16) & 255), bgg = (int)((bg >> 8) & 255), bgb = (int)(bg & 255);
    for (iu32 y = 0; y < h; y++) {
        iu8 *row = img_raw + y * (rowbytes + 1);
        int f = row[0];
        iu8 *px = row + 1;
        for (iu32 i = 0; i < rowbytes; i++) {
            int a = i >= bpp ? px[i - bpp] : 0, b = prev ? prev[i] : 0, c = (prev && i >= bpp) ? prev[i - bpp] : 0, v = px[i];
            switch (f) {
            case 1: v += a; break;
            case 2: v += b; break;
            case 3: v += (a + b) >> 1; break;
            case 4: v += png_paeth(a, b, c); break;
            default: break;
            }
            px[i] = (iu8)v;
        }
        prev = px;
        for (iu32 x = 0; x < w; x++) {
            int r, g, bl, al = 255;
            if (depth == 8) {
                const iu8 *p = px + x * (iu32)chans;
                if (ctype == 0) { r = g = bl = p[0]; if (trns_gray >= 0 && p[0] == (trns_gray & 255)) al = 0; }
                else if (ctype == 2) { r = p[0]; g = p[1]; bl = p[2]; }
                else if (ctype == 3) { int k = p[0] < npal ? p[0] : 0; r = png_pal[3 * k]; g = png_pal[3 * k + 1]; bl = png_pal[3 * k + 2]; al = png_alpha[p[0]]; }
                else if (ctype == 4) { r = g = bl = p[0]; al = p[1]; }
                else { r = p[0]; g = p[1]; bl = p[2]; al = p[3]; }
            } else if (depth == 16) {
                const iu8 *p = px + x * (iu32)chans * 2;
                if (ctype == 0) { r = g = bl = p[0]; }
                else if (ctype == 2) { r = p[0]; g = p[2]; bl = p[4]; }
                else if (ctype == 4) { r = g = bl = p[0]; al = p[2]; }
                else { r = p[0]; g = p[2]; bl = p[4]; al = p[6]; }
            } else {                                            /* 1, 2 o 4 bits: gris o paleta */
                iu32 bit = x * (iu32)depth;
                int v = (px[bit >> 3] >> (8 - depth - (int)(bit & 7))) & ((1 << depth) - 1);
                if (ctype == 3) { int k = v < npal ? v : 0; r = png_pal[3 * k]; g = png_pal[3 * k + 1]; bl = png_pal[3 * k + 2]; al = png_alpha[v]; }
                else { r = g = bl = v * 255 / ((1 << depth) - 1); }
            }
            if (al < 255) { r = (r * al + bgr * (255 - al)) / 255; g = (g * al + bgg * (255 - al)) / 255; bl = (bl * al + bgb * (255 - al)) / 255; }
            rgb[3 * x] = (iu8)r; rgb[3 * x + 1] = (iu8)g; rgb[3 * x + 2] = (iu8)bl;
        }
        sc_row((int)y, rgb);
    }
    sc_end();
    *ow = dw; *oh = dh;
    return IMG_OK;
}

/* ---------- JPEG (secuencial, Huffman) ---------- */

struct jhuff { int maxcode[18]; int valptr[17]; int mincode[17]; iu8 vals[256]; int ok; };

static const iu8 jzz[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};

static const int jct[8][8] = {
    { 1448, 2009, 1892, 1703, 1448, 1138, 784, 400 }, { 1448, 1703, 784, -400, -1448, -2009, -1892, -1138 },
    { 1448, 1138, -784, -2009, -1448, 400, 1892, 1703 }, { 1448, 400, -1892, -1138, 1448, 1703, -784, -2009 },
    { 1448, -400, -1892, 1138, 1448, -1703, -784, 2009 }, { 1448, -1138, -784, 2009, -1448, -400, 1892, -1703 },
    { 1448, -1703, 784, 400, -1448, 2009, -1892, 1138 }, { 1448, -2009, 1892, -1703, 1448, -1138, 784, -400 }
};

static struct {
    const iu8 *d; iu32 n, pos;
    iu32 bits; int nbits; int marker; int err;
    iu16 qt[4][64];
    struct jhuff dc[4], ac[4];
    int w, h, ncomp, hmax, vmax, ri;
    struct { int id, h, v, tq, td, ta, pred; } c[3];
} jp;

static iu8 jplane[3][16 * IMG_MAXW_SRC];

static int jbit(void)
{
    if (jp.nbits == 0) {
        if (jp.marker || jp.pos >= jp.n) { jp.bits = 0; jp.nbits = 8; if (jp.pos >= jp.n) jp.err = 1; }
        else {
            int b = jp.d[jp.pos++];
            if (b == 0xFF) {
                int b2 = jp.pos < jp.n ? jp.d[jp.pos] : 0;
                if (b2 == 0) jp.pos++;
                else { jp.marker = b2; b = 0; }                  /* marcador: se rellenan ceros hasta que lo consuman */
            }
            jp.bits = (iu32)b; jp.nbits = 8;
        }
    }
    jp.nbits--;
    return (int)((jp.bits >> jp.nbits) & 1);
}

static int jbits(int n)
{
    int v = 0;
    while (n--) v = (v << 1) | jbit();
    return v;
}

static int jextend(int v, int t) { return (t && v < (1 << (t - 1))) ? v - (1 << t) + 1 : v; }

static int jdecode(const struct jhuff *h)
{
    int code = 0;
    for (int l = 1; l <= 16; l++) {
        code = (code << 1) | jbit();
        if (h->maxcode[l] >= 0 && code <= h->maxcode[l] && code >= h->mincode[l]) return h->vals[h->valptr[l] + code - h->mincode[l]];
        if (jp.err) return 0;
    }
    jp.err = 1;
    return 0;
}

static void jbuild(struct jhuff *h, const iu8 *counts, const iu8 *vals, int nv)
{
    int code = 0, k = 0;
    for (int i = 0; i < nv && i < 256; i++) h->vals[i] = vals[i];
    for (int l = 1; l <= 16; l++) {
        h->valptr[l] = k;
        h->mincode[l] = code;
        code += counts[l - 1];
        k += counts[l - 1];
        h->maxcode[l] = counts[l - 1] ? code - 1 : -1;
        code <<= 1;
    }
    h->ok = 1;
}

static void jblock(int ci, iu8 *dst, int stride)
{
    int blk[64], tmp[64];
    for (int i = 0; i < 64; i++) blk[i] = 0;
    int t = jdecode(&jp.dc[jp.c[ci].td]);
    int diff = t ? jextend(jbits(t), t) : 0;
    jp.c[ci].pred += diff;
    blk[0] = jp.c[ci].pred * jp.qt[jp.c[ci].tq][0];
    for (int k = 1; k < 64 && !jp.err;) {
        int rs = jdecode(&jp.ac[jp.c[ci].ta]), r = rs >> 4, s = rs & 15;
        if (s == 0) { if (r == 15) { k += 16; continue; } break; }
        k += r;
        if (k > 63) { jp.err = 1; break; }
        blk[jzz[k]] = jextend(jbits(s), s) * jp.qt[jp.c[ci].tq][k];
        k++;
    }
    for (int y = 0; y < 8; y++)                                  /* filas */
        for (int x = 0; x < 8; x++) {
            int s = 0;
            for (int u = 0; u < 8; u++) s += jct[x][u] * blk[y * 8 + u];
            tmp[y * 8 + x] = s >> 12;
        }
    for (int x = 0; x < 8; x++)                                  /* columnas */
        for (int y = 0; y < 8; y++) {
            int s = 0;
            for (int v = 0; v < 8; v++) s += jct[y][v] * tmp[v * 8 + x];
            s = (s >> 12) + 128;
            dst[y * stride + x] = (iu8)(s < 0 ? 0 : s > 255 ? 255 : s);
        }
}

static int jclamp(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static int jpeg_decode(const iu8 *d, iu32 n, const struct want *wt, iu32 bg, iu32 *out, iu32 out_cap, int *ow, int *oh)
{
    (void)bg;
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return IMG_FORMAT;
    jp.d = d; jp.n = n; jp.pos = 2; jp.ri = 0; jp.ncomp = 0; jp.w = 0; jp.err = 0;
    for (int i = 0; i < 4; i++) { jp.dc[i].ok = jp.ac[i].ok = 0; for (int k = 0; k < 64; k++) jp.qt[i][k] = 1; }
    int have_sos = 0;
    while (jp.pos + 4 <= n && !have_sos) {
        if (d[jp.pos] != 0xFF) { jp.pos++; continue; }
        int m = d[jp.pos + 1];
        if (m == 0xFF) { jp.pos++; continue; }
        if (m == 0xD8 || m == 0x01 || (m >= 0xD0 && m <= 0xD7)) { jp.pos += 2; continue; }
        if (m == 0xD9) return IMG_CORRUPT;
        iu32 len = ((iu32)d[jp.pos + 2] << 8) | d[jp.pos + 3];
        iu32 seg = jp.pos + 4, end = jp.pos + 2 + len;
        if (len < 2 || end > n) return IMG_CORRUPT;
        if (m == 0xDB) {
            while (seg < end) {
                int pq = d[seg] >> 4, tq = d[seg] & 15; seg++;
                if (tq > 3) return IMG_CORRUPT;
                for (int k = 0; k < 64; k++) {
                    if (seg + (iu32)(pq ? 2 : 1) > end) return IMG_CORRUPT;
                    jp.qt[tq][k] = pq ? (iu16)((d[seg] << 8) | d[seg + 1]) : d[seg];
                    seg += pq ? 2 : 1;
                }
            }
        } else if (m == 0xC4) {
            while (seg + 17 <= end) {
                int tc = d[seg] >> 4, th = d[seg] & 15; seg++;
                if (th > 3 || tc > 1) return IMG_CORRUPT;
                int total = 0;
                for (int i = 0; i < 16; i++) total += d[seg + i];
                if (total > 256 || seg + 16 + (iu32)total > end) return IMG_CORRUPT;
                jbuild(tc ? &jp.ac[th] : &jp.dc[th], d + seg, d + seg + 16, total);
                seg += 16 + (iu32)total;
            }
        } else if (m == 0xC0 || m == 0xC1) {
            if (len < 8 || d[seg] != 8) return IMG_UNSUPPORTED;
            jp.h = (d[seg + 1] << 8) | d[seg + 2]; jp.w = (d[seg + 3] << 8) | d[seg + 4]; jp.ncomp = d[seg + 5];
            if (jp.w < 1 || jp.h < 1) return IMG_CORRUPT;
            if (jp.w > IMG_MAXW_SRC) return IMG_TOO_BIG;
            if ((jp.ncomp != 1 && jp.ncomp != 3) || len < 8 + 3 * (iu32)jp.ncomp) return IMG_UNSUPPORTED;
            jp.hmax = jp.vmax = 1;
            for (int i = 0; i < jp.ncomp; i++) {
                jp.c[i].id = d[seg + 6 + 3 * i]; jp.c[i].h = d[seg + 7 + 3 * i] >> 4; jp.c[i].v = d[seg + 7 + 3 * i] & 15; jp.c[i].tq = d[seg + 8 + 3 * i];
                if (jp.c[i].h < 1 || jp.c[i].h > 2 || jp.c[i].v < 1 || jp.c[i].v > 2 || jp.c[i].tq > 3) return IMG_UNSUPPORTED;
                if (jp.c[i].h > jp.hmax) jp.hmax = jp.c[i].h;
                if (jp.c[i].v > jp.vmax) jp.vmax = jp.c[i].v;
            }
        } else if (m == 0xC2 || (m >= 0xC3 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)) {
            return IMG_UNSUPPORTED;                              /* progresivo, sin pérdida, aritmético */
        } else if (m == 0xDD) {
            jp.ri = (d[seg] << 8) | d[seg + 1];
        } else if (m == 0xDA) {
            int ns = d[seg];
            if (!jp.w || ns != jp.ncomp || len < 6 + 2 * (iu32)ns) return IMG_CORRUPT;
            for (int i = 0; i < ns; i++) {
                int id = d[seg + 1 + 2 * i], tt = d[seg + 2 + 2 * i], k;
                for (k = 0; k < jp.ncomp; k++) if (jp.c[k].id == id) break;
                if (k == jp.ncomp || (tt >> 4) > 3 || (tt & 15) > 3) return IMG_CORRUPT;
                jp.c[k].td = tt >> 4; jp.c[k].ta = tt & 15;
                if (!jp.dc[jp.c[k].td].ok || !jp.ac[jp.c[k].ta].ok) return IMG_CORRUPT;
            }
            have_sos = 1;
        }
        jp.pos = end;
    }
    if (!have_sos) return IMG_CORRUPT;

    int dw, dh;
    fit_size(jp.w, jp.h, wt, &dw, &dh);
    if ((iu32)(dw * dh) > out_cap) return IMG_TOO_BIG;
    if (!sc_start(jp.w, jp.h, dw, dh, out, bg)) return IMG_TOO_BIG;

    int mcu_w = 8 * jp.hmax, mcu_h = 8 * jp.vmax;
    int mcus_x = (jp.w + mcu_w - 1) / mcu_w, mcus_y = (jp.h + mcu_h - 1) / mcu_h;
    int plane_stride = mcus_x * mcu_w;
    if (plane_stride > IMG_MAXW_SRC + 16) return IMG_TOO_BIG;
    static iu8 rgb[IMG_MAXW_SRC * 3];
    jp.bits = 0; jp.nbits = 0; jp.marker = 0;
    for (int i = 0; i < jp.ncomp; i++) jp.c[i].pred = 0;
    int since_restart = 0;
    for (int my = 0; my < mcus_y && !jp.err; my++) {
        for (int mx = 0; mx < mcus_x && !jp.err; mx++) {
            if (jp.ri && since_restart == jp.ri) {               /* marcador de reinicio */
                jp.nbits = 0;
                if (!jp.marker) { while (jp.pos + 1 < jp.n && !(jp.d[jp.pos] == 0xFF && jp.d[jp.pos + 1] >= 0xD0 && jp.d[jp.pos + 1] <= 0xD7)) jp.pos++; jp.pos += 2; }
                jp.marker = 0; jp.bits = 0;
                for (int i = 0; i < jp.ncomp; i++) jp.c[i].pred = 0;
                since_restart = 0;
            }
            for (int ci = 0; ci < jp.ncomp; ci++)
                for (int v = 0; v < jp.c[ci].v; v++)
                    for (int h = 0; h < jp.c[ci].h; h++) {
                        int bx = (mx * jp.c[ci].h + h) * 8, by = v * 8;
                        int cstride = plane_stride * jp.c[ci].h / jp.hmax + 8;
                        (void)cstride;
                        jblock(ci, &jplane[ci][by * (plane_stride) + bx], plane_stride);
                    }
            since_restart++;
        }
        if (jp.err) break;
        for (int y = 0; y < mcu_h; y++) {
            int sy = my * mcu_h + y;
            if (sy >= jp.h) break;
            for (int x = 0; x < jp.w; x++) {
                int Y = jplane[0][(y * jp.c[0].v / jp.vmax) * plane_stride + x * jp.c[0].h / jp.hmax];
                if (jp.ncomp == 1) { rgb[3 * x] = rgb[3 * x + 1] = rgb[3 * x + 2] = (iu8)Y; continue; }
                int cb = jplane[1][(y * jp.c[1].v / jp.vmax) * plane_stride + x * jp.c[1].h / jp.hmax] - 128;
                int cr = jplane[2][(y * jp.c[2].v / jp.vmax) * plane_stride + x * jp.c[2].h / jp.hmax] - 128;
                rgb[3 * x] = (iu8)jclamp(Y + ((91881 * cr) >> 16));
                rgb[3 * x + 1] = (iu8)jclamp(Y - ((22554 * cb + 46802 * cr) >> 16));
                rgb[3 * x + 2] = (iu8)jclamp(Y + ((116130 * cb) >> 16));
            }
            sc_row(sy, rgb);
        }
    }
    if (jp.err && jp.pos >= jp.n) { /* archivo cortado: se enseña lo que se pudo */ }
    sc_end();
    *ow = dw; *oh = dh;
    return IMG_OK;
}

/* ---------- Punto de entrada ---------- */

/* Decodifica (y reduce) una imagen PNG o JPEG. 'd' puede modificarse (el PNG junta aquí sus bloques). */
static int img_decode(iu8 *d, iu32 n, const struct want *wt, iu32 bg, iu32 *out, iu32 out_cap, int *ow, int *oh)
{
    if (n >= 8 && d[0] == 0x89 && d[1] == 'P') return png_decode(d, n, wt, bg, out, out_cap, ow, oh);
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8) return jpeg_decode(d, n, wt, bg, out, out_cap, ow, oh);
    return IMG_FORMAT;
}

#endif
