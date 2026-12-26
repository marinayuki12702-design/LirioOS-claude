/* Motor de JavaScript de LirioOS, escrito desde cero (sin librerías): analizador, intérprete de árbol con recolector
 * de basura que compacta, y una biblioteca básica (Object, Array, String, Number, Math, JSON, Error...).
 * Cubre un JavaScript "de ES5 más algunas cosas de ES6": var/let/const, funciones, flechas, closures, objetos con
 * prototipos, arrays, plantillas, spread, try/catch/finally, switch, for/for-in/for-of, ?. y ??.
 * NO hay: clases con herencia compleja, generadores, async/await, promesas, expresiones regulares, getters/setters,
 * Symbol, Map/Set, módulos. Las cadenas son bytes UTF-8 (length cuenta bytes). Los números son double.
 * Sirve tanto dentro de LirioOS como en el equipo (para las pruebas): solo necesita typedefs propios. */

#ifndef LIRIO_JS_H
#define LIRIO_JS_H

typedef unsigned char ju8; typedef unsigned short ju16; typedef unsigned int ju32;

#ifndef JS_HEAP_SZ
#define JS_HEAP_SZ (320u * 1024u)
#endif
#define JS_MAX_OBJ   3072
#define JS_MAX_STR   5120
#define JS_MAX_NODES 6000
#define JS_MAX_NUMS  600
#define JS_VS_SZ     2400
#ifndef JS_MAX_DEPTH
#define JS_MAX_DEPTH 24
#endif
#define JS_NONE      0xFFFFFFFFu

enum { T_UNDEF, T_NULL, T_BOOL, T_NUM, T_STR, T_OBJ };
typedef struct { ju32 t; union { double n; ju32 r; } u; } Val;

static void (*js_out)(const char *s, ju32 n);          /* console.log, alert... (lo pone quien usa el motor) */

/* ---------- utilidades ---------- */
static ju32 js_len(const char *s) { ju32 n = 0; while (s[n]) n++; return n; }
static void js_cpy(void *d, const void *s, ju32 n) { ju8 *a = d; const ju8 *b = s; while (n--) *a++ = *b++; }
static void js_mv(void *d, const void *s, ju32 n)   /* memmove */
{
    ju8 *a = d; const ju8 *b = s;
    if (a < b) { while (n--) *a++ = *b++; } else { a += n; b += n; while (n--) *--a = *--b; }
}
static int js_eqn(const char *a, const char *b, ju32 n) { for (ju32 i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }

static Val vundef(void) { Val v; v.t = T_UNDEF; v.u.n = 0; return v; }
static Val vnull(void) { Val v; v.t = T_NULL; v.u.n = 0; return v; }
static Val vbool(int b) { Val v; v.t = T_BOOL; v.u.n = 0; v.u.r = b ? 1 : 0; return v; }
static Val vnum(double d) { Val v; v.t = T_NUM; v.u.n = d; return v; }
static Val vstr(ju32 r) { Val v; v.t = T_STR; v.u.n = 0; v.u.r = r; return v; }
static Val vobj(ju32 r) { Val v; v.t = T_OBJ; v.u.n = 0; v.u.r = r; return v; }

/* ---------- aritmética en coma flotante con el x87 (sin libm) ---------- */
typedef long double jld;
static jld x_log2(jld x) { jld r; __asm__("fld1; fxch; fyl2x" : "=t"(r) : "0"(x)); return r; }
static jld x_exp2(jld x) { jld r; __asm__("fld %%st(0); frndint; fxch; fsub %%st(1), %%st; f2xm1; fld1; faddp; fscale; fstp %%st(1)" : "=t"(r) : "0"(x) : "st(1)"); return r; }
static jld x_sin(jld x) { jld r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
static jld x_cos(jld x) { jld r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
static jld x_sqrt(jld x) { jld r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
static jld x_atan2(jld y, jld x) { jld r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
static jld x_ln2(void) { return 0.693147180559945309417232121458176568L; }
static int js_isnan(double x) { return x != x; }
static int js_isinf(double x) { return x - x != 0 && x == x; }
static double js_floor(double x)
{
    if (x != x || x >= 4503599627370496.0 || x <= -4503599627370496.0) return x;
    long long i = (long long)x;
    double r = (double)i;
    if (r > x) r -= 1.0;
    return r;
}
static double js_ceil(double x) { double f = js_floor(x); return f < x ? f + 1.0 : f; }
static double js_trunc(double x) { return x < 0 ? js_ceil(x) : js_floor(x); }
static double js_inf(void) { double z = 0; return 1.0 / z; }
static double js_nan(void) { double z = 0; return z / z; }
static double js_fmod(double a, double b)
{
    if (b == 0 || js_isinf(a) || a != a || b != b) return js_nan();
    if (js_isinf(b)) return a;
    double q = js_trunc(a / b);
    double r = a - q * b;
    if (js_floor(r) == r && js_floor(a) == a && js_floor(b) == b) return r;          /* enteros: exacto salvo desbordes */
    jld ar = a < 0 ? -(jld)a : (jld)a, br = b < 0 ? -(jld)b : (jld)b;
    while (ar >= br) { jld t = br; while (t * 2 <= ar) t *= 2; ar -= t; }
    return a < 0 ? -(double)ar : (double)ar;
}
static double js_pow(double x, double y)
{
    if (y == 0) return 1;
    if (x != x || y != y) return js_nan();
    if (js_isinf(y)) { double ax = x < 0 ? -x : x; if (ax == 1) return js_nan(); return (ax > 1) == (y > 0) ? js_inf() : 0; }
    if (js_floor(y) == y && y >= -1024 && y <= 1024) {
        jld r = 1, b = x; long n = (long)(y < 0 ? -y : y);
        while (n) { if (n & 1) r *= b; b *= b; n >>= 1; }
        return y < 0 ? (double)(1 / r) : (double)r;
    }
    if (x < 0) return js_nan();
    if (x == 0) return y > 0 ? 0 : js_inf();
    return (double)x_exp2((jld)y * x_log2((jld)x));
}
static double js_ln(double x) { if (x < 0 || x != x) return js_nan(); if (x == 0) return -js_inf(); return (double)(x_log2((jld)x) * x_ln2()); }
static double js_exp(double x) { return (double)x_exp2((jld)x * 1.442695040888963407359924681001892137L); }
static double js_sqrt(double x) { if (x < 0 || x != x) return js_nan(); return (double)x_sqrt((jld)x); }
static const jld js_p10[28] = { 1e0L, 1e1L, 1e2L, 1e3L, 1e4L, 1e5L, 1e6L, 1e7L, 1e8L, 1e9L, 1e10L, 1e11L, 1e12L, 1e13L, 1e14L, 1e15L, 1e16L, 1e17L,
    1e18L, 1e19L, 1e20L, 1e21L, 1e22L, 1e23L, 1e24L, 1e25L, 1e26L, 1e27L };
static jld js_pow10(int e)
{
    if (e < 0) return 1 / js_pow10(-e);
    jld r = 1;
    while (e > 27) { r *= 1e27L; e -= 27; }
    return r * js_p10[e];
}

static ju32 js_s2num_fwd(const char *s, ju32 n, double *out);
/* número -> texto como JavaScript (la representación más corta que vuelve al mismo número) */
static ju32 js_num2s(double x, char *out)
{
    ju32 n = 0;
    if (x != x) { js_cpy(out, "NaN", 4); return 3; }
    if (x == 0) { out[0] = '0'; out[1] = 0; return 1; }
    if (x < 0) { out[n++] = '-'; x = -x; }
    if (js_isinf(x)) { js_cpy(out + n, "Infinity", 9); return n + 8; }
    if (x < 9007199254740992.0 && js_floor(x) == x) {
        char t[24]; int k = 0; jld lv = (jld)x;
        while (lv >= 1) { jld q = (jld)js_floor((double)(lv / 10)); int d = (int)(lv - q * 10 + 0.5L); if (d >= 10) { d -= 10; q += 1; } t[k++] = (char)('0' + d); lv = q; }
        while (k) out[n++] = t[--k];
        out[n] = 0;
        return n;
    }
    int e10 = (int)js_floor((double)(x_log2((jld)x) * 0.30102999566398119521L));
    jld m = (jld)x / js_pow10(e10);
    while (m >= 10) { m /= 10; e10++; }
    while (m < 1) { m *= 10; e10--; }
    unsigned long long digs = (unsigned long long)(m * 1e16L + 0.5L);
    if (digs >= 100000000000000000ULL) { digs = 10000000000000000ULL; e10++; }
    char dg[20];
    { unsigned long long v = digs; for (int i = 16; i >= 0; i--) { unsigned long long q = (unsigned long long)((jld)v / 10); int d = (int)(v - q * 10); dg[i] = (char)('0' + d); v = q; } }
    char cd[20]; int p, e = e10;
    for (p = 1; p <= 17; p++) {
        int ee = e10;
        for (int i = 0; i < 17; i++) cd[i] = dg[i];
        if (p < 17 && dg[p] >= '5') {
            int i = p - 1;
            while (i >= 0 && cd[i] == '9') { cd[i] = '0'; i--; }
            if (i >= 0) cd[i]++; else { for (int k = 16; k > 0; k--) cd[k] = cd[k - 1]; cd[0] = '1'; ee++; }
        }
        char tb[40]; int tn = 0;
        tb[tn++] = cd[0]; if (p > 1) tb[tn++] = '.';
        for (int i = 1; i < p; i++) tb[tn++] = cd[i];
        tb[tn++] = 'e';
        int ae = ee; if (ae < 0) { tb[tn++] = '-'; ae = -ae; }
        char t2[8]; int k = 0; if (!ae) t2[k++] = '0'; while (ae) { t2[k++] = (char)('0' + ae % 10); ae /= 10; }
        while (k) tb[tn++] = t2[--k];
        double back = 0; js_s2num_fwd(tb, (ju32)tn, &back);
        e = ee;
        if (back == x) break;
    }
    if (p > 17) p = 17;
    while (p > 1 && cd[p - 1] == '0') p--;
    if (e >= 0 && e < 21) {
        if (p <= e + 1) { for (int i = 0; i < p; i++) out[n++] = cd[i]; for (int i = p; i < e + 1; i++) out[n++] = '0'; }
        else { for (int i = 0; i <= e; i++) out[n++] = cd[i]; out[n++] = '.'; for (int i = e + 1; i < p; i++) out[n++] = cd[i]; }
    } else if (e < 0 && e >= -6) {
        out[n++] = '0'; out[n++] = '.';
        for (int i = 0; i < -e - 1; i++) out[n++] = '0';
        for (int i = 0; i < p; i++) out[n++] = cd[i];
    } else {
        out[n++] = cd[0];
        if (p > 1) { out[n++] = '.'; for (int i = 1; i < p; i++) out[n++] = cd[i]; }
        out[n++] = 'e'; out[n++] = e < 0 ? '-' : '+';
        int ae = e < 0 ? -e : e;
        char t[6]; int k = 0;
        while (ae) { t[k++] = (char)('0' + ae % 10); ae /= 10; }
        while (k) out[n++] = t[--k];
    }
    out[n] = 0;
    return n;
}

/* texto -> número (decimal con parte decimal y exponente). Devuelve cuántos caracteres leyó (0 = ninguno). */
static ju32 js_s2num(const char *s, ju32 n, double *out)
{
    ju32 i = 0;
    int neg = 0;
    if (i < n && (s[i] == '+' || s[i] == '-')) { neg = s[i] == '-'; i++; }
    unsigned long long mant = 0; int digits = 0, dexp = 0, any = 0;
    while (i < n && s[i] >= '0' && s[i] <= '9') { any = 1; if (digits < 19) { mant = mant * 10 + (unsigned long long)(s[i] - '0'); if (mant) digits++; } else dexp++; i++; }
    if (i < n && s[i] == '.') {
        i++;
        while (i < n && s[i] >= '0' && s[i] <= '9') { any = 1; if (digits < 19) { mant = mant * 10 + (unsigned long long)(s[i] - '0'); if (mant) digits++; dexp--; } i++; }
    }
    if (!any) {
        if (n - i >= 8 && js_eqn(s + i, "Infinity", 8)) { *out = neg ? -js_inf() : js_inf(); return i + 8; }
        return 0;
    }
    if (i < n && (s[i] == 'e' || s[i] == 'E')) {
        ju32 j = i + 1; int eneg = 0, ev = 0, eany = 0;
        if (j < n && (s[j] == '+' || s[j] == '-')) { eneg = s[j] == '-'; j++; }
        while (j < n && s[j] >= '0' && s[j] <= '9') { eany = 1; if (ev < 100000) ev = ev * 10 + (s[j] - '0'); j++; }
        if (eany) { dexp += eneg ? -ev : ev; i = j; }
    }
    jld v = (jld)mant;
    if (mant == 0) v = 0;
    else if (dexp > 0) { if (dexp > 4950) v = js_inf(); else v *= js_pow10(dexp); }
    else if (dexp < 0) { if (dexp < -4950) v = 0; else v /= js_pow10(-dexp); }
    *out = neg ? -(double)v : (double)v;
    return i;
}

static ju32 js_s2num_fwd(const char *s, ju32 n, double *out) { return js_s2num(s, n, out); }

/* ======================= montón, cadenas y objetos ======================= */
struct hb { ju32 size; ju32 fl; };                       /* fl: 1 usado, 2 marca, 4 fijo (no se libera), 8 cadena, 16 props, 32 elems */
static ju8 js_heap[JS_HEAP_SZ] __attribute__((aligned(8)));
#define HB(o) ((struct hb *)(js_heap + (o)))

enum { OB_PLAIN, OB_ARR, OB_FN, OB_NATIVE, OB_BOUND, OB_ENV };
struct Prop { ju32 key; ju32 fl; Val v; };
struct Obj { ju8 used, mark, cls, pad; ju32 proto, np, pcap, props, ne, ecap, elems, node, env, nid; Val bthis; };
static struct Obj js_objs[JS_MAX_OBJ];
static Val js_vs[JS_VS_SZ];
static ju32 js_vsp;
static int js_thr;                                       /* hay una excepción en vuelo */
static Val js_exc;
static int js_stress, js_inited;
static Val js_ret;
static ju32 js_nobjs_hint, js_scnt;
static int (*js_hostget)(ju32 oi, Val key, Val *out);      /* objetos del anfitrión (pad = 1): propiedades con efectos */
static int (*js_hostset)(ju32 oi, Val key, Val v);

/* objetos y cadenas que viven siempre */
static ju32 G_glob, P_obj, P_arr, P_fn, P_str, P_num, P_bool, P_err;
static ju32 S_length, S_proto, S_ctor, S_message, S_name, S_this, S_toString, S_valueOf, S_empty, S_undefined, S_null, S_true, S_false,
            S_object, S_function, S_number, S_string, S_boolean, S_args, S_value;

static ju32 js_mstk[JS_MAX_OBJ], js_msp;
static void mk_val(Val v);
static void mk_obj(ju32 i) { struct Obj *o = &js_objs[i]; if (o->mark) return; o->mark = 1; js_mstk[js_msp++] = i; }
static void mk_val(Val v) { if (v.t == T_STR) HB(v.u.r)->fl |= 2; else if (v.t == T_OBJ) mk_obj(v.u.r); }

static int js_nogc;
static void js_gc(void)
{
    if (js_nogc) return;
    js_msp = 0;
    ju32 roots[] = { G_glob, P_obj, P_arr, P_fn, P_str, P_num, P_bool, P_err };
    for (ju32 i = 0; i < sizeof roots / sizeof roots[0]; i++) if (js_inited) mk_obj(roots[i]);
    for (ju32 i = 0; i < js_vsp; i++) mk_val(js_vs[i]);
    mk_val(js_exc); mk_val(js_ret);
    while (js_msp) {
        struct Obj *o = &js_objs[js_mstk[--js_msp]];
        if (o->proto != JS_NONE) mk_obj(o->proto);
        if (o->props) {
            HB(o->props)->fl |= 2;
            struct Prop *p = (struct Prop *)(js_heap + o->props + 8);
            for (ju32 k = 0; k < o->np; k++) { HB(p[k].key)->fl |= 2; mk_val(p[k].v); }
        }
        if (o->elems) {
            HB(o->elems)->fl |= 2;
            Val *e = (Val *)(js_heap + o->elems + 8);
            for (ju32 k = 0; k < o->ne; k++) mk_val(e[k]);
        }
        if (o->cls == OB_FN) { if (o->env != JS_NONE) mk_obj(o->env); }
        else if (o->cls == OB_BOUND) { mk_obj(o->env); if (o->node != JS_NONE) mk_obj(o->node); mk_val(o->bthis); }
    }
    for (ju32 i = 0; i < JS_MAX_OBJ; i++) if (js_objs[i].used) { if (js_objs[i].mark) js_objs[i].mark = 0; else js_objs[i].used = 0; }
    ju32 o = 8, prev = 0;
    while (o < JS_HEAP_SZ) {
        struct hb *b = HB(o);
        ju32 sz = b->size;
        if (b->fl & 1) { if (b->fl & 6) { b->fl &= ~2u; prev = 0; } else b->fl = 0; }
        if (!(b->fl & 1)) { if (prev) { HB(prev)->size += sz; o += sz; continue; } prev = o; }
        o += sz;
    }
}

static ju32 js_halloc(ju32 bytes, ju32 fl)
{
    ju32 n = (bytes + 8 + 7) & ~7u;
    for (int pass = 0; pass < 2; pass++) {
        if (js_stress && pass == 0 && js_inited && ++js_scnt % (ju32)js_stress == 0) js_gc();
        for (ju32 o = 8; o < JS_HEAP_SZ; ) {
            struct hb *b = HB(o);
            if (!(b->fl & 1) && b->size >= n) {
                if (b->size - n >= 16) { struct hb *r = HB(o + n); r->size = b->size - n; r->fl = 0; b->size = n; }
                b->fl = 1 | fl;
                return o;
            }
            o += b->size;
        }
        if (pass == 0) js_gc();
    }
    return 0;
}

static void js_throw_err(const char *kind, const char *msg);
static Val js_oom(void) { js_throw_err("RangeError", "memoria agotada"); return vundef(); }

static void js_push(Val v) { if (js_vsp >= JS_VS_SZ - 2) { if (!js_thr) { js_thr = 1; js_exc = vundef(); } return; } js_vs[js_vsp++] = v; }

/* ---------- cadenas ---------- */
#define SLEN(r) (*(ju32 *)(js_heap + (r) + 8))
#define SCH(r)  ((char *)(js_heap + (r) + 12))
static ju32 js_snew_raw(const char *s, ju32 n, ju32 fl)
{
    ju32 r = js_halloc(4 + n + 1, 8 | fl);
    if (!r) return 0;
    SLEN(r) = n;
    if (s) js_cpy(SCH(r), s, n);
    SCH(r)[n] = 0;
    return r;
}
static Val js_str(const char *s, ju32 n)
{
    ju32 r = js_snew_raw(s, n, 0);
    if (!r) return js_oom();
    return vstr(r);
}
static Val js_cstr(const char *s) { return js_str(s, js_len(s)); }
static ju32 js_atom(const char *s) { return js_snew_raw(s, js_len(s), 4); }          /* permanente */
static ju32 js_atomn(const char *s, ju32 n) { return js_snew_raw(s, n, 4); }
static int skeq(ju32 a, ju32 b) { return a == b || (SLEN(a) == SLEN(b) && js_eqn(SCH(a), SCH(b), SLEN(a))); }

/* ---------- objetos ---------- */
static ju32 js_onew(ju32 cls, ju32 proto)
{
    for (int pass = 0; pass < 2; pass++) {
        if (js_stress && pass == 0 && js_inited && ++js_scnt % (ju32)js_stress == 0) js_gc();
        for (ju32 k = 0; k < JS_MAX_OBJ; k++) {
            ju32 i = (js_nobjs_hint + k) % JS_MAX_OBJ;
            if (!js_objs[i].used) {
                struct Obj *o = &js_objs[i];
                o->used = 1; o->mark = 0; o->pad = 0; o->cls = (ju8)cls; o->proto = proto; o->np = o->pcap = o->props = 0; o->ne = o->ecap = o->elems = 0;
                o->node = JS_NONE; o->env = JS_NONE; o->nid = 0; o->bthis = vundef();
                js_nobjs_hint = i + 1;
                return i;
            }
        }
        if (pass == 0) js_gc();
    }
    return JS_NONE;
}
static Val js_onewv(ju32 cls, ju32 proto)
{
    ju32 i = js_onew(cls, proto);
    if (i == JS_NONE) return js_oom();
    return vobj(i);
}

static struct Prop *js_pfind(struct Obj *o, ju32 key)
{
    if (!o->np) return 0;
    struct Prop *p = (struct Prop *)(js_heap + o->props + 8);
    for (ju32 k = 0; k < o->np; k++) if (skeq(p[k].key, key)) return &p[k];
    return 0;
}
static void js_padd(ju32 oi, ju32 key, Val v)
{
    js_push(vstr(key)); js_push(v);
    struct Obj *o = &js_objs[oi];
    if (o->np == o->pcap) {
        ju32 nc = o->pcap ? o->pcap * 2 : 4;
        ju32 nb = js_halloc(nc * (ju32)sizeof(struct Prop), 16);
        if (!nb) { js_vsp -= 2; js_oom(); return; }
        if (o->np) js_cpy(js_heap + nb + 8, js_heap + o->props + 8, o->np * (ju32)sizeof(struct Prop));
        o->props = nb; o->pcap = nc;
    }
    struct Prop *p = (struct Prop *)(js_heap + o->props + 8);
    p[o->np].key = key; p[o->np].fl = 0; p[o->np].v = v; o->np++;
    js_vsp -= 2;
}
static void js_eadd(ju32 oi, Val v)
{
    js_push(v);
    struct Obj *o = &js_objs[oi];
    if (o->ne == o->ecap) {
        ju32 nc = o->ecap ? o->ecap * 2 : 4;
        ju32 nb = js_halloc(nc * (ju32)sizeof(Val), 32);
        if (!nb) { js_vsp--; js_oom(); return; }
        if (o->ne) js_cpy(js_heap + nb + 8, js_heap + o->elems + 8, o->ne * (ju32)sizeof(Val));
        o->elems = nb; o->ecap = nc;
    }
    ((Val *)(js_heap + o->elems + 8))[o->ne++] = v;
    js_vsp--;
}
static Val js_arrnew(void) { return js_onewv(OB_ARR, P_arr); }

/* fijar propiedad propia (sin cadena de prototipos) */
static void js_setown(ju32 oi, ju32 key, Val v)
{
    struct Prop *p = js_pfind(&js_objs[oi], key);
    if (p) p->v = v; else js_padd(oi, key, v);
}
static void js_setc(ju32 oi, const char *name, Val v) { js_push(v); ju32 k = js_atom(name); if (!k) { js_vsp--; js_oom(); return; } js_vsp--; js_setown(oi, k, v); }

/* ---------- conversiones ---------- */
static Val js_call(Val fn, Val thisv, ju32 base, ju32 argc);       /* args en js_vs[base..base+argc) */
static Val js_callv(Val fn, Val thisv, Val a, Val b);
static Val js_get(Val o, Val key);
static Val js_getk(Val o, ju32 key) { return js_get(o, vstr(key)); }
static Val js_toprim(Val v);

static Val js_tostr(Val v)
{
    switch (v.t) {
    case T_STR: return v;
    case T_UNDEF: return vstr(S_undefined);
    case T_NULL: return vstr(S_null);
    case T_BOOL: return vstr(v.u.r ? S_true : S_false);
    case T_NUM: { char b[40]; ju32 n = js_num2s(v.u.n, b); return js_str(b, n); }
    default: { Val p = js_toprim(v); if (js_thr) return vundef(); if (p.t == T_OBJ) return js_str("[object Object]", 15); return js_tostr(p); }
    }
}
static int js_isws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }
static double js_str2num(ju32 r)
{
    const char *s = SCH(r); ju32 n = SLEN(r), i = 0;
    while (i < n && js_isws(s[i])) i++;
    while (n > i && js_isws(s[n - 1])) n--;
    if (i == n) return 0;
    if (n - i > 2 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
        double v = 0; for (ju32 k = i + 2; k < n; k++) { int d = s[k] <= '9' && s[k] >= '0' ? s[k] - '0' : (s[k] | 32) >= 'a' && (s[k] | 32) <= 'f' ? (s[k] | 32) - 'a' + 10 : -1; if (d < 0) return js_nan(); v = v * 16 + d; }
        return v;
    }
    double d; ju32 k = js_s2num(s + i, n - i, &d);
    if (!k || k != n - i) return js_nan();
    return d;
}
static double js_tonum(Val v)
{
    switch (v.t) {
    case T_NUM: return v.u.n;
    case T_UNDEF: return js_nan();
    case T_NULL: return 0;
    case T_BOOL: return v.u.r ? 1 : 0;
    case T_STR: return js_str2num(v.u.r);
    default: { Val p = js_toprim(v); if (js_thr) return 0; if (p.t == T_OBJ) return js_nan(); return js_tonum(p); }
    }
}
static int js_truthy(Val v)
{
    switch (v.t) {
    case T_UNDEF: case T_NULL: return 0;
    case T_BOOL: return v.u.r != 0;
    case T_NUM: return v.u.n == v.u.n && v.u.n != 0;
    case T_STR: return SLEN(v.u.r) != 0;
    default: return 1;
    }
}
static int js_isfn(Val v) { return v.t == T_OBJ && js_objs[v.u.r].cls >= OB_FN && js_objs[v.u.r].cls <= OB_BOUND; }
static int js_isarr(Val v) { return v.t == T_OBJ && js_objs[v.u.r].cls == OB_ARR; }
static ju32 js_toint(double d) { return d != d || d < 0 ? 0 : d > 4294967295.0 ? 4294967295u : (ju32)d; }
static double js_tointeger(double d) { if (d != d) return 0; return js_trunc(d); }

static int js_seq(Val a, Val b)
{
    if (a.t != b.t) return 0;
    switch (a.t) {
    case T_UNDEF: case T_NULL: return 1;
    case T_BOOL: return a.u.r == b.u.r;
    case T_NUM: return a.u.n == b.u.n;
    case T_STR: return skeq(a.u.r, b.u.r);
    default: return a.u.r == b.u.r;
    }
}
static int js_leq(Val a, Val b)
{
    if (a.t == b.t) return js_seq(a, b);
    if ((a.t == T_UNDEF || a.t == T_NULL) && (b.t == T_UNDEF || b.t == T_NULL)) return 1;
    if (a.t == T_UNDEF || a.t == T_NULL || b.t == T_UNDEF || b.t == T_NULL) return 0;
    if (a.t == T_OBJ) { Val p = js_toprim(a); if (js_thr || p.t == T_OBJ) return 0; return js_leq(p, b); }
    if (b.t == T_OBJ) { Val p = js_toprim(b); if (js_thr || p.t == T_OBJ) return 0; return js_leq(a, p); }
    return js_tonum(a) == js_tonum(b);
}

/* ---------- acceso a propiedades ---------- */
static int js_idxkey(Val k, ju32 *out)
{
    if (k.t == T_NUM) { double d = k.u.n; if (d >= 0 && d < 4294967295.0) { ju32 i = (ju32)d; if ((double)i == d) { *out = i; return 1; } } return 0; }
    if (k.t == T_STR) {
        ju32 n = SLEN(k.u.r); const char *s = SCH(k.u.r);
        if (!n || n > 9 || (s[0] == '0' && n > 1)) return 0;
        ju32 v = 0; for (ju32 i = 0; i < n; i++) { if (s[i] < '0' || s[i] > '9') return 0; v = v * 10 + (ju32)(s[i] - '0'); }
        *out = v; return 1;
    }
    return 0;
}
static Val js_fnproto(ju32 fi);
static ju32 js_nodes_name(ju32 node);
static ju32 js_nodes_name(ju32 node);
static Val js_get(Val o, Val key)
{
    ju32 idx, oi;
    if (o.t == T_UNDEF || o.t == T_NULL) { js_throw_err("TypeError", "No se puede leer una propiedad de undefined/null"); return vundef(); }
    if (o.t == T_STR) {
        if (js_idxkey(key, &idx)) { if (idx < SLEN(o.u.r)) return js_str(SCH(o.u.r) + idx, 1); return vundef(); }
        Val ks = js_tostr(key);
        if (ks.t == T_STR && skeq(ks.u.r, S_length)) return vnum((double)SLEN(o.u.r));
        oi = P_str; key = ks;
    } else if (o.t == T_NUM) oi = P_num;
    else if (o.t == T_BOOL) oi = P_bool;
    else {
        oi = o.u.r;
        struct Obj *ob = &js_objs[oi];
        if (ob->cls == OB_ARR) {
            if (js_idxkey(key, &idx)) return idx < ob->ne ? ((Val *)(js_heap + ob->elems + 8))[idx] : vundef();
            if (key.t == T_STR && skeq(key.u.r, S_length)) return vnum((double)ob->ne);
        }
    }
    if (key.t != T_STR) { js_push(o); key = js_tostr(key); js_vsp--; if (key.t != T_STR) return vundef(); }
    if (o.t == T_OBJ && js_objs[o.u.r].pad && js_hostget) { Val hr; js_push(key); int h = js_hostget(o.u.r, key, &hr); js_vsp--; if (h) return hr; if (js_thr) return vundef(); }
    ju32 ks = key.u.r;
    while (oi != JS_NONE) {
        struct Obj *ob = &js_objs[oi];
        struct Prop *p = js_pfind(ob, ks);
        if (p) return p->v;
        if (ob->cls == OB_FN || ob->cls == OB_NATIVE || ob->cls == OB_BOUND) {
            if (skeq(ks, S_proto)) { js_push(key); Val r = js_fnproto(oi); js_vsp--; return r; }
            if (skeq(ks, S_name) && ob->cls == OB_FN) { ju32 nm = js_nodes_name(ob->node); return nm == JS_NONE ? vstr(S_empty) : vstr(nm); }
        }
        oi = ob->proto;
    }
    return vundef();
}
static void js_set(Val o, Val key, Val v)
{
    if (o.t != T_OBJ) { if (o.t == T_UNDEF || o.t == T_NULL) js_throw_err("TypeError", "No se puede asignar una propiedad de undefined/null"); return; }
    ju32 oi = o.u.r, idx; struct Obj *ob = &js_objs[oi];
    if (ob->cls == OB_ARR) {
        if (js_idxkey(key, &idx)) {
            if (idx < ob->ne) { ((Val *)(js_heap + ob->elems + 8))[idx] = v; return; }
            if (idx > ob->ne + 100000) return;
            js_push(v);
            while (ob->ne < idx && !js_thr) js_eadd(oi, vundef());
            js_eadd(oi, v); js_vsp--;
            return;
        }
        if (key.t == T_STR && skeq(key.u.r, S_length)) {
            ju32 n = js_toint(js_tonum(v));
            if (n < ob->ne) ob->ne = n; else { js_push(v); while (ob->ne < n && !js_thr) js_eadd(oi, vundef()); js_vsp--; }
            return;
        }
    }
    if (ob->pad && js_hostset) {
        js_push(o); js_push(v); Val k0 = js_tostr(key);
        if (js_thr) { js_vsp -= 2; return; }
        js_push(k0); int h = js_hostset(oi, k0, v); js_vsp -= 3;
        if (h || js_thr) return;
    }
    js_push(o); js_push(v);
    Val ks = js_tostr(key);
    js_push(ks);
    if (!js_thr) { js_setown(oi, ks.u.r, v); }
    js_vsp -= 3;
}

static Val js_fnproto(ju32 fi)                 /* "prototype" perezoso de las funciones */
{
    struct Obj *f = &js_objs[fi];
    if (f->cls != OB_FN) return vundef();
    Val p = js_onewv(OB_PLAIN, P_obj);
    if (js_thr) return vundef();
    js_push(p);
    js_setown(p.u.r, S_ctor, vobj(fi));
    js_setown(fi, S_proto, p);
    js_vsp--;
    return p;
}

static int js_has(Val o, ju32 key)               /* propiedad propia */
{
    if (o.t != T_OBJ) return 0;
    struct Obj *ob = &js_objs[o.u.r]; ju32 idx;
    if (ob->cls == OB_ARR) { Val k = vstr(key); if (js_idxkey(k, &idx)) return idx < ob->ne; if (skeq(key, S_length)) return 1; }
    return js_pfind(ob, key) != 0;
}
static int js_hasin(Val o, ju32 key)
{
    if (o.t != T_OBJ) return 0;
    ju32 oi = o.u.r;
    while (oi != JS_NONE) { if (js_has(vobj(oi), key)) return 1; oi = js_objs[oi].proto; }
    return 0;
}

/* ======================= analizador (lexer + parser) ======================= */
enum { N_NUM, N_STR, N_TPL, N_ID, N_TRUE, N_FALSE, N_NULL, N_THIS, N_ARR, N_OBJ, N_PROP, N_FUNC, N_UNARY, N_UPDATE, N_BIN, N_LOGIC,
       N_ASSIGN, N_COND, N_CALL, N_NEW, N_MEMBER, N_INDEX, N_SEQ, N_SPREAD,
       N_VAR, N_DECL, N_EXPR, N_BLOCK, N_IF, N_FOR, N_FORIN, N_WHILE, N_DOWHILE, N_RETURN, N_BREAK, N_CONT, N_THROW, N_TRY, N_SWITCH,
       N_CASE, N_EMPTY, N_LABEL, N_CLASS };
enum { OP_ADD = 1, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW, OP_EQ, OP_NE, OP_SEQ, OP_SNE, OP_LT, OP_GT, OP_LE, OP_GE, OP_BAND, OP_BOR, OP_BXOR,
       OP_SHL, OP_SHR, OP_USHR, OP_INSTANCEOF, OP_IN, OP_LAND, OP_LOR, OP_NULLISH, OP_NOT, OP_NEG, OP_POS, OP_BNOT, OP_TYPEOF, OP_VOID, OP_DELETE,
       OP_INC, OP_DEC };
struct Node { ju8 type, op; ju16 line; ju32 a, b, c, d, next; };
static struct Node js_nodes[JS_MAX_NODES];
static ju32 js_nnodes;
static double js_numtab[JS_MAX_NUMS];
static ju32 js_nnums;
#define JS_MAX_ATOMS 2600
static ju32 js_atoms[JS_MAX_ATOMS], js_natoms;
static char js_perrmsg[96];
static ju32 js_perrline;
static void *js_pjb[5];

static ju32 pk(const char *s) { ju32 v = 0; for (int i = 0; s[i] && i < 4; i++) v |= (ju32)(ju8)s[i] << (8 * i); return v; }
enum { K_EOF, K_NUM, K_STR, K_ID, K_P, K_TPL };
struct Lex { ju32 pos, start, end, line; int type, nl; ju32 p, sref; double num; };
static struct Lex L;
static const char *p_src; static ju32 p_len;
static int p_noin, p_usesargs;
static char p_sbuf[8192];

static void p_err(const char *m) { ju32 i = 0; while (m[i] && i < 90) { js_perrmsg[i] = m[i]; i++; } js_perrmsg[i] = 0; js_perrline = L.line; __builtin_longjmp(js_pjb, 1); }

static ju32 p_intern(const char *s, ju32 n)
{
    for (ju32 i = 0; i < js_natoms; i++) if (SLEN(js_atoms[i]) == n && js_eqn(SCH(js_atoms[i]), s, n)) return js_atoms[i];
    if (js_natoms >= JS_MAX_ATOMS) p_err("demasiados nombres");
    ju32 r = js_atomn(s, n);
    if (!r) p_err("memoria agotada");
    js_atoms[js_natoms++] = r;
    return r;
}
static int p_isidstart(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$' || c >= 0x80; }
static int p_isdig(int c) { return c >= '0' && c <= '9'; }
static int p_hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }
static ju32 p_utf8(char *o, ju32 cp)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xC0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 63)); return 2; }
    if (cp < 0x10000) { o[0] = (char)(0xE0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 63)); o[2] = (char)(0x80 | (cp & 63)); return 3; }
    o[0] = (char)(0xF0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 63)); o[2] = (char)(0x80 | ((cp >> 6) & 63)); o[3] = (char)(0x80 | (cp & 63)); return 4;
}
/* lee un escape (tras la barra); devuelve bytes escritos en o */
static ju32 p_escape(ju32 *pp, char *o)
{
    ju32 i = *pp; char c = p_src[i++];
    ju32 n = 1;
    switch (c) {
    case 'n': o[0] = '\n'; break; case 't': o[0] = '\t'; break; case 'r': o[0] = '\r'; break; case 'b': o[0] = '\b'; break;
    case 'f': o[0] = '\f'; break; case 'v': o[0] = '\v'; break; case '0': o[0] = 0; break;
    case '\r': if (p_src[i] == '\n') i++; n = 0; L.line++; break;
    case '\n': n = 0; L.line++; break;
    case 'x': { int a = p_hexv(p_src[i]), b = p_hexv(p_src[i + 1]); if (a < 0 || b < 0) p_err("escape \\x inválido"); i += 2; n = p_utf8(o, (ju32)(a * 16 + b)); break; }
    case 'u': {
        ju32 cp = 0;
        if (p_src[i] == '{') { i++; while (p_src[i] && p_src[i] != '}') { int h = p_hexv(p_src[i++]); if (h < 0) p_err("escape \\u inválido"); cp = cp * 16 + (ju32)h; } i++; }
        else { for (int k = 0; k < 4; k++) { int h = p_hexv(p_src[i++]); if (h < 0) p_err("escape \\u inválido"); cp = cp * 16 + (ju32)h; } }
        if (cp >= 0xD800 && cp < 0xDC00 && p_src[i] == '\\' && p_src[i + 1] == 'u') {
            ju32 lo = 0; for (int k = 0; k < 4; k++) { int h = p_hexv(p_src[i + 2 + k]); if (h < 0) break; lo = lo * 16 + (ju32)h; }
            if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); i += 6; }
        }
        n = p_utf8(o, cp); break; }
    default: o[0] = c; break;
    }
    *pp = i; return n;
}

static void p_next(void)
{
    L.nl = 0;
    for (;;) {
        char c = p_src[L.pos];
        if (c == '\n') { L.nl = 1; L.line++; L.pos++; }
        else if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') L.pos++;
        else if (c == '/' && p_src[L.pos + 1] == '/') { while (p_src[L.pos] && p_src[L.pos] != '\n') L.pos++; }
        else if (c == '/' && p_src[L.pos + 1] == '*') { L.pos += 2; while (p_src[L.pos] && !(p_src[L.pos] == '*' && p_src[L.pos + 1] == '/')) { if (p_src[L.pos] == '\n') { L.nl = 1; L.line++; } L.pos++; } if (p_src[L.pos]) L.pos += 2; }
        else if ((ju8)c == 0xC2 && (ju8)p_src[L.pos + 1] == 0xA0) L.pos += 2;
        else break;
    }
    L.start = L.pos;
    char c = p_src[L.pos];
    if (!c) { L.type = K_EOF; L.end = L.pos; return; }
    if (p_isdig(c) || (c == '.' && p_isdig(p_src[L.pos + 1]))) {
        L.type = K_NUM; ju32 i = L.pos; double v = 0;
        if (c == '0' && (p_src[i + 1] | 32) == 'x') { i += 2; while (p_hexv(p_src[i]) >= 0 || p_src[i] == '_') { if (p_src[i] != '_') v = v * 16 + p_hexv(p_src[i]); i++; } }
        else if (c == '0' && (p_src[i + 1] | 32) == 'b') { i += 2; while (p_src[i] == '0' || p_src[i] == '1' || p_src[i] == '_') { if (p_src[i] != '_') v = v * 2 + (p_src[i] - '0'); i++; } }
        else if (c == '0' && (p_src[i + 1] | 32) == 'o') { i += 2; while ((p_src[i] >= '0' && p_src[i] <= '7') || p_src[i] == '_') { if (p_src[i] != '_') v = v * 8 + (p_src[i] - '0'); i++; } }
        else {
            char tb[64]; ju32 n = 0;
            while ((p_isdig(p_src[i]) || p_src[i] == '_') && n < 60) { if (p_src[i] != '_') tb[n++] = p_src[i]; i++; }
            if (p_src[i] == '.' && n < 60) { tb[n++] = '.'; i++; while ((p_isdig(p_src[i]) || p_src[i] == '_') && n < 60) { if (p_src[i] != '_') tb[n++] = p_src[i]; i++; } }
            if ((p_src[i] | 32) == 'e' && (p_isdig(p_src[i + 1]) || ((p_src[i + 1] == '-' || p_src[i + 1] == '+') && p_isdig(p_src[i + 2])))) {
                tb[n++] = 'e'; i++; if (p_src[i] == '-' || p_src[i] == '+') tb[n++] = p_src[i++];
                while (p_isdig(p_src[i]) && n < 62) tb[n++] = p_src[i++];
            }
            js_s2num(tb, n, &v);
        }
        L.pos = i; L.num = v; L.end = i; return;
    }
    if (p_isidstart((ju8)c)) {
        ju32 i = L.pos; while (p_isidstart((ju8)p_src[i]) || p_isdig(p_src[i])) i++;
        L.type = K_ID; L.sref = p_intern(p_src + L.pos, i - L.pos); L.pos = i; L.end = i; return;
    }
    if (c == '"' || c == '\'') {
        ju32 i = L.pos + 1, n = 0;
        while (p_src[i] != c) {
            if (!p_src[i] || p_src[i] == '\n') p_err("cadena sin cerrar");
            if (n > sizeof p_sbuf - 8) p_err("cadena demasiado larga");
            if (p_src[i] == '\\') { i++; n += p_escape(&i, p_sbuf + n); } else p_sbuf[n++] = p_src[i++];
        }
        L.type = K_STR; L.sref = p_intern(p_sbuf, n); L.pos = i + 1; L.end = L.pos; return;
    }
    if (c == '`') { L.type = K_TPL; L.pos++; L.end = L.pos; return; }
    static const char *const ps[] = { ">>>=", "...", "===", "!==", "**=", "<<=", ">>=", ">>>", "&&=", "||=", "?\?=",
        "=>", "==", "!=", "<=", ">=", "&&", "||", "??", "?.", "++", "--", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<", ">>", "**", 0 };
    for (int k = 0; ps[k]; k++) {
        ju32 l = js_len(ps[k]);
        if (js_eqn(p_src + L.pos, ps[k], l)) {
            if (ps[k][0] == '?' && ps[k][1] == '.' && p_isdig(p_src[L.pos + 2])) continue;
            L.type = K_P; L.p = pk(ps[k]); L.pos += l; L.end = L.pos; return;
        }
    }
    L.type = K_P; L.p = (ju32)(ju8)c; L.pos++; L.end = L.pos;
    if (c == '/' ) { /* sin expresiones regulares */ }
}

static int p_is(const char *s) { return L.type == K_P && L.p == pk(s); }
static int p_kw(const char *s) { return L.type == K_ID && skeq(L.sref, p_intern(s, js_len(s))); }
static int p_accept(const char *s) { if (p_is(s)) { p_next(); return 1; } return 0; }
static void p_expect(const char *s) { if (!p_accept(s)) { char m[48] = "se esperaba '"; ju32 n = js_len(s); js_cpy(m + 13, s, n); m[13 + n] = '\''; m[14 + n] = 0; p_err(m); } }
static int p_acceptkw(const char *s) { if (p_kw(s)) { p_next(); return 1; } return 0; }

static ju32 nn(int type, int op, ju32 a, ju32 b, ju32 c, ju32 d)
{
    if (js_nnodes >= JS_MAX_NODES) p_err("programa demasiado grande");
    struct Node *n = &js_nodes[js_nnodes];
    n->type = (ju8)type; n->op = (ju8)op; n->line = (ju16)L.line; n->a = a; n->b = b; n->c = c; n->d = d; n->next = JS_NONE;
    return js_nnodes++;
}
static void lst(ju32 *h, ju32 *t, ju32 n) { if (*h == JS_NONE) *h = n; else js_nodes[*t].next = n; *t = n; }

static ju32 p_assign(void);
static ju32 p_expr(void);
static ju32 p_stmt(void);
static ju32 p_func(int arrow, ju32 name);

static const char *const p_reserved[] = { "var", "let", "const", "function", "if", "else", "for", "while", "do", "return", "break", "continue", "throw", "try",
    "catch", "finally", "switch", "case", "default", "new", "delete", "typeof", "void", "in", "instanceof", "this", "true", "false", "null", "class", "extends", 0 };
static int p_isreserved(void)
{
    if (L.type != K_ID) return 0;
    for (int i = 0; p_reserved[i]; i++) if (js_len(p_reserved[i]) == SLEN(L.sref) && js_eqn(SCH(L.sref), p_reserved[i], SLEN(L.sref))) return 1;
    return 0;
}
static ju32 p_name(void)            /* identificador de propiedad (admite palabras reservadas) */
{
    if (L.type != K_ID) p_err("se esperaba un nombre");
    ju32 r = L.sref; p_next(); return r;
}

static int p_arrow_ahead(void)       /* ¿lo siguiente es "(...) =>"? Estamos en '(' */
{
    struct Lex sv = L; int depth = 0, res = 0;
    for (;;) {
        if (L.type == K_EOF) break;
        if (L.type == K_TPL) { ju32 i = L.pos; while (p_src[i] && p_src[i] != '`') { if (p_src[i] == '\\') i++; i++; } L.pos = p_src[i] ? i + 1 : i; }
        if (L.type == K_P) {
            if (L.p == '(' || L.p == '[' || L.p == '{') depth++;
            else if (L.p == ')' || L.p == ']' || L.p == '}') { depth--; if (depth == 0) { p_next(); res = p_is("=>"); break; } }
        }
        p_next();
    }
    L = sv; return res;
}

static ju32 p_template(void)
{
    /* L.type == K_TPL, L.pos justo tras la comilla invertida */
    ju32 h = JS_NONE, t = JS_NONE; ju32 i = L.pos, n = 0;
    for (;;) {
        char c = p_src[i];
        if (!c) p_err("plantilla sin cerrar");
        if (c == '`' || (c == '$' && p_src[i + 1] == '{')) {
            lst(&h, &t, nn(N_STR, 0, p_intern(p_sbuf, n), 0, 0, 0)); n = 0;
            if (c == '`') { L.pos = i + 1; break; }
            L.pos = i + 2; p_next();
            int sv = p_noin; p_noin = 0; ju32 e = p_expr(); p_noin = sv;
            if (!p_is("}")) p_err("se esperaba '}' en la plantilla");
            lst(&h, &t, e); i = L.pos; continue;
        }
        if (n > sizeof p_sbuf - 8) p_err("plantilla demasiado larga");
        if (c == '\\') { i++; n += p_escape(&i, p_sbuf + n); } else { if (c == '\n') L.line++; p_sbuf[n++] = c; i++; }
    }
    p_next();
    return nn(N_TPL, 0, h, 0, 0, 0);
}

static ju32 p_args(void)
{
    ju32 h = JS_NONE, t = JS_NONE;
    p_expect("(");
    while (!p_is(")")) {
        if (p_accept("...")) lst(&h, &t, nn(N_SPREAD, 0, p_assign(), 0, 0, 0)); else lst(&h, &t, p_assign());
        if (!p_accept(",")) break;
    }
    p_expect(")");
    return h;
}

static void p_nameit(ju32 v, ju32 atom)
{
    if (v != JS_NONE && js_nodes[v].type == N_FUNC && js_nodes[v].a == JS_NONE) { js_nodes[v].a = atom; js_nodes[v].op |= 8; }
}
static ju32 p_primary(void)
{
    if (L.type == K_NUM) { if (js_nnums >= JS_MAX_NUMS) p_err("demasiados números"); js_numtab[js_nnums] = L.num; ju32 n = nn(N_NUM, 0, js_nnums++, 0, 0, 0); p_next(); return n; }
    if (L.type == K_STR) { ju32 n = nn(N_STR, 0, L.sref, 0, 0, 0); p_next(); return n; }
    if (L.type == K_TPL) return p_template();
    if (L.type == K_ID) {
        if (p_kw("true")) { p_next(); return nn(N_TRUE, 0, 0, 0, 0, 0); }
        if (p_kw("false")) { p_next(); return nn(N_FALSE, 0, 0, 0, 0, 0); }
        if (p_kw("null")) { p_next(); return nn(N_NULL, 0, 0, 0, 0, 0); }
        if (p_kw("this")) { p_next(); return nn(N_THIS, 0, 0, 0, 0, 0); }
        if (p_kw("function")) { p_next(); ju32 nm = JS_NONE; if (L.type == K_ID) { nm = L.sref; p_next(); } return p_func(0, nm); }
        if (p_kw("class")) p_err("las clases (class) aún no están soportadas");
        if (p_isreserved()) p_err("palabra reservada inesperada");
        ju32 id = L.sref;
        if (skeq(id, S_args)) p_usesargs = 1;
        p_next();
        if (p_is("=>")) {                       /* x => ... */
            ju32 pn = nn(N_ID, 0, id, 0, 0, 0);
            p_next();
            ju32 f = nn(N_FUNC, 1, JS_NONE, pn, JS_NONE, 1);
            if (p_is("{")) { p_next(); ju32 h = JS_NONE, t = JS_NONE; while (!p_is("}")) { if (L.type == K_EOF) p_err("falta '}'"); lst(&h, &t, p_stmt()); } p_next(); js_nodes[f].c = h; }
            else { int sv = p_usesargs; js_nodes[f].c = p_assign(); js_nodes[f].op |= 2; p_usesargs = sv; }
            return f;
        }
        return nn(N_ID, 0, id, 0, 0, 0);
    }
    if (p_is("(")) {
        if (p_arrow_ahead()) return p_func(1, JS_NONE);
        p_next(); int sv = p_noin; p_noin = 0; ju32 e = p_expr(); p_noin = sv; p_expect(")"); return e;
    }
    if (p_is("[")) {
        p_next(); ju32 h = JS_NONE, t = JS_NONE;
        while (!p_is("]")) {
            if (p_is(",")) { p_next(); lst(&h, &t, nn(N_ID, 0, p_intern("undefined", 9), 0, 0, 0)); continue; }
            if (p_accept("...")) lst(&h, &t, nn(N_SPREAD, 0, p_assign(), 0, 0, 0)); else lst(&h, &t, p_assign());
            if (!p_accept(",")) break;
        }
        p_expect("]");
        return nn(N_ARR, 0, h, 0, 0, 0);
    }
    if (p_is("{")) {
        p_next(); ju32 h = JS_NONE, t = JS_NONE;
        while (!p_is("}")) {
            if (p_accept("...")) { lst(&h, &t, nn(N_PROP, 1, JS_NONE, p_assign(), 0, 0)); if (!p_accept(",")) break; continue; }
            ju32 key; int op = 0;
            if (p_is("[")) { p_next(); key = p_assign(); p_expect("]"); op = 2; }
            else if (L.type == K_NUM) { char b[40]; ju32 n = js_num2s(L.num, b); key = nn(N_STR, 0, p_intern(b, n), 0, 0, 0); p_next(); }
            else if (L.type == K_STR) { key = nn(N_STR, 0, L.sref, 0, 0, 0); p_next(); }
            else { ju32 nm = p_name(); key = nn(N_STR, 0, nm, 0, 0, 0);
                if (!p_is(":") && !p_is("(") && (skeq(nm, p_intern("get", 3)) || skeq(nm, p_intern("set", 3))) && !p_is(",") && !p_is("}") && !p_is("="))
                    p_err("getters/setters no soportados");
                if (!p_is(":") && !p_is("(")) {          /* abreviado {a} o {a = 1} */
                    ju32 v = nn(N_ID, 0, nm, 0, 0, 0);
                    if (skeq(nm, S_args)) p_usesargs = 1;
                    if (p_is("=")) { p_next(); v = nn(N_ASSIGN, 0, v, p_assign(), 0, 0); }
                    lst(&h, &t, nn(N_PROP, 0, key, v, 0, 0)); if (!p_accept(",")) break; continue;
                } }
            ju32 v;
            if (p_is("(")) v = p_func(0, JS_NONE); else { p_expect(":"); v = p_assign(); }
            if (op == 0) p_nameit(v, js_nodes[key].a);
            lst(&h, &t, nn(N_PROP, op, key, v, 0, 0));
            if (!p_accept(",")) break;
        }
        p_expect("}");
        return nn(N_OBJ, 0, h, 0, 0, 0);
    }
    if (L.type == K_P && L.p == '/') p_err("expresiones regulares no soportadas");
    p_err("expresión inesperada");
    return 0;
}

/* function: tras la palabra function (y el nombre) estamos en '(' ; arrow: estamos en '(' del arrow */
static ju32 p_func(int arrow, ju32 name)
{
    int sv_args = p_usesargs; p_usesargs = 0;
    ju32 f = nn(N_FUNC, arrow, name, JS_NONE, JS_NONE, 0);
    p_expect("(");
    ju32 h = JS_NONE, t = JS_NONE, cnt = 0;
    int sn = p_noin; p_noin = 0;
    while (!p_is(")")) {
        if (p_accept("...")) lst(&h, &t, nn(N_SPREAD, 0, p_primary(), 0, 0, 0)); else { lst(&h, &t, p_assign()); cnt++; }
        if (!p_accept(",")) break;
    }
    p_noin = sn;
    p_expect(")");
    js_nodes[f].b = h; js_nodes[f].d = cnt;
    if (arrow) {
        p_expect("=>");
        if (p_is("{")) { p_next(); ju32 sh = JS_NONE, st = JS_NONE; while (!p_is("}")) { if (L.type == K_EOF) p_err("falta '}'"); lst(&sh, &st, p_stmt()); } p_next(); js_nodes[f].c = sh; }
        else { js_nodes[f].c = p_assign(); js_nodes[f].op |= 2; }
        p_usesargs = sv_args | p_usesargs;                 /* los arrows ven "arguments" de la función de fuera */
        return f;
    }
    p_expect("{");
    ju32 sh = JS_NONE, st = JS_NONE;
    while (!p_is("}")) { if (L.type == K_EOF) p_err("falta '}'"); lst(&sh, &st, p_stmt()); }
    p_next();
    js_nodes[f].c = sh;
    if (p_usesargs) js_nodes[f].op |= 4;
    p_usesargs = sv_args;
    return f;
}

static ju32 p_postfix_chain(ju32 e)
{
    for (;;) {
        if (p_is(".")) { p_next(); ju32 nm = p_name(); e = nn(N_MEMBER, 0, e, nm, 0, 0); }
        else if (p_is("?.")) {
            p_next();
            if (p_is("(")) e = nn(N_CALL, 1, e, p_args(), 0, 0);
            else if (p_is("[")) { p_next(); ju32 ix = p_expr(); p_expect("]"); e = nn(N_INDEX, 1, e, ix, 0, 0); }
            else { ju32 nm = p_name(); e = nn(N_MEMBER, 1, e, nm, 0, 0); }
        }
        else if (p_is("[")) { p_next(); int sv = p_noin; p_noin = 0; ju32 ix = p_expr(); p_noin = sv; p_expect("]"); e = nn(N_INDEX, 0, e, ix, 0, 0); }
        else if (p_is("(")) e = nn(N_CALL, 0, e, p_args(), 0, 0);
        else if (L.type == K_TPL) p_err("plantillas etiquetadas no soportadas");
        else break;
    }
    return e;
}

static ju32 p_newexpr(void)
{
    if (p_kw("new")) {
        p_next();
        ju32 c = p_newexpr();
        ju32 args = JS_NONE; if (p_is("(")) args = p_args();
        return nn(N_NEW, 0, c, args, 0, 0);
    }
    ju32 e = p_primary();
    for (;;) {                                         /* miembros sin llamadas */
        if (p_is(".")) { p_next(); e = nn(N_MEMBER, 0, e, p_name(), 0, 0); }
        else if (p_is("[")) { p_next(); ju32 ix = p_expr(); p_expect("]"); e = nn(N_INDEX, 0, e, ix, 0, 0); }
        else break;
    }
    return e;
}

static ju32 p_unary(void)
{
    if (L.type == K_P) {
        int op = 0;
        if (L.p == '!') op = OP_NOT; else if (L.p == '-') op = OP_NEG; else if (L.p == '+') op = OP_POS; else if (L.p == '~') op = OP_BNOT;
        if (op) { p_next(); return nn(N_UNARY, op, p_unary(), 0, 0, 0); }
        if (p_is("++") || p_is("--")) { int o = p_is("++") ? OP_INC : OP_DEC; p_next(); return nn(N_UPDATE, o, p_unary(), 1, 0, 0); }
    } else if (L.type == K_ID) {
        if (p_kw("typeof")) { p_next(); return nn(N_UNARY, OP_TYPEOF, p_unary(), 0, 0, 0); }
        if (p_kw("void")) { p_next(); return nn(N_UNARY, OP_VOID, p_unary(), 0, 0, 0); }
        if (p_kw("delete")) { p_next(); return nn(N_UNARY, OP_DELETE, p_unary(), 0, 0, 0); }
        if (p_kw("await") ) p_err("await no soportado");
    }
    ju32 e;
    if (p_kw("new")) e = p_postfix_chain(p_newexpr()); else e = p_postfix_chain(p_primary());
    if (!L.nl && (p_is("++") || p_is("--"))) { int o = p_is("++") ? OP_INC : OP_DEC; p_next(); e = nn(N_UPDATE, o, e, 0, 0, 0); }
    return e;
}

static int p_binop(int *prec)
{
    if (L.type == K_ID) {
        if (p_kw("instanceof")) { *prec = 8; return OP_INSTANCEOF; }
        if (p_kw("in") && !p_noin) { *prec = 8; return OP_IN; }
        return 0;
    }
    if (L.type != K_P) return 0;
    struct { const char *s; int op, pr; } const tb[] = { {"??", OP_NULLISH, 1}, {"||", OP_LOR, 2}, {"&&", OP_LAND, 3}, {"|", OP_BOR, 4}, {"^", OP_BXOR, 5}, {"&", OP_BAND, 6},
        {"==", OP_EQ, 7}, {"!=", OP_NE, 7}, {"===", OP_SEQ, 7}, {"!==", OP_SNE, 7}, {"<", OP_LT, 8}, {">", OP_GT, 8}, {"<=", OP_LE, 8}, {">=", OP_GE, 8},
        {"<<", OP_SHL, 9}, {">>", OP_SHR, 9}, {">>>", OP_USHR, 9}, {"+", OP_ADD, 10}, {"-", OP_SUB, 10}, {"*", OP_MUL, 11}, {"/", OP_DIV, 11}, {"%", OP_MOD, 11}, {"**", OP_POW, 12}, {0, 0, 0} };
    for (int i = 0; tb[i].s; i++) if (L.p == pk(tb[i].s)) { *prec = tb[i].pr; return tb[i].op; }
    return 0;
}
static ju32 p_bin(int minp)
{
    ju32 l = p_unary();
    for (;;) {
        int pr, op = p_binop(&pr);
        if (!op || pr < minp) return l;
        p_next();
        ju32 r = op == OP_POW ? p_bin(pr) : p_bin(pr + 1);
        l = nn(op >= OP_LAND && op <= OP_NULLISH ? N_LOGIC : N_BIN, op, l, r, 0, 0);
    }
}
static ju32 p_cond(void)
{
    ju32 c = p_bin(1);
    if (p_is("?")) {
        p_next(); int sv = p_noin; p_noin = 0; ju32 a = p_assign(); p_noin = sv; p_expect(":"); ju32 b = p_assign();
        return nn(N_COND, 0, c, a, b, 0);
    }
    return c;
}
static ju32 p_assign(void)
{
    ju32 l = p_cond();
    if (L.type == K_P) {
        static const struct { const char *s; int op; } at[] = { {"=", 0}, {"+=", OP_ADD}, {"-=", OP_SUB}, {"*=", OP_MUL}, {"/=", OP_DIV}, {"%=", OP_MOD}, {"**=", OP_POW},
            {"<<=", OP_SHL}, {">>=", OP_SHR}, {">>>=", OP_USHR}, {"&=", OP_BAND}, {"|=", OP_BOR}, {"^=", OP_BXOR}, {"&&=", OP_LAND}, {"||=", OP_LOR}, {"?\?=", OP_NULLISH}, {0, 0} };
        for (int i = 0; at[i].s; i++) if (L.p == pk(at[i].s)) {
            p_next();
            ju32 r = p_assign();
            if (js_nodes[l].type == N_ID) p_nameit(r, js_nodes[l].a); else if (js_nodes[l].type == N_MEMBER) p_nameit(r, js_nodes[l].b);
            return nn(N_ASSIGN, at[i].op, l, r, 0, 0);
        }
    }
    return l;
}
static ju32 p_expr(void)
{
    ju32 e = p_assign();
    while (p_is(",")) { p_next(); e = nn(N_SEQ, 0, e, p_assign(), 0, 0); }
    return e;
}

static void p_semi(void)
{
    if (p_accept(";")) return;
    if (p_is("}") || L.type == K_EOF || L.nl) return;
    p_err("se esperaba ';'");
}
static ju32 p_block_body(void)         /* tras '{' ; consume '}' ; devuelve N_BLOCK */
{
    ju32 h = JS_NONE, t = JS_NONE; int lex = 0;
    while (!p_is("}")) {
        if (L.type == K_EOF) p_err("falta '}'");
        ju32 s = p_stmt();
        if ((js_nodes[s].type == N_VAR && js_nodes[s].op >= 1) || (js_nodes[s].type == N_FUNC)) lex = 1;
        lst(&h, &t, s);
    }
    p_next();
    return nn(N_BLOCK, lex, h, 0, 0, 0);
}
static ju32 p_vardecl(int kind)          /* tras var/let/const; no consume ';' */
{
    ju32 h = JS_NONE, t = JS_NONE;
    do {
        ju32 target = p_primary();
        ju32 init = JS_NONE;
        if (p_accept("=")) { init = p_assign(); if (js_nodes[target].type == N_ID) p_nameit(init, js_nodes[target].a); }
        lst(&h, &t, nn(N_DECL, 0, target, init, 0, 0));
    } while (p_accept(","));
    return nn(N_VAR, kind, h, 0, 0, 0);
}

static int p_hasfn(ju32 from) { for (ju32 i = from; i < js_nnodes; i++) if (js_nodes[i].type == N_FUNC) return 1; return 0; }

static ju32 p_stmt(void)
{
    if (p_is("{")) { p_next(); return p_block_body(); }
    if (p_is(";")) { p_next(); return nn(N_EMPTY, 0, 0, 0, 0, 0); }
    if (L.type == K_ID) {
        if (p_kw("var") || p_kw("const") || (p_kw("let"))) {
            int kind = p_kw("var") ? 0 : p_kw("let") ? 1 : 2;
            p_next(); ju32 v = p_vardecl(kind); p_semi(); return v;
        }
        if (p_kw("function")) {
            p_next(); if (L.type != K_ID) p_err("falta el nombre de la función");
            ju32 nm = L.sref; p_next(); return p_func(0, nm);
        }
        if (p_kw("if")) {
            p_next(); p_expect("("); ju32 c = p_expr(); p_expect(")"); ju32 a = p_stmt(), b = JS_NONE;
            if (p_acceptkw("else")) b = p_stmt();
            return nn(N_IF, 0, c, a, b, 0);
        }
        if (p_kw("while")) { p_next(); p_expect("("); ju32 c = p_expr(); p_expect(")"); return nn(N_WHILE, 0, c, p_stmt(), 0, 0); }
        if (p_kw("do")) {
            p_next(); ju32 b = p_stmt();
            if (!p_acceptkw("while")) p_err("se esperaba 'while'");
            p_expect("("); ju32 c = p_expr(); p_expect(")"); p_accept(";");
            return nn(N_DOWHILE, 0, c, b, 0, 0);
        }
        if (p_kw("for")) {
            ju32 nstart = js_nnodes;
            p_next(); p_expect("(");
            ju32 init = JS_NONE; int lexkind = 0;
            if (!p_is(";")) {
                p_noin = 1;
                if (p_kw("var") || p_kw("let") || p_kw("const")) {
                    int kind = p_kw("var") ? 0 : p_kw("let") ? 1 : 2; lexkind = kind; p_next();
                    ju32 target = p_primary();
                    if (p_kw("of") || p_kw("in")) {
                        int of = p_kw("of"); p_next(); p_noin = 0;
                        ju32 it = of ? p_assign() : p_expr(); p_expect(")");
                        ju32 body = p_stmt();
                        ju32 decl = nn(N_VAR, kind, nn(N_DECL, 0, target, JS_NONE, 0, 0), 0, 0, 0);
                        return nn(N_FORIN, of | (p_hasfn(nstart) ? 2 : 0), decl, it, body, 0);
                    }
                    ju32 h = JS_NONE, t = JS_NONE; ju32 ini = JS_NONE;
                    if (p_accept("=")) ini = p_assign();
                    lst(&h, &t, nn(N_DECL, 0, target, ini, 0, 0));
                    while (p_accept(",")) { ju32 tg = p_primary(); ju32 in2 = JS_NONE; if (p_accept("=")) in2 = p_assign(); lst(&h, &t, nn(N_DECL, 0, tg, in2, 0, 0)); }
                    init = nn(N_VAR, kind, h, 0, 0, 0);
                } else {
                    ju32 e = p_expr();
                    if (p_kw("of") || p_kw("in")) {
                        int of = p_kw("of"); p_next(); p_noin = 0;
                        ju32 it = of ? p_assign() : p_expr(); p_expect(")");
                        return nn(N_FORIN, of, e, it, p_stmt(), 0);
                    }
                    init = nn(N_EXPR, 0, e, 0, 0, 0);
                }
                p_noin = 0;
            }
            p_expect(";");
            ju32 test = JS_NONE, upd = JS_NONE;
            if (!p_is(";")) test = p_expr();
            p_expect(";");
            if (!p_is(")")) upd = p_expr();
            p_expect(")");
            ju32 body = p_stmt();
            return nn(N_FOR, (lexkind >= 1) | (p_hasfn(nstart) ? 2 : 0), init, test, upd, body);
        }
        if (p_kw("return")) {
            p_next(); ju32 e = JS_NONE;
            if (!p_is(";") && !p_is("}") && L.type != K_EOF && !L.nl) e = p_expr();
            p_semi(); return nn(N_RETURN, 0, e, 0, 0, 0);
        }
        if (p_kw("break") || p_kw("continue")) {
            int br = p_kw("break"); p_next(); ju32 lab = JS_NONE;
            if (L.type == K_ID && !L.nl && !p_isreserved()) { lab = L.sref; p_next(); }
            p_semi(); return nn(br ? N_BREAK : N_CONT, 0, lab, 0, 0, 0);
        }
        if (p_kw("throw")) { p_next(); ju32 e = p_expr(); p_semi(); return nn(N_THROW, 0, e, 0, 0, 0); }
        if (p_kw("try")) {
            p_next(); p_expect("{"); ju32 a = p_block_body(), param = JS_NONE, cb = JS_NONE, fin = JS_NONE;
            if (p_acceptkw("catch")) {
                if (p_accept("(")) { param = p_primary(); p_expect(")"); }
                p_expect("{"); cb = p_block_body();
            }
            if (p_acceptkw("finally")) { p_expect("{"); fin = p_block_body(); }
            if (cb == JS_NONE && fin == JS_NONE) p_err("try sin catch ni finally");
            return nn(N_TRY, 0, a, param, cb, fin);
        }
        if (p_kw("switch")) {
            p_next(); p_expect("("); ju32 d = p_expr(); p_expect(")"); p_expect("{");
            ju32 h = JS_NONE, t = JS_NONE; int lex = 0;
            while (!p_is("}")) {
                ju32 test = JS_NONE;
                if (p_acceptkw("case")) test = p_expr(); else if (!p_acceptkw("default")) p_err("se esperaba case o default");
                p_expect(":");
                ju32 sh = JS_NONE, st = JS_NONE;
                while (!p_is("}") && !p_kw("case") && !p_kw("default")) {
                    if (L.type == K_EOF) p_err("falta '}'");
                    ju32 s = p_stmt(); if ((js_nodes[s].type == N_VAR && js_nodes[s].op) || js_nodes[s].type == N_FUNC) lex = 1; lst(&sh, &st, s);
                }
                lst(&h, &t, nn(N_CASE, 0, test, sh, 0, 0));
            }
            p_next();
            return nn(N_SWITCH, lex, d, h, 0, 0);
        }
        if (!p_isreserved()) {            /* ¿etiqueta? */
            struct Lex sv = L; ju32 lab = L.sref; p_next();
            if (p_is(":")) { p_next(); return nn(N_LABEL, 0, lab, p_stmt(), 0, 0); }
            L = sv;
        }
    }
    ju32 e = p_expr(); p_semi();
    return nn(N_EXPR, 0, e, 0, 0, 0);
}

/* Analiza un programa; devuelve el primer nodo de la lista de sentencias, o JS_NONE con error en js_perrmsg (y 1 en *err) */
static ju32 js_parse(const char *src, ju32 len, int *err)
{
    ju32 saved_nodes = js_nnodes, saved_nums = js_nnums;
    p_src = src; p_len = len; (void)p_len;
    L.pos = 0; L.line = 1; L.nl = 0; p_noin = 0; p_usesargs = 0;
    *err = 0;
    ju32 head = JS_NONE, tail = JS_NONE;
    if (__builtin_setjmp(js_pjb)) { *err = 1; js_nnodes = saved_nodes; js_nnums = saved_nums; return JS_NONE; }
    p_next();
    while (L.type != K_EOF) lst(&head, &tail, p_stmt());
    return head;
}


static ju32 js_nodes_name(ju32 node) { return js_nodes[node].a; }

/* ======================= intérprete ======================= */
enum { C_NORM, C_BRK, C_CONT, C_RET };
static ju32 js_lab;                  /* etiqueta de break/continue (JS_NONE = ninguna) */
static int js_depth, js_shortc, js_isnew, js_hint;
static Val (*js_ext)(ju32 nid, Val thisv, ju32 base, ju32 argc);        /* funciones nativas que añade el navegador (nid >= 1000) */
static double (*js_now)(void);
static Val js_native(ju32 nid, Val thisv, ju32 base, ju32 argc);
static Val ev(ju32 n, ju32 env);
static int exec(ju32 n, ju32 env);
static Val js_construct(Val fn, ju32 base, ju32 argc);

#define PUSH(v) js_push(v)
#define EVC(x, node) Val x = ev(node, env); if (js_thr) return vundef()

static ju32 js_newenv(ju32 parent)
{
    ju32 e = js_onew(OB_ENV, parent);
    if (e == JS_NONE) js_oom();
    return e;
}
static void js_throw_val(Val v) { js_thr = 1; js_exc = v; }
static void js_throw_err(const char *kind, const char *msg)
{
    if (js_thr) return;
    ju32 proto = P_err;
    if (js_inited) {
        ju32 k = js_atom(kind);
        if (k) { struct Prop *p = js_pfind(&js_objs[G_glob], k); if (p && p->v.t == T_OBJ) { Val pr = js_getk(p->v, S_proto); if (pr.t == T_OBJ) proto = pr.u.r; } }
    }
    Val m = js_cstr(msg);
    if (js_thr) return;
    PUSH(m);
    Val o = js_onewv(OB_PLAIN, proto);
    if (!js_thr) { PUSH(o); js_setown(o.u.r, S_message, m); js_vsp--; js_throw_val(o); }
    js_vsp--;
}

static Val js_concat(Val a, Val b)
{
    ju32 la = SLEN(a.u.r), lb = SLEN(b.u.r);
    if (!lb) return a;
    if (!la) return b;
    PUSH(a); PUSH(b);
    ju32 r = js_snew_raw(0, la + lb, 0);
    js_vsp -= 2;
    if (!r) return js_oom();
    js_cpy(SCH(r), SCH(a.u.r), la); js_cpy(SCH(r) + la, SCH(b.u.r), lb);
    return vstr(r);
}

static struct Prop *env_find(ju32 env, ju32 name)
{
    while (env != JS_NONE) {
        struct Prop *p = js_pfind(&js_objs[env], name);
        if (p) return p;
        env = js_objs[env].proto;
    }
    return 0;
}
static void env_assign(ju32 env, ju32 name, Val v)
{
    struct Prop *p = env_find(env, name);
    if (p) p->v = v; else js_setown(G_glob, name, v);
}
static void js_hoist(ju32 list, ju32 env);
static Val js_mkfn(ju32 node, ju32 env)
{
    PUSH(vobj(env));
    ju32 f = js_onew(OB_FN, P_fn);
    js_vsp--;
    if (f == JS_NONE) return js_oom();
    js_objs[f].node = node; js_objs[f].env = env;
    return vobj(f);
}
static void js_hoist_decl_names(ju32 t, ju32 env);

/* var / function a nivel de función */
static void js_hoist_vars(ju32 n, ju32 env)
{
    while (n != JS_NONE && !js_thr) {
        struct Node *nd = &js_nodes[n];
        switch (nd->type) {
        case N_VAR: if (nd->op == 0) for (ju32 d = nd->a; d != JS_NONE; d = js_nodes[d].next) js_hoist_decl_names(js_nodes[d].a, env); break;
        case N_BLOCK: js_hoist_vars(nd->a, env); break;
        case N_IF: js_hoist_vars(nd->b, env); if (nd->c != JS_NONE) js_hoist_vars(nd->c, env); break;
        case N_FOR: if (nd->a != JS_NONE) js_hoist_vars(nd->a, env); { struct Node *b = &js_nodes[nd->d]; (void)b; js_hoist_vars(nd->d, env); } break;
        case N_FORIN: if (js_nodes[nd->a].type == N_VAR) js_hoist_vars(nd->a, env); js_hoist_vars(nd->c, env); break;
        case N_WHILE: case N_DOWHILE: js_hoist_vars(nd->b, env); break;
        case N_TRY: js_hoist_vars(nd->a, env); if (nd->c != JS_NONE) js_hoist_vars(nd->c, env); if (nd->d != JS_NONE) js_hoist_vars(nd->d, env); break;
        case N_SWITCH: for (ju32 c = nd->b; c != JS_NONE; c = js_nodes[c].next) js_hoist_vars(js_nodes[c].b, env); break;
        case N_LABEL: js_hoist_vars(nd->b, env); break;
        default: break;
        }
        /* los nodos que son cuerpo único (no lista) no deben seguir el enlace next */
        if (nd->type == N_IF || nd->type == N_FOR || nd->type == N_WHILE || nd->type == N_DOWHILE || nd->type == N_LABEL || nd->type == N_FORIN) { }
        n = nd->next;
    }
}
static void js_hoist_decl_names(ju32 t, ju32 env)
{
    struct Node *nd = &js_nodes[t];
    switch (nd->type) {
    case N_ID: if (!js_pfind(&js_objs[env], nd->a)) js_padd(env, nd->a, vundef()); break;
    case N_ASSIGN: js_hoist_decl_names(nd->a, env); break;
    case N_SPREAD: js_hoist_decl_names(nd->a, env); break;
    case N_ARR: for (ju32 e = nd->a; e != JS_NONE; e = js_nodes[e].next) js_hoist_decl_names(e, env); break;
    case N_OBJ: for (ju32 e = nd->a; e != JS_NONE; e = js_nodes[e].next) js_hoist_decl_names(js_nodes[e].b, env); break;
    default: break;
    }
}
static void js_hoist_funcs(ju32 list, ju32 env)
{
    for (ju32 n = list; n != JS_NONE && !js_thr; n = js_nodes[n].next)
        if (js_nodes[n].type == N_FUNC) { Val f = js_mkfn(n, env); if (js_thr) return; PUSH(f); js_setown(env, js_nodes[n].a, f); js_vsp--; }
}
static void js_hoist(ju32 list, ju32 env) { js_hoist_vars(list, env); js_hoist_funcs(list, env); }

/* ---------- destructuración / enlace ---------- */
/* modo 0: asignación a referencias; 1: var (asigna a la variable ya elevada); 2: declara en env (let/const/parámetros) */
static void js_bind(ju32 t, Val v, ju32 env, int mode);
static void js_bind_id(ju32 name, Val v, ju32 env, int mode)
{
    if (mode == 2) js_setown(env, name, v); else env_assign(env, name, v);
}
static void js_bind(ju32 t, Val v, ju32 env, int mode)
{
    struct Node *nd = &js_nodes[t];
    PUSH(v);
    switch (nd->type) {
    case N_ID: js_bind_id(nd->a, v, env, mode); break;
    case N_MEMBER: { Val o = ev(nd->a, env); if (js_thr) break; PUSH(o); js_set(o, vstr(nd->b), v); break; }
    case N_INDEX: { Val o = ev(nd->a, env); if (js_thr) break; PUSH(o); Val k = ev(nd->b, env); if (js_thr) break; PUSH(k); js_set(o, k, v); break; }
    case N_ASSIGN: {
        if (v.t == T_UNDEF) { Val d = ev(nd->b, env); if (js_thr) break; v = d; PUSH(v); }
        js_bind(nd->a, v, env, mode); break; }
    case N_ARR: {
        if (v.t != T_OBJ && v.t != T_STR) { js_throw_err("TypeError", "valor no iterable en la destructuración"); break; }
        ju32 i = 0;
        for (ju32 e = nd->a; e != JS_NONE && !js_thr; e = js_nodes[e].next, i++) {
            struct Node *en = &js_nodes[e];
            if (en->type == N_SPREAD) {
                Val r = js_arrnew(); if (js_thr) break; PUSH(r);
                Val len = js_getk(v, S_length);
                for (ju32 k = i; k < js_toint(len.u.n) && !js_thr; k++) { Val x = js_get(v, vnum(k)); js_eadd(r.u.r, x); }
                js_bind(en->a, r, env, mode); break;
            }
            if (en->type == N_ID && SLEN(en->a) == 9 && js_eqn(SCH(en->a), "undefined", 9)) continue;
            Val x = js_get(v, vnum((double)i)); if (js_thr) break;
            js_bind(e, x, env, mode);
        }
        break; }
    case N_OBJ: {
        if (v.t == T_UNDEF || v.t == T_NULL) { js_throw_err("TypeError", "no se puede destructurar undefined/null"); break; }
        ju32 usedbase = js_vsp;
        for (ju32 e = nd->a; e != JS_NONE && !js_thr; e = js_nodes[e].next) {
            struct Node *pn = &js_nodes[e];
            if (pn->op == 1) {                          /* ...resto */
                Val r = js_onewv(OB_PLAIN, P_obj); if (js_thr) break; PUSH(r);
                if (v.t == T_OBJ) {
                    struct Obj *o = &js_objs[v.u.r];
                    for (ju32 k = 0; k < o->np && !js_thr; k++) {
                        struct Prop *p = (struct Prop *)(js_heap + o->props + 8) + k;
                        int skip = 0; for (ju32 u = usedbase; u < js_vsp - 1; u++) if (js_vs[u].t == T_STR && skeq(js_vs[u].u.r, p->key)) skip = 1;
                        if (!skip) js_setown(r.u.r, p->key, p->v);
                    }
                }
                js_bind(pn->b, r, env, mode); break;
            }
            Val key;
            if (pn->op == 2) { key = ev(pn->a, env); if (js_thr) break; key = js_tostr(key); if (js_thr) break; }
            else key = vstr(js_nodes[pn->a].a);
            PUSH(key);
            Val x = js_get(v, key); if (js_thr) break;
            js_bind(pn->b, x, env, mode);
        }
        break; }
    default: js_throw_err("SyntaxError", "objetivo de asignación no válido");
    }
}

/* ---------- llamadas ---------- */
static ju32 js_typeof_str(Val v)
{
    switch (v.t) { case T_UNDEF: return S_undefined; case T_NULL: return S_object; case T_BOOL: return S_boolean; case T_NUM: return S_number; case T_STR: return S_string;
    default: return js_isfn(v) ? S_function : S_object; }
}

static Val js_callfn(ju32 fi, Val thisv, ju32 base, ju32 argc)
{
    struct Obj *f = &js_objs[fi];
    struct Node *fn = &js_nodes[f->node];
    if (js_depth >= JS_MAX_DEPTH) { js_throw_err("RangeError", "Maximum call stack size exceeded"); return vundef(); }
    ju32 sp0 = js_vsp;
    ju32 env = js_newenv(f->env);
    if (js_thr) return vundef();
    PUSH(vobj(env));
    js_depth++;
    Val result = vundef();
    if (!(fn->op & 1)) {
        js_setown(env, S_this, thisv);
        if (fn->op & 4) {
            Val a = js_arrnew();
            if (!js_thr) { PUSH(a); for (ju32 i = 0; i < argc && !js_thr; i++) js_eadd(a.u.r, js_vs[base + i]); js_setown(env, S_args, a); }
        }
    }
    ju32 i = 0;
    for (ju32 p = fn->b; p != JS_NONE && !js_thr; p = js_nodes[p].next, i++) {
        struct Node *pn = &js_nodes[p];
        if (pn->type == N_ID) js_setown(env, pn->a, i < argc ? js_vs[base + i] : vundef());
        else if (pn->type == N_SPREAD) {
            Val r = js_arrnew(); if (js_thr) break; PUSH(r);
            for (ju32 k = i; k < argc && !js_thr; k++) js_eadd(r.u.r, js_vs[base + k]);
            js_bind(pn->a, r, env, 2);
        } else js_bind(p, i < argc ? js_vs[base + i] : vundef(), env, 2);
    }
    if (!js_thr) {
        if (fn->op & 2) result = ev(fn->c, env);
        else {
            js_hoist(fn->c, env);
            for (ju32 s = fn->c; s != JS_NONE && !js_thr; s = js_nodes[s].next) {
                int c = exec(s, env);
                if (c == C_RET) { result = js_ret; break; }
            }
        }
    }
    js_depth--;
    js_vsp = sp0;
    if (js_thr) return vundef();
    return result;
}

static Val js_call(Val fn, Val thisv, ju32 base, ju32 argc)
{
    if (!js_isfn(fn)) { js_throw_err("TypeError", "no es una función"); return vundef(); }
    struct Obj *f = &js_objs[fn.u.r];
    if (f->cls == OB_FN) return js_callfn(fn.u.r, thisv, base, argc);
    if (f->cls == OB_NATIVE) {
        if (js_depth >= JS_MAX_DEPTH) { js_throw_err("RangeError", "Maximum call stack size exceeded"); return vundef(); }
        ju32 sp0 = js_vsp; js_depth++;
        Val r = f->nid >= 1000 ? (js_ext ? js_ext(f->nid, thisv, base, argc) : vundef()) : js_native(f->nid, thisv, base, argc);
        js_depth--; js_vsp = sp0;
        return js_thr ? vundef() : r;
    }
    /* enlazada */
    ju32 sp0 = js_vsp;
    ju32 nb = js_vsp, na = 0;
    if (f->node != JS_NONE) { struct Obj *ba = &js_objs[f->node]; for (ju32 i = 0; i < ba->ne; i++) { PUSH(((Val *)(js_heap + ba->elems + 8))[i]); na++; } }
    for (ju32 i = 0; i < argc; i++) { PUSH(js_vs[base + i]); na++; }
    Val r = js_call(vobj(f->env), f->bthis, nb, na);
    js_vsp = sp0;
    return r;
}
static Val js_callv(Val fn, Val thisv, Val a, Val b)    /* llamada con 2 argumentos (para sort, etc.) */
{
    ju32 sp0 = js_vsp, base = js_vsp;
    PUSH(fn); PUSH(thisv); base = js_vsp; PUSH(a); PUSH(b);
    Val r = js_call(fn, thisv, base, 2);
    js_vsp = sp0;
    return r;
}
static Val js_construct(Val fn, ju32 base, ju32 argc)
{
    if (!js_isfn(fn)) { js_throw_err("TypeError", "no es un constructor"); return vundef(); }
    ju32 sp0 = js_vsp;
    PUSH(fn);
    Val pr = js_getk(fn, S_proto); if (js_thr) return vundef();
    Val o = js_onewv(OB_PLAIN, pr.t == T_OBJ ? pr.u.r : P_obj); if (js_thr) return vundef();
    PUSH(o);
    int sv = js_isnew; js_isnew = js_objs[fn.u.r].cls == OB_NATIVE;
    Val r = js_call(fn, o, base, argc);
    js_isnew = sv;
    js_vsp = sp0;
    if (js_thr) return vundef();
    if (r.t == T_OBJ) return r;
    if (js_objs[fn.u.r].cls == OB_NATIVE && r.t != T_UNDEF) return r;
    return o;
}

static Val js_toprim(Val v)
{
    if (v.t != T_OBJ) return v;
    if (js_isfn(v)) { if (js_objs[v.u.r].cls == OB_FN) return js_cstr("function () { [código] }"); return js_cstr("function () { [native code] }"); }
    int hint = js_hint; js_hint = 0;
    ju32 first = hint ? S_toString : S_valueOf, second = hint ? S_valueOf : S_toString;
    ju32 sp0 = js_vsp; PUSH(v);
    for (int k = 0; k < 2; k++) {
        Val f = js_getk(v, k ? second : first);
        if (js_thr) { js_vsp = sp0; return vundef(); }
        if (js_isfn(f)) {
            PUSH(f);
            Val r = js_call(f, v, js_vsp, 0);
            if (js_thr) { js_vsp = sp0; return vundef(); }
            if (r.t != T_OBJ) { js_vsp = sp0; return r; }
        }
    }
    js_vsp = sp0;
    js_throw_err("TypeError", "no se puede convertir el objeto a un valor primitivo");
    return vundef();
}

/* ---------- operadores ---------- */
static Val js_tostr_hint(Val v) { js_hint = 1; Val r = js_tostr(v); js_hint = 0; return r; }
static int js_cmpstr(ju32 a, ju32 b)
{
    ju32 la = SLEN(a), lb = SLEN(b), n = la < lb ? la : lb; const ju8 *x = (ju8 *)SCH(a), *y = (ju8 *)SCH(b);
    for (ju32 i = 0; i < n; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return la == lb ? 0 : la < lb ? -1 : 1;
}
static int js_toi32(double d) { if (d != d || js_isinf(d)) return 0; d = js_trunc(d); d = js_fmod(d, 4294967296.0); if (d < 0) d += 4294967296.0; return (int)(unsigned)(ju32)d; }
static Val js_binop(int op, Val a, Val b)
{
    switch (op) {
    case OP_ADD: {
        if (a.t == T_NUM && b.t == T_NUM) return vnum(a.u.n + b.u.n);
        PUSH(a); PUSH(b);
        Val pa = js_toprim(a); if (js_thr) { js_vsp -= 2; return vundef(); } PUSH(pa);
        Val pb = js_toprim(b); if (js_thr) { js_vsp -= 3; return vundef(); } PUSH(pb);
        Val r;
        if (pa.t == T_STR || pb.t == T_STR) {
            Val sa = js_tostr(pa); if (js_thr) { js_vsp -= 4; return vundef(); } PUSH(sa);
            Val sb = js_tostr(pb); if (js_thr) { js_vsp -= 5; return vundef(); } PUSH(sb);
            r = js_concat(sa, sb); js_vsp -= 2;
        } else r = vnum(js_tonum(pa) + js_tonum(pb));
        js_vsp -= 4; return r; }
    case OP_SUB: case OP_MUL: case OP_DIV: case OP_MOD: case OP_POW: {
        double x = js_tonum(a), y; if (js_thr) return vundef(); y = js_tonum(b); if (js_thr) return vundef();
        switch (op) { case OP_SUB: return vnum(x - y); case OP_MUL: return vnum(x * y); case OP_DIV: return vnum(x / y);
            case OP_MOD: return vnum(js_fmod(x, y)); default: return vnum(js_pow(x, y)); } }
    case OP_EQ: { int r = js_leq(a, b); return vbool(r); }
    case OP_NE: { int r = js_leq(a, b); return vbool(!r); }
    case OP_SEQ: return vbool(js_seq(a, b));
    case OP_SNE: return vbool(!js_seq(a, b));
    case OP_LT: case OP_GT: case OP_LE: case OP_GE: {
        PUSH(a); PUSH(b);
        Val pa = js_toprim(a); if (js_thr) { js_vsp -= 2; return vundef(); } PUSH(pa);
        Val pb = js_toprim(b); if (js_thr) { js_vsp -= 3; return vundef(); }
        js_vsp -= 3;
        if (pa.t == T_STR && pb.t == T_STR) {
            int c = js_cmpstr(pa.u.r, pb.u.r);
            return vbool(op == OP_LT ? c < 0 : op == OP_GT ? c > 0 : op == OP_LE ? c <= 0 : c >= 0);
        }
        double x = js_tonum(pa), y = js_tonum(pb);
        return vbool(op == OP_LT ? x < y : op == OP_GT ? x > y : op == OP_LE ? x <= y : x >= y); }
    case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR: case OP_USHR: {
        double xa = js_tonum(a); if (js_thr) return vundef(); double xb = js_tonum(b); if (js_thr) return vundef();
        int x = js_toi32(xa), y = js_toi32(xb);
        switch (op) {
        case OP_BAND: return vnum(x & y); case OP_BOR: return vnum(x | y); case OP_BXOR: return vnum(x ^ y);
        case OP_SHL: return vnum((int)((ju32)x << (y & 31))); case OP_SHR: return vnum(x >> (y & 31));
        default: return vnum((double)((ju32)x >> (y & 31))); } }
    case OP_INSTANCEOF: {
        if (!js_isfn(b)) { js_throw_err("TypeError", "el lado derecho de instanceof no es una función"); return vundef(); }
        if (a.t != T_OBJ) return vbool(0);
        Val pr = js_getk(b, S_proto); if (js_thr || pr.t != T_OBJ) return vbool(0);
        ju32 o = js_objs[a.u.r].proto;
        while (o != JS_NONE) { if (o == pr.u.r) return vbool(1); o = js_objs[o].proto; }
        return vbool(0); }
    case OP_IN: {
        if (b.t != T_OBJ) { js_throw_err("TypeError", "el lado derecho de 'in' no es un objeto"); return vundef(); }
        PUSH(b); Val k = js_tostr(a); if (js_thr) { js_vsp--; return vundef(); } PUSH(k);
        ju32 idx; int r;
        if (js_objs[b.u.r].cls == OB_ARR && js_idxkey(k, &idx)) r = idx < js_objs[b.u.r].ne; else r = js_hasin(b, k.u.r);
        js_vsp -= 2; return vbool(r); }
    }
    return vundef();
}

/* ---------- evaluación de expresiones ---------- */
static Val ev_args(ju32 list, ju32 env, ju32 *argc)            /* evalúa argumentos dejándolos en la pila */
{
    ju32 n = 0;
    for (ju32 a = list; a != JS_NONE; a = js_nodes[a].next) {
        if (js_nodes[a].type == N_SPREAD) {
            Val it = ev(js_nodes[a].a, env); if (js_thr) return vundef();
            ju32 itpos = js_vsp; PUSH(it);
            if (it.t == T_OBJ && js_objs[it.u.r].cls == OB_ARR) {
                for (ju32 i = 0; i < js_objs[it.u.r].ne; i++) { PUSH(((Val *)(js_heap + js_objs[it.u.r].elems + 8))[i]); n++; }
            } else if (it.t == T_STR) {
                ju32 i = 0, len = SLEN(it.u.r);
                while (i < len) { ju32 l = 1; ju8 c = (ju8)SCH(it.u.r)[i]; if (c >= 0xF0) l = 4; else if (c >= 0xE0) l = 3; else if (c >= 0xC0) l = 2; if (i + l > len) l = len - i;
                    Val s = js_str(SCH(it.u.r) + i, l); if (js_thr) return vundef(); PUSH(s); n++; i += l; }
            } else { js_throw_err("TypeError", "no es iterable"); return vundef(); }
            js_mv(&js_vs[itpos], &js_vs[itpos + 1], (js_vsp - itpos - 1) * (ju32)sizeof(Val)); js_vsp--;
        } else { Val v = ev(a, env); if (js_thr) return vundef(); PUSH(v); n++; }
    }
    *argc = n;
    return vundef();
}

static Val ev_call(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni];
    struct Node *c = &js_nodes[n->a];
    Val thisv = vundef(), fn;
    if (c->type == N_MEMBER || c->type == N_INDEX) {
        Val o = ev(c->a, env); if (js_thr) return vundef();
        if (js_shortc) return vundef();
        PUSH(o);
        if (c->op && (o.t == T_UNDEF || o.t == T_NULL)) { js_shortc = 1; return vundef(); }
        Val key;
        if (c->type == N_MEMBER) key = vstr(c->b); else { key = ev(c->b, env); if (js_thr) return vundef(); PUSH(key); }
        fn = js_get(o, key); if (js_thr) return vundef();
        thisv = o;
    } else {
        fn = ev(n->a, env); if (js_thr) return vundef();
        if (js_shortc) return vundef();
    }
    PUSH(fn); PUSH(thisv);
    if (n->op && (fn.t == T_UNDEF || fn.t == T_NULL)) { js_shortc = 1; return vundef(); }
    ju32 argc, base = js_vsp;
    ev_args(n->b, env, &argc); if (js_thr) return vundef();
    if (!js_isfn(fn)) {
        char m[100] = "no es una función"; 
        if (c->type == N_ID) { ju32 l = SLEN(c->a); if (l > 60) l = 60; js_cpy(m, SCH(c->a), l); js_cpy(m + l, " no es una función", 19); }
        else if (c->type == N_MEMBER) { ju32 l = SLEN(c->b); if (l > 60) l = 60; js_cpy(m, SCH(c->b), l); js_cpy(m + l, " no es una función", 19); }
        js_throw_err("TypeError", m); return vundef();
    }
    return js_call(fn, thisv, base, argc);
}

static Val ev_assign(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni];
    struct Node *t = &js_nodes[n->a];
    int op = n->op;
    if (op == 0) {
        if (t->type == N_ID) {
            Val v = ev(n->b, env); if (js_thr) return vundef();
            PUSH(v); env_assign(env, t->a, v); return v;
        }
        if (t->type == N_ARR || t->type == N_OBJ) { Val v = ev(n->b, env); if (js_thr) return vundef(); PUSH(v); js_bind(n->a, v, env, 0); return v; }
    }
    Val obj = vundef(), key = vundef(), cur;
    if (t->type == N_ID) {
        struct Prop *p = env_find(env, t->a);
        if (!p) { if (op == 0) { } else { js_throw_err("ReferenceError", "variable no definida"); return vundef(); } }
        cur = p ? p->v : vundef();
    } else if (t->type == N_MEMBER || t->type == N_INDEX) {
        obj = ev(t->a, env); if (js_thr) return vundef(); PUSH(obj);
        if (t->type == N_MEMBER) key = vstr(t->b); else { key = ev(t->b, env); if (js_thr) return vundef(); key = js_tostr(key); if (js_thr) return vundef(); PUSH(key); }
        if (op == 0) {
            Val v = ev(n->b, env); if (js_thr) return vundef(); PUSH(v);
            js_set(obj, key, v); return v;
        }
        cur = js_get(obj, key); if (js_thr) return vundef();
    } else { js_throw_err("SyntaxError", "objetivo de asignación no válido"); return vundef(); }
    PUSH(cur);
    Val res;
    if (op == OP_LAND || op == OP_LOR || op == OP_NULLISH) {
        int doit = op == OP_LAND ? js_truthy(cur) : op == OP_LOR ? !js_truthy(cur) : (cur.t == T_UNDEF || cur.t == T_NULL);
        if (!doit) return cur;
        res = ev(n->b, env); if (js_thr) return vundef();
    } else if (op == 0) { res = ev(n->b, env); if (js_thr) return vundef(); }
    else {
        Val r = ev(n->b, env); if (js_thr) return vundef(); PUSH(r);
        res = js_binop(op, cur, r); if (js_thr) return vundef();
    }
    PUSH(res);
    if (t->type == N_ID) env_assign(env, t->a, res); else js_set(obj, key, res);
    return res;
}

static Val ev_update(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni]; struct Node *t = &js_nodes[n->a];
    Val obj = vundef(), key = vundef(), cur;
    if (t->type == N_ID) {
        struct Prop *p = env_find(env, t->a);
        if (!p) { js_throw_err("ReferenceError", "variable no definida"); return vundef(); }
        cur = p->v;
    } else if (t->type == N_MEMBER || t->type == N_INDEX) {
        obj = ev(t->a, env); if (js_thr) return vundef(); PUSH(obj);
        if (t->type == N_MEMBER) key = vstr(t->b); else { key = ev(t->b, env); if (js_thr) return vundef(); key = js_tostr(key); if (js_thr) return vundef(); PUSH(key); }
        cur = js_get(obj, key); if (js_thr) return vundef();
    } else { js_throw_err("SyntaxError", "objetivo de ++/-- no válido"); return vundef(); }
    double old = js_tonum(cur); if (js_thr) return vundef();
    double nv = n->op == OP_INC ? old + 1 : old - 1;
    if (t->type == N_ID) env_assign(env, t->a, vnum(nv)); else js_set(obj, key, vnum(nv));
    return vnum(n->b ? nv : old);
}

static Val ev_obj(ju32 ni, ju32 env)
{
    Val o = js_onewv(OB_PLAIN, P_obj); if (js_thr) return vundef();
    PUSH(o);
    for (ju32 p = js_nodes[ni].a; p != JS_NONE; p = js_nodes[p].next) {
        struct Node *pn = &js_nodes[p];
        if (pn->op == 1) {
            Val s = ev(pn->b, env); if (js_thr) return vundef();
            if (s.t == T_OBJ) {
                PUSH(s); struct Obj *so = &js_objs[s.u.r];
                if (so->cls == OB_ARR) for (ju32 i = 0; i < so->ne && !js_thr; i++) js_set(o, vnum(i), ((Val *)(js_heap + so->elems + 8))[i]);
                for (ju32 k = 0; k < so->np && !js_thr; k++) { struct Prop *pp = (struct Prop *)(js_heap + so->props + 8) + k; js_setown(o.u.r, pp->key, pp->v); }
            }
            continue;
        }
        Val key;
        if (pn->op == 2) { key = ev(pn->a, env); if (js_thr) return vundef(); key = js_tostr(key); if (js_thr) return vundef(); }
        else key = vstr(js_nodes[pn->a].a);
        PUSH(key);
        Val v = ev(pn->b, env); if (js_thr) return vundef();
        js_setown(o.u.r, key.u.r, v);
        if (js_thr) return vundef();
    }
    return o;
}

static Val ev_unary(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni];
    if (n->op == OP_TYPEOF) {
        struct Node *a = &js_nodes[n->a];
        if (a->type == N_ID) { struct Prop *p = env_find(env, a->a); if (!p) return vstr(S_undefined); return vstr(js_typeof_str(p->v)); }
        EVC(v, n->a); return vstr(js_typeof_str(v));
    }
    if (n->op == OP_DELETE) {
        struct Node *a = &js_nodes[n->a];
        if (a->type != N_MEMBER && a->type != N_INDEX) return vbool(1);
        EVC(o, a->a); PUSH(o);
        Val k; if (a->type == N_MEMBER) k = vstr(a->b); else { k = ev(a->b, env); if (js_thr) return vundef(); k = js_tostr(k); if (js_thr) return vundef(); PUSH(k); }
        if (o.t != T_OBJ) return vbool(1);
        struct Obj *ob = &js_objs[o.u.r]; ju32 idx;
        if (ob->cls == OB_ARR && js_idxkey(k, &idx)) { if (idx < ob->ne) ((Val *)(js_heap + ob->elems + 8))[idx] = vundef(); return vbool(1); }
        struct Prop *p = js_pfind(ob, k.u.r);
        if (p) { struct Prop *base = (struct Prop *)(js_heap + ob->props + 8); ju32 i = (ju32)(p - base); js_mv(p, p + 1, (ob->np - i - 1) * (ju32)sizeof(struct Prop)); ob->np--; }
        return vbool(1);
    }
    EVC(v, n->a);
    switch (n->op) {
    case OP_NOT: return vbool(!js_truthy(v));
    case OP_NEG: { double d = js_tonum(v); if (js_thr) return vundef(); return vnum(-d); }
    case OP_POS: { double d = js_tonum(v); if (js_thr) return vundef(); return vnum(d); }
    case OP_BNOT: { double d = js_tonum(v); if (js_thr) return vundef(); return vnum((double)~js_toi32(d)); }
    default: return vundef();
    }
}

static Val ev_tpl(ju32 ni, ju32 env)
{
    Val acc = vstr(S_empty);
    int isstr = 1;
    for (ju32 p = js_nodes[ni].a; p != JS_NONE; p = js_nodes[p].next, isstr = !isstr) {
        Val s;
        if (isstr) s = vstr(js_nodes[p].a);
        else { Val v = ev(p, env); if (js_thr) return vundef(); PUSH(v); s = js_tostr_hint(v); if (js_thr) return vundef(); }
        PUSH(s);
        acc = js_concat(acc, s); if (js_thr) return vundef();
        PUSH(acc);
    }
    return acc;
}

static Val ev1(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni];
    switch (n->type) {
    case N_NUM: return vnum(js_numtab[n->a]);
    case N_STR: return vstr(n->a);
    case N_TPL: return ev_tpl(ni, env);
    case N_TRUE: return vbool(1);
    case N_FALSE: return vbool(0);
    case N_NULL: return vnull();
    case N_THIS: { struct Prop *p = env_find(env, S_this); return p ? p->v : vundef(); }
    case N_ID: {
        struct Prop *p = env_find(env, n->a);
        if (p) return p->v;
        if (SLEN(n->a) == 9 && js_eqn(SCH(n->a), "undefined", 9)) return vundef();
        char m[100]; ju32 l = SLEN(n->a); if (l > 60) l = 60; js_cpy(m, SCH(n->a), l); js_cpy(m + l, " no está definido", 18);
        js_throw_err("ReferenceError", m); return vundef(); }
    case N_ARR: {
        Val a = js_arrnew(); if (js_thr) return vundef(); PUSH(a);
        for (ju32 e = n->a; e != JS_NONE; e = js_nodes[e].next) {
            if (js_nodes[e].type == N_SPREAD) {
                Val it = ev(js_nodes[e].a, env); if (js_thr) return vundef(); PUSH(it);
                if (it.t == T_OBJ && js_objs[it.u.r].cls == OB_ARR) { for (ju32 i = 0; i < js_objs[it.u.r].ne && !js_thr; i++) js_eadd(a.u.r, ((Val *)(js_heap + js_objs[it.u.r].elems + 8))[i]); }
                else if (it.t == T_STR) { for (ju32 i = 0; i < SLEN(it.u.r) && !js_thr; ) { ju32 l = 1; ju8 c = (ju8)SCH(it.u.r)[i]; if (c >= 0xF0) l = 4; else if (c >= 0xE0) l = 3; else if (c >= 0xC0) l = 2; Val s = js_str(SCH(it.u.r) + i, l); if (js_thr) break; js_eadd(a.u.r, s); i += l; } }
                else js_throw_err("TypeError", "no es iterable");
            } else { Val v = ev(e, env); if (js_thr) return vundef(); js_eadd(a.u.r, v); }
            if (js_thr) return vundef();
        }
        return a; }
    case N_OBJ: return ev_obj(ni, env);
    case N_FUNC: {
        if (n->a != JS_NONE && !(n->op & 9)) {         /* expresión con nombre: el nombre se ve dentro */
            ju32 e2 = js_newenv(env); if (js_thr) return vundef(); PUSH(vobj(e2));
            Val f = js_mkfn(ni, e2); if (js_thr) return vundef(); PUSH(f); js_setown(e2, n->a, f); return f;
        }
        return js_mkfn(ni, env); }
    case N_UNARY: return ev_unary(ni, env);
    case N_UPDATE: return ev_update(ni, env);
    case N_BIN: {
        EVC(a, n->a); PUSH(a); EVC(b, n->b); PUSH(b);
        return js_binop(n->op, a, b); }
    case N_LOGIC: {
        EVC(a, n->a);
        if (n->op == OP_LAND) { if (!js_truthy(a)) return a; }
        else if (n->op == OP_LOR) { if (js_truthy(a)) return a; }
        else if (a.t != T_UNDEF && a.t != T_NULL) return a;
        return ev(n->b, env); }
    case N_ASSIGN: return ev_assign(ni, env);
    case N_COND: { EVC(c, n->a); return ev(js_truthy(c) ? n->b : n->c, env); }
    case N_CALL: return ev_call(ni, env);
    case N_NEW: {
        EVC(f, n->a); PUSH(f);
        ju32 argc, base = js_vsp; ev_args(n->b, env, &argc); if (js_thr) return vundef();
        return js_construct(f, base, argc); }
    case N_MEMBER: {
        EVC(o, n->a); if (js_shortc) return vundef();
        if (n->op && (o.t == T_UNDEF || o.t == T_NULL)) { js_shortc = 1; return vundef(); }
        PUSH(o); return js_get(o, vstr(n->b)); }
    case N_INDEX: {
        EVC(o, n->a); if (js_shortc) return vundef();
        if (n->op && (o.t == T_UNDEF || o.t == T_NULL)) { js_shortc = 1; return vundef(); }
        PUSH(o); EVC(k, n->b); PUSH(k); return js_get(o, k); }
    case N_SEQ: { EVC(a, n->a); (void)a; return ev(n->b, env); }
    default: js_throw_err("SyntaxError", "expresión no soportada"); return vundef();
    }
}
static Val ev(ju32 ni, ju32 env)
{
    ju32 sp = js_vsp;
    Val r = ev1(ni, env);
    js_vsp = sp;
    int t = js_nodes[ni].type;
    if (t != N_MEMBER && t != N_INDEX && t != N_CALL) js_shortc = 0;
    return r;
}

/* ---------- sentencias ---------- */
static int exec_list(ju32 h, ju32 env)
{
    for (; h != JS_NONE; h = js_nodes[h].next) { int c = exec(h, env); if (c || js_thr) return c; }
    return C_NORM;
}
static int exec_block(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni];
    if (!n->op) return exec_list(n->a, env);
    ju32 sp = js_vsp;
    ju32 e = js_newenv(env); if (js_thr) return C_NORM;
    PUSH(vobj(e));
    js_hoist_funcs(n->a, e);
    int c = js_thr ? C_NORM : exec_list(n->a, e);
    js_vsp = sp;
    return c;
}
/* ¿el bucle debe terminar? (tras ejecutar el cuerpo con código c) devuelve 1 = salir del bucle con code *out */
static int loop_ctl(int c, ju32 label, int *out)
{
    if (c == C_BRK) { if (js_lab == JS_NONE || js_lab == label) { js_lab = JS_NONE; *out = C_NORM; } else *out = C_BRK; return 1; }
    if (c == C_CONT) { if (js_lab == JS_NONE || js_lab == label) { js_lab = JS_NONE; return 0; } *out = C_CONT; return 1; }
    if (c == C_RET) { *out = C_RET; return 1; }
    return 0;
}
static ju32 js_curlabel = JS_NONE;

static int exec_forin(ju32 ni, ju32 env, ju32 label)
{
    struct Node *n = &js_nodes[ni];
    ju32 sp = js_vsp;
    int of = n->op & 1, fresh = n->op & 2;
    Val it = ev(n->b, env); if (js_thr) return C_NORM;
    PUSH(it);
    struct Node *decl = &js_nodes[n->a];
    int isdecl = decl->type == N_VAR; ju32 target = isdecl ? js_nodes[decl->a].a : n->a; int kind = isdecl ? decl->op : -1;
    Val keys = vundef();
    if (!of) {                                  /* for-in: lista de claves */
        keys = js_arrnew(); if (js_thr) return C_NORM; PUSH(keys);
        if (it.t == T_OBJ) {
            struct Obj *o = &js_objs[it.u.r];
            if (o->cls == OB_ARR) for (ju32 i = 0; i < o->ne && !js_thr; i++) { Val s = js_tostr(vnum(i)); if (js_thr) break; js_eadd(keys.u.r, s); }
            for (ju32 k = 0; k < o->np && !js_thr; k++) js_eadd(keys.u.r, vstr(((struct Prop *)(js_heap + o->props + 8))[k].key));
        } else if (it.t == T_STR) for (ju32 i = 0; i < SLEN(it.u.r) && !js_thr; i++) { Val s = js_tostr(vnum(i)); if (js_thr) break; js_eadd(keys.u.r, s); }
        if (js_thr) return C_NORM;
    } else if (it.t != T_STR && !(it.t == T_OBJ && js_objs[it.u.r].cls == OB_ARR)) { js_throw_err("TypeError", "el valor no es iterable"); return C_NORM; }
    ju32 loopenv = env;
    if (kind >= 1) { loopenv = js_newenv(env); if (js_thr) return C_NORM; PUSH(vobj(loopenv)); }
    int out = C_NORM;
    for (ju32 i = 0; !js_thr; i++) {
        Val v;
        if (!of) { struct Obj *ko = &js_objs[keys.u.r]; if (i >= ko->ne) break; v = ((Val *)(js_heap + ko->elems + 8))[i]; }
        else if (it.t == T_STR) {
            ju32 len = SLEN(it.u.r); ju32 pos = i;                 /* i = desplazamiento en bytes */
            if (pos >= len) break;
            ju32 l = 1; ju8 c = (ju8)SCH(it.u.r)[pos]; if (c >= 0xF0) l = 4; else if (c >= 0xE0) l = 3; else if (c >= 0xC0) l = 2; if (pos + l > len) l = len - pos;
            v = js_str(SCH(it.u.r) + pos, l); if (js_thr) break; i += l - 1;
        } else { struct Obj *ao = &js_objs[it.u.r]; if (i >= ao->ne) break; v = ((Val *)(js_heap + ao->elems + 8))[i]; }
        ju32 sp2 = js_vsp;
        PUSH(v);
        if (kind >= 1 && fresh) { loopenv = js_newenv(env); if (js_thr) break; PUSH(vobj(loopenv)); }
        js_bind(target, v, loopenv, kind >= 1 ? 2 : kind == 0 ? 1 : 0);
        if (js_thr) break;
        int c = exec(n->c, loopenv);
        js_vsp = sp2;
        if (js_thr) break;
        if (loop_ctl(c, label, &out)) break;
    }
    js_vsp = sp;
    return out;
}

static int exec_for(ju32 ni, ju32 env, ju32 label)
{
    struct Node *n = &js_nodes[ni];
    ju32 sp = js_vsp;
    ju32 le = env; int out = C_NORM;
    int lex = n->op & 1, fresh = n->op & 2;
    if (lex) { le = js_newenv(env); if (js_thr) return C_NORM; PUSH(vobj(le)); }
    if (n->a != JS_NONE) { exec(n->a, le); if (js_thr) { js_vsp = sp; return C_NORM; } }
    ju32 spl = js_vsp;
    for (;;) {
        if (n->b != JS_NONE) { Val t = ev(n->b, le); if (js_thr) break; if (!js_truthy(t)) break; }
        int c = exec(n->d, le);
        js_vsp = spl;
        if (js_thr) break;
        if (loop_ctl(c, label, &out)) break;
        if (lex && fresh) {                      /* copia del entorno para que los closures vean el valor de esa vuelta */
            ju32 ne = js_newenv(env); if (js_thr) break;
            struct Obj *o = &js_objs[le];
            js_vs[sp] = vobj(ne);
            for (ju32 k = 0; k < o->np && !js_thr; k++) { struct Prop *p = (struct Prop *)(js_heap + o->props + 8) + k; js_padd(ne, p->key, p->v); }
            le = ne;
        }
        if (n->c != JS_NONE) { ev(n->c, le); if (js_thr) break; }
        js_vsp = spl;
    }
    js_vsp = sp;
    return out;
}

static int exec_try(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni];
    ju32 sp = js_vsp;
    int code = exec(n->a, env);
    if (js_thr && n->c != JS_NONE) {
        Val ex = js_exc; js_thr = 0; js_exc = vundef();
        PUSH(ex);
        ju32 ce = env;
        if (n->b != JS_NONE) { ce = js_newenv(env); if (js_thr) { js_vsp = sp; return C_NORM; } PUSH(vobj(ce)); js_bind(n->b, ex, ce, 2); }
        if (!js_thr) code = exec(n->c, ce);
        else code = C_NORM;
    }
    if (n->d != JS_NONE) {
        int sthr = js_thr; Val sexc = js_exc, sret = js_ret; ju32 slab = js_lab;
        PUSH(sexc); PUSH(sret);
        js_thr = 0; js_exc = vundef();
        int fc = exec(n->d, env);
        if (js_thr || fc != C_NORM) { js_vsp = sp; return fc; }
        js_thr = sthr; js_exc = sexc; js_ret = sret; js_lab = slab;
    }
    js_vsp = sp;
    return code;
}

static int exec_switch(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni];
    ju32 sp = js_vsp;
    Val d = ev(n->a, env); if (js_thr) return C_NORM; PUSH(d);
    ju32 e = env;
    if (n->op) { e = js_newenv(env); if (js_thr) { js_vsp = sp; return C_NORM; } PUSH(vobj(e)); for (ju32 c = n->b; c != JS_NONE; c = js_nodes[c].next) js_hoist_funcs(js_nodes[c].b, e); }
    ju32 start = JS_NONE;
    for (ju32 c = n->b; c != JS_NONE; c = js_nodes[c].next) {
        if (js_nodes[c].a == JS_NONE) continue;
        Val t = ev(js_nodes[c].a, e); if (js_thr) { js_vsp = sp; return C_NORM; }
        if (js_seq(d, t)) { start = c; break; }
    }
    if (start == JS_NONE) for (ju32 c = n->b; c != JS_NONE; c = js_nodes[c].next) if (js_nodes[c].a == JS_NONE) { start = c; break; }
    int out = C_NORM;
    for (ju32 c = start; c != JS_NONE; c = js_nodes[c].next) {
        int code = exec_list(js_nodes[c].b, e);
        if (js_thr) break;
        if (code == C_BRK && js_lab == JS_NONE) break;
        if (code) { out = code; break; }
    }
    js_vsp = sp;
    return out;
}

static int exec(ju32 ni, ju32 env)
{
    struct Node *n = &js_nodes[ni];
    ju32 sp = js_vsp;
    int lab = (int)js_curlabel; js_curlabel = JS_NONE;
    switch (n->type) {
    case N_EXPR: ev(n->a, env); return C_NORM;
    case N_VAR:
        for (ju32 d = n->a; d != JS_NONE && !js_thr; d = js_nodes[d].next) {
            struct Node *dn = &js_nodes[d];
            if (dn->b == JS_NONE) { if (n->op >= 1) js_bind(dn->a, vundef(), env, 2); continue; }
            Val v = ev(dn->b, env); if (js_thr) break;
            PUSH(v);
            if (js_nodes[dn->b].type == N_FUNC || 0) { }
            js_bind(dn->a, v, env, n->op == 0 ? 1 : 2);
            js_vsp = sp;
        }
        return C_NORM;
    case N_FUNC: case N_EMPTY: return C_NORM;
    case N_BLOCK: return exec_block(ni, env);
    case N_IF: { Val c = ev(n->a, env); if (js_thr) return C_NORM; if (js_truthy(c)) return exec(n->b, env); if (n->c != JS_NONE) return exec(n->c, env); return C_NORM; }
    case N_FOR: return exec_for(ni, env, (ju32)lab);
    case N_FORIN: return exec_forin(ni, env, (ju32)lab);
    case N_WHILE: case N_DOWHILE: {
        int out = C_NORM, first = n->type == N_DOWHILE;
        for (;;) {
            if (!first) { Val c = ev(n->a, env); if (js_thr || !js_truthy(c)) break; }
            first = 0;
            int c = exec(n->b, env); js_vsp = sp;
            if (js_thr) break;
            if (loop_ctl(c, (ju32)lab, &out)) break;
            if (n->type == N_DOWHILE) { Val t = ev(n->a, env); if (js_thr || !js_truthy(t)) break; }
        }
        return out; }
    case N_RETURN: {
        Val v = vundef();
        if (n->a != JS_NONE) { v = ev(n->a, env); if (js_thr) return C_NORM; }
        js_ret = v; return C_RET; }
    case N_BREAK: js_lab = n->a; return C_BRK;
    case N_CONT: js_lab = n->a; return C_CONT;
    case N_THROW: { Val v = ev(n->a, env); if (js_thr) return C_NORM; js_throw_val(v); return C_NORM; }
    case N_TRY: return exec_try(ni, env);
    case N_SWITCH: return exec_switch(ni, env);
    case N_LABEL: {
        js_curlabel = n->a;
        int c = exec(n->b, env); js_curlabel = JS_NONE;
        if (c == C_BRK && js_lab == n->a) { js_lab = JS_NONE; return C_NORM; }
        return c; }
    default: ev(ni, env); return C_NORM;
    }
}

/* ======================= biblioteca estándar ======================= */
struct JSB { ju32 blk, len, cap; };
static void sb_init(struct JSB *s) { s->blk = 0; s->len = 0; s->cap = 0; }
static int sb_add(struct JSB *s, const char *p, ju32 n)
{
    if (s->len + n + 1 > s->cap) {
        ju32 nc = (s->len + n + 1) * 2; if (nc < 64) nc = 64;
        ju32 nb = js_halloc(nc, 4);
        if (!nb) { if (s->blk) HB(s->blk)->fl = 0; s->blk = 0; js_oom(); return 0; }
        if (s->len) js_cpy(js_heap + nb + 8, js_heap + s->blk + 8, s->len);
        if (s->blk) HB(s->blk)->fl = 0;
        s->blk = nb; s->cap = nc;
    }
    js_cpy(js_heap + s->blk + 8 + s->len, p, n); s->len += n;
    return 1;
}
static int sb_c(struct JSB *s, const char *z) { return sb_add(s, z, js_len(z)); }
static int sb_ch(struct JSB *s, char c) { return sb_add(s, &c, 1); }
static Val sb_done(struct JSB *s)
{
    Val r = js_str(s->blk ? (const char *)(js_heap + s->blk + 8) : "", s->len);
    if (s->blk) HB(s->blk)->fl = 0;
    s->blk = 0;
    return r;
}
static void sb_free(struct JSB *s) { if (s->blk) HB(s->blk)->fl = 0; s->blk = 0; }

#define ARG(i) ((ju32)(i) < argc ? js_vs[base + (i)] : vundef())
#define EL(o) ((Val *)(js_heap + js_objs[o].elems + 8))

static Val js_call3(Val fn, Val thisv, Val a, Val b, Val c)
{
    ju32 sp0 = js_vsp;
    PUSH(fn); PUSH(thisv); ju32 base = js_vsp; PUSH(a); PUSH(b); PUSH(c);
    Val r = js_call(fn, thisv, base, 3);
    js_vsp = sp0;
    return r;
}

/* ---- inspect (console.log) ---- */
static void js_inspect(Val v, struct JSB *sb, int depth, int top);
static int js_isident(ju32 k)
{
    ju32 n = SLEN(k); if (!n) return 0; const char *s = SCH(k);
    if (p_isdig(s[0])) return 0;
    for (ju32 i = 0; i < n; i++) if (!(p_isidstart((ju8)s[i]) || p_isdig(s[i]))) return 0;
    return 1;
}
static void js_quote(ju32 r, struct JSB *sb, int json)
{
    char q = '\'';
    if (!json) { int hs = 0, hd = 0; for (ju32 i = 0; i < SLEN(r); i++) { if (SCH(r)[i] == '\'') hs = 1; if (SCH(r)[i] == '"') hd = 1; } if (hs && !hd) q = '"'; } else q = '"';
    sb_ch(sb, q);
    for (ju32 i = 0; i < SLEN(r) && !js_thr; i++) {
        char c = SCH(r)[i];
        if (c == q || c == '\\') { sb_ch(sb, '\\'); sb_ch(sb, c); }
        else if (c == '\n') sb_c(sb, "\\n"); else if (c == '\t') sb_c(sb, "\\t"); else if (c == '\r') sb_c(sb, "\\r");
        else if (c == '\b') sb_c(sb, "\\b"); else if (c == '\f') sb_c(sb, "\\f");
        else if ((ju8)c < 32) { char b[8] = "\\u00"; b[4] = "0123456789abcdef"[(c >> 4) & 15]; b[5] = "0123456789abcdef"[c & 15]; sb_add(sb, b, 6); }
        else sb_ch(sb, c);
    }
    sb_ch(sb, q);
}
static void js_inspect(Val v, struct JSB *sb, int depth, int top)
{
    if (js_thr) return;
    switch (v.t) {
    case T_UNDEF: sb_c(sb, "undefined"); return;
    case T_NULL: sb_c(sb, "null"); return;
    case T_BOOL: sb_c(sb, v.u.r ? "true" : "false"); return;
    case T_NUM: { char b[40]; ju32 n; if (v.u.n == 0 && 1 / v.u.n < 0) { sb_c(sb, "-0"); return; } n = js_num2s(v.u.n, b); sb_add(sb, b, n); return; }
    case T_STR: if (top) sb_add(sb, SCH(v.u.r), SLEN(v.u.r)); else js_quote(v.u.r, sb, 0); return;
    }
    struct Obj *o = &js_objs[v.u.r];
    if (o->cls == OB_FN || o->cls == OB_NATIVE || o->cls == OB_BOUND) {
        sb_c(sb, "[Function"); 
        if (o->cls == OB_FN && js_nodes[o->node].a != JS_NONE) { sb_c(sb, ": "); sb_add(sb, SCH(js_nodes[o->node].a), SLEN(js_nodes[o->node].a)); } else sb_c(sb, " (anonymous)");
        sb_ch(sb, ']'); return;
    }
    /* errores: Nombre: mensaje */
    { ju32 pr = v.u.r; while (pr != JS_NONE) { if (pr == P_err) break; pr = js_objs[pr].proto; }
      if (pr != JS_NONE) { Val s = js_tostr(v); if (js_thr) return; sb_add(sb, SCH(s.u.r), SLEN(s.u.r)); return; } }
    if (depth > 2) { sb_c(sb, o->cls == OB_ARR ? "[Array]" : "[Object]"); return; }
    ju32 mark = sb->len;
    PUSH(v);
    int arr = o->cls == OB_ARR;
    if (!arr && o->proto != P_obj && o->proto != JS_NONE) {
        Val c = js_getk(v, S_ctor);
        if (c.t == T_OBJ && js_objs[c.u.r].cls == OB_FN && js_nodes[js_objs[c.u.r].node].a != JS_NONE) { ju32 nm = js_nodes[js_objs[c.u.r].node].a; sb_add(sb, SCH(nm), SLEN(nm)); sb_ch(sb, ' '); }
    }
    sb_c(sb, arr ? "[" : "{");
    int count = 0;
    if (arr) {
        for (ju32 i = 0; i < o->ne && !js_thr; i++) {
            if (i >= 100) { char b[40] = " ... "; ju32 n = 5; n += js_num2s(o->ne - 100, b + n); sb_add(sb, b, n); sb_c(sb, " more item"); if (o->ne - 100 > 1) sb_ch(sb, 's'); count++; break; }
            sb_c(sb, count ? ", " : " "); js_inspect(EL(v.u.r)[i], sb, depth + 1, 0); count++;
        }
    }
    for (ju32 k = 0; k < js_objs[v.u.r].np && !js_thr; k++) {
        struct Prop *p = (struct Prop *)(js_heap + js_objs[v.u.r].props + 8) + k;
        ju32 key = p->key; Val pv = p->v;
        sb_c(sb, count ? ", " : " ");
        if (js_isident(key)) sb_add(sb, SCH(key), SLEN(key)); else js_quote(key, sb, 0);
        sb_c(sb, ": "); js_inspect(pv, sb, depth + 1, 0); count++;
    }
    sb_c(sb, count ? (arr ? " ]" : " }") : (arr ? "]" : "}"));
    js_vsp--;
    (void)mark;
}

static void js_log(Val *args, ju32 n)
{
    struct JSB sb; sb_init(&sb);
    for (ju32 i = 0; i < n && !js_thr; i++) { if (i) sb_ch(&sb, ' '); js_inspect(args[i], &sb, 0, 1); }
    sb_ch(&sb, '\n');
    if (!js_thr && js_out) js_out((const char *)(js_heap + sb.blk + 8), sb.len);
    sb_free(&sb);
}

/* ---- JSON ---- */
static char js_indch = ' ';
static void js_json_str(Val v, struct JSB *sb, ju32 indent, ju32 level, int *ok)
{
    if (js_thr) return;
    switch (v.t) {
    case T_UNDEF: *ok = 0; return;
    case T_NULL: sb_c(sb, "null"); return;
    case T_BOOL: sb_c(sb, v.u.r ? "true" : "false"); return;
    case T_NUM: { if (js_isnan(v.u.n) || js_isinf(v.u.n)) { sb_c(sb, "null"); return; } char b[40]; ju32 n = js_num2s(v.u.n, b); sb_add(sb, b, n); return; }
    case T_STR: js_quote(v.u.r, sb, 1); return;
    }
    if (js_isfn(v)) { *ok = 0; return; }
    if (js_vsp > JS_VS_SZ - 200 || level > 30) { js_throw_err("TypeError", "estructura circular o demasiado profunda"); return; }
    PUSH(v);
    int arr = js_objs[v.u.r].cls == OB_ARR, first = 1;
    sb_ch(sb, arr ? '[' : '{');
    if (arr) {
        for (ju32 i = 0; i < js_objs[v.u.r].ne && !js_thr; i++) {
            if (!first) sb_ch(sb, ',');
            first = 0;
            if (indent) { sb_ch(sb, '\n'); for (ju32 k = 0; k < indent * (level + 1); k++) sb_ch(sb, js_indch); }
            int ok2 = 1; js_json_str(EL(v.u.r)[i], sb, indent, level + 1, &ok2); if (!ok2) sb_c(sb, "null");
        }
    } else {
        for (ju32 k = 0; k < js_objs[v.u.r].np && !js_thr; k++) {
            struct Prop *p = (struct Prop *)(js_heap + js_objs[v.u.r].props + 8) + k;
            ju32 key = p->key; Val pv = p->v;
            if (pv.t == T_UNDEF || js_isfn(pv)) continue;
            if (!first) sb_ch(sb, ',');
            first = 0;
            if (indent) { sb_ch(sb, '\n'); for (ju32 q = 0; q < indent * (level + 1); q++) sb_ch(sb, js_indch); }
            js_quote(key, sb, 1); sb_ch(sb, ':'); if (indent) sb_ch(sb, ' ');
            int ok2 = 1; js_json_str(pv, sb, indent, level + 1, &ok2);
        }
    }
    if (!first && indent) { sb_ch(sb, '\n'); for (ju32 k = 0; k < indent * level; k++) sb_ch(sb, js_indch); }
    sb_ch(sb, arr ? ']' : '}');
    js_vsp--;
}

struct JP { const char *s; ju32 n, i; };
static Val js_json_val(struct JP *p, int depth);
static void js_jws(struct JP *p) { while (p->i < p->n && js_isws(p->s[p->i])) p->i++; }
static Val js_json_err(void) { js_throw_err("SyntaxError", "JSON inválido"); return vundef(); }
static Val js_json_val(struct JP *p, int depth)
{
    js_jws(p);
    if (p->i >= p->n || depth > 30) return js_json_err();
    char c = p->s[p->i];
    if (c == '"') {
        struct JSB sb; sb_init(&sb); p->i++;
        while (p->i < p->n && p->s[p->i] != '"') {
            char ch = p->s[p->i++];
            if (ch == '\\') {
                if (p->i >= p->n) { sb_free(&sb); return js_json_err(); }
                char e = p->s[p->i++]; char o[4];
                switch (e) { case 'n': sb_ch(&sb, '\n'); break; case 't': sb_ch(&sb, '\t'); break; case 'r': sb_ch(&sb, '\r'); break; case 'b': sb_ch(&sb, '\b'); break; case 'f': sb_ch(&sb, '\f'); break;
                case 'u': { ju32 cp = 0; for (int k = 0; k < 4; k++) { int h = p->i < p->n ? p_hexv(p->s[p->i++]) : -1; if (h < 0) { sb_free(&sb); return js_json_err(); } cp = cp * 16 + (ju32)h; } ju32 l = p_utf8(o, cp); sb_add(&sb, o, l); break; }
                default: sb_ch(&sb, e); }
            } else sb_ch(&sb, ch);
        }
        if (p->i >= p->n) { sb_free(&sb); return js_json_err(); }
        p->i++;
        return sb_done(&sb);
    }
    if (c == '[' || c == '{') {
        int arr = c == '['; p->i++;
        Val o = arr ? js_arrnew() : js_onewv(OB_PLAIN, P_obj); if (js_thr) return vundef();
        PUSH(o); js_jws(p);
        if (p->i < p->n && p->s[p->i] == (arr ? ']' : '}')) { p->i++; return o; }
        for (;;) {
            Val key = vundef();
            if (!arr) {
                js_jws(p); if (p->i >= p->n || p->s[p->i] != '"') return js_json_err();
                key = js_json_val(p, depth + 1); if (js_thr) return vundef(); PUSH(key);
                js_jws(p); if (p->i >= p->n || p->s[p->i] != ':') return js_json_err(); p->i++;
            }
            Val v = js_json_val(p, depth + 1); if (js_thr) return vundef();
            if (arr) js_eadd(o.u.r, v); else js_set(o, key, v);
            if (js_thr) return vundef();
            js_jws(p);
            if (p->i < p->n && p->s[p->i] == ',') { p->i++; continue; }
            if (p->i < p->n && p->s[p->i] == (arr ? ']' : '}')) { p->i++; break; }
            return js_json_err();
        }
        return o;
    }
    if (p->n - p->i >= 4 && js_eqn(p->s + p->i, "true", 4)) { p->i += 4; return vbool(1); }
    if (p->n - p->i >= 5 && js_eqn(p->s + p->i, "false", 5)) { p->i += 5; return vbool(0); }
    if (p->n - p->i >= 4 && js_eqn(p->s + p->i, "null", 4)) { p->i += 4; return vnull(); }
    double d; ju32 k = js_s2num(p->s + p->i, p->n - p->i, &d);
    if (!k || p->s[p->i] == '+') return js_json_err();
    p->i += k; return vnum(d);
}

/* ---- identificadores de funciones nativas ---- */
#define NATIVES(X) \
 X(parseInt, "", "parseInt") X(parseFloat, "", "parseFloat") X(isNaN, "", "isNaN") X(isFinite, "", "isFinite") \
 X(Object, "", "Object") X(Array, "", "Array") X(String, "", "String") X(Number, "", "Number") X(Boolean, "", "Boolean") X(Date, "", "Date") X(Function, "", "Function") \
 X(Error, "", "Error") X(TypeError, "", "TypeError") X(RangeError, "", "RangeError") X(ReferenceError, "", "ReferenceError") X(SyntaxError, "", "SyntaxError") \
 X(O_keys, "Object", "keys") X(O_values, "Object", "values") X(O_entries, "Object", "entries") X(O_assign, "Object", "assign") X(O_freeze, "Object", "freeze") \
 X(O_create, "Object", "create") X(O_getProto, "Object", "getPrototypeOf") X(O_setProto, "Object", "setPrototypeOf") X(O_defProp, "Object", "defineProperty") \
 X(O_names, "Object", "getOwnPropertyNames") X(O_fromEntries, "Object", "fromEntries") X(O_isFrozen, "Object", "isFrozen") \
 X(OP_hasOwn, "Object.prototype", "hasOwnProperty") X(OP_toString, "Object.prototype", "toString") X(OP_valueOf, "Object.prototype", "valueOf") \
 X(F_call, "Function.prototype", "call") X(F_apply, "Function.prototype", "apply") X(F_bind, "Function.prototype", "bind") X(F_toString, "Function.prototype", "toString") \
 X(A_isArray, "Array", "isArray") X(A_from, "Array", "from") X(A_of, "Array", "of") \
 X(AP_push, "Array.prototype", "push") X(AP_pop, "Array.prototype", "pop") X(AP_shift, "Array.prototype", "shift") X(AP_unshift, "Array.prototype", "unshift") \
 X(AP_slice, "Array.prototype", "slice") X(AP_splice, "Array.prototype", "splice") X(AP_concat, "Array.prototype", "concat") X(AP_join, "Array.prototype", "join") \
 X(AP_indexOf, "Array.prototype", "indexOf") X(AP_lastIndexOf, "Array.prototype", "lastIndexOf") X(AP_includes, "Array.prototype", "includes") \
 X(AP_forEach, "Array.prototype", "forEach") X(AP_map, "Array.prototype", "map") X(AP_filter, "Array.prototype", "filter") X(AP_reduce, "Array.prototype", "reduce") \
 X(AP_reduceRight, "Array.prototype", "reduceRight") X(AP_find, "Array.prototype", "find") X(AP_findIndex, "Array.prototype", "findIndex") \
 X(AP_findLast, "Array.prototype", "findLast") X(AP_some, "Array.prototype", "some") X(AP_every, "Array.prototype", "every") X(AP_sort, "Array.prototype", "sort") \
 X(AP_reverse, "Array.prototype", "reverse") X(AP_fill, "Array.prototype", "fill") X(AP_flat, "Array.prototype", "flat") X(AP_flatMap, "Array.prototype", "flatMap") \
 X(AP_at, "Array.prototype", "at") X(AP_toString, "Array.prototype", "toString") X(AP_keys, "Array.prototype", "keys") \
 X(S_fromCharCode, "String", "fromCharCode") \
 X(SP_charAt, "String.prototype", "charAt") X(SP_charCodeAt, "String.prototype", "charCodeAt") X(SP_indexOf, "String.prototype", "indexOf") \
 X(SP_lastIndexOf, "String.prototype", "lastIndexOf") X(SP_slice, "String.prototype", "slice") X(SP_substring, "String.prototype", "substring") \
 X(SP_substr, "String.prototype", "substr") X(SP_upper, "String.prototype", "toUpperCase") X(SP_lower, "String.prototype", "toLowerCase") \
 X(SP_trim, "String.prototype", "trim") X(SP_trimStart, "String.prototype", "trimStart") X(SP_trimEnd, "String.prototype", "trimEnd") X(SP_split, "String.prototype", "split") \
 X(SP_replace, "String.prototype", "replace") X(SP_replaceAll, "String.prototype", "replaceAll") X(SP_includes, "String.prototype", "includes") \
 X(SP_startsWith, "String.prototype", "startsWith") X(SP_endsWith, "String.prototype", "endsWith") X(SP_repeat, "String.prototype", "repeat") \
 X(SP_padStart, "String.prototype", "padStart") X(SP_padEnd, "String.prototype", "padEnd") X(SP_concat, "String.prototype", "concat") X(SP_at, "String.prototype", "at") \
 X(SP_toString, "String.prototype", "toString") X(SP_localeCompare, "String.prototype", "localeCompare") \
 X(N_isInteger, "Number", "isInteger") X(N_isFinite, "Number", "isFinite") X(N_isNaN, "Number", "isNaN") X(N_isSafe, "Number", "isSafeInteger") \
 X(NP_toString, "Number.prototype", "toString") X(NP_toFixed, "Number.prototype", "toFixed") X(NP_valueOf, "Number.prototype", "valueOf") \
 X(BP_toString, "Boolean.prototype", "toString") \
 X(M_abs, "Math", "abs") X(M_floor, "Math", "floor") X(M_ceil, "Math", "ceil") X(M_round, "Math", "round") X(M_trunc, "Math", "trunc") X(M_sign, "Math", "sign") \
 X(M_sqrt, "Math", "sqrt") X(M_cbrt, "Math", "cbrt") X(M_pow, "Math", "pow") X(M_min, "Math", "min") X(M_max, "Math", "max") X(M_random, "Math", "random") \
 X(M_sin, "Math", "sin") X(M_cos, "Math", "cos") X(M_tan, "Math", "tan") X(M_atan, "Math", "atan") X(M_atan2, "Math", "atan2") X(M_exp, "Math", "exp") \
 X(M_log, "Math", "log") X(M_log2, "Math", "log2") X(M_log10, "Math", "log10") X(M_hypot, "Math", "hypot") X(M_imul, "Math", "imul") \
 X(J_stringify, "JSON", "stringify") X(J_parse, "JSON", "parse") \
 X(C_log, "console", "log") X(C_error, "console", "error") X(C_warn, "console", "warn") X(C_info, "console", "info") \
 X(D_now, "Date", "now") X(DP_getTime, "Date.prototype", "getTime") X(EP_toString, "Error.prototype", "toString")
enum {
    NID_0 = 0,
#define X(id, t, n) NID_##id,
NATIVES(X)
#undef X
    NID_END
};

/* ---- implementación de las funciones nativas ---- */
#define THISARR if (!js_isarr(thisv)) { js_throw_err("TypeError", "this no es un array"); return vundef(); }
#define NUMARG(i) js_tonum(ARG(i))
static double js_relidx(double d, ju32 len, double dflt, int has)
{
    if (!has) return dflt;
    d = js_tointeger(d);
    if (d < 0) { d += len; if (d < 0) d = 0; } else if (d > len) d = len;
    return d;
}
static int js_includes_eq(Val a, Val b) { if (a.t == T_NUM && b.t == T_NUM && a.u.n != a.u.n && b.u.n != b.u.n) return 1; return js_seq(a, b); }

static void js_flat_into(ju32 dst, Val src, double depth)
{
    for (ju32 i = 0; i < js_objs[src.u.r].ne && !js_thr; i++) {
        Val e = EL(src.u.r)[i];
        if (depth >= 1 && js_isarr(e)) js_flat_into(dst, e, depth - 1); else js_eadd(dst, e);
    }
}
static ju32 js_utf8len(ju8 c, ju32 left) { ju32 l = 1; if (c >= 0xF0) l = 4; else if (c >= 0xE0) l = 3; else if (c >= 0xC0) l = 2; return l > left ? left : l; }
static int js_find(const char *h, ju32 hn, const char *n, ju32 nn_, ju32 from)
{
    if (nn_ == 0) return from <= hn ? (int)from : -1;
    for (ju32 i = from; i + nn_ <= hn; i++) if (h[i] == n[0] && js_eqn(h + i, n, nn_)) return (int)i;
    return -1;
}
static ju32 js_numtoradix(double x, ju32 radix, char *out)
{
    ju32 n = 0; if (x < 0) { out[n++] = '-'; x = -x; }
    jld ip = (jld)js_floor(x), fp = (jld)x - ip; static char t[1200]; int k = 0;
    if (ip == 0) t[k++] = '0';
    while (ip >= 1 && k < 1100) { jld q = (jld)js_floor((double)(ip / radix)); int d = (int)(ip - q * radix + 0.5L); if (d >= (int)radix) { d = 0; q += 1; } if (d < 0) d = 0; t[k++] = "0123456789abcdefghijklmnopqrstuvwxyz"[d]; ip = q; }
    while (k) out[n++] = t[--k];
    if (fp > 0) { out[n++] = '.'; for (int i = 0; i < 52 && fp > 0; i++) { fp *= radix; int d = (int)fp; out[n++] = "0123456789abcdefghijklmnopqrstuvwxyz"[d]; fp -= d; } }
    out[n] = 0; return n;
}

static Val js_err_ctor(ju32 nid, Val thisv, ju32 base, ju32 argc)
{
    Val o = thisv;
    if (!js_isnew) { o = js_onewv(OB_PLAIN, P_err); if (js_thr) return vundef(); }
    PUSH(o);
    if (argc && ARG(0).t != T_UNDEF) { Val m = js_tostr(ARG(0)); if (js_thr) return vundef(); PUSH(m); js_setown(o.u.r, S_message, m); }
    (void)nid;
    return o;
}

static Val js_native(ju32 nid, Val thisv, ju32 base, ju32 argc)
{
    switch (nid) {
    case NID_parseInt: {
        Val sv = js_tostr(ARG(0)); if (js_thr) return vundef(); PUSH(sv);
        const char *s = SCH(sv.u.r); ju32 n = SLEN(sv.u.r), i = 0; int neg = 0; double radix = NUMARG(1); int r = (int)(radix == radix ? radix : 0);
        while (i < n && js_isws(s[i])) i++;
        if (i < n && (s[i] == '-' || s[i] == '+')) { neg = s[i] == '-'; i++; }
        if ((r == 0 || r == 16) && i + 1 < n && s[i] == '0' && (s[i + 1] | 32) == 'x') { i += 2; r = 16; }
        if (r == 0) r = 10;
        if (r < 2 || r > 36) return vnum(js_nan());
        double v = 0; int any = 0;
        for (; i < n; i++) { int d = p_isdig(s[i]) ? s[i] - '0' : ((s[i] | 32) >= 'a' && (s[i] | 32) <= 'z') ? (s[i] | 32) - 'a' + 10 : 99; if (d >= r) break; v = v * r + d; any = 1; }
        return any ? vnum(neg ? -v : v) : vnum(js_nan()); }
    case NID_parseFloat: {
        Val sv = js_tostr(ARG(0)); if (js_thr) return vundef();
        const char *s = SCH(sv.u.r); ju32 n = SLEN(sv.u.r), i = 0; while (i < n && js_isws(s[i])) i++;
        double d; ju32 k = js_s2num(s + i, n - i, &d); return k ? vnum(d) : vnum(js_nan()); }
    case NID_isNaN: { double d = NUMARG(0); return vbool(d != d); }
    case NID_isFinite: { double d = NUMARG(0); return vbool(d == d && !js_isinf(d)); }
    case NID_Object: { Val a = ARG(0); if (a.t == T_OBJ) return a; return js_onewv(OB_PLAIN, P_obj); }
    case NID_Array: {
        Val a = js_arrnew(); if (js_thr) return vundef(); PUSH(a);
        if (argc == 1 && ARG(0).t == T_NUM) { double n = ARG(0).u.n; if (n < 0 || n != js_floor(n) || n > 1e6) { js_throw_err("RangeError", "longitud de array no válida"); return vundef(); } for (ju32 i = 0; i < (ju32)n && !js_thr; i++) js_eadd(a.u.r, vundef()); }
        else for (ju32 i = 0; i < argc && !js_thr; i++) js_eadd(a.u.r, js_vs[base + i]);
        return a; }
    case NID_String: { if (!argc) return vstr(S_empty); return js_tostr(ARG(0)); }
    case NID_Number: { if (!argc) return vnum(0); double d = NUMARG(0); return vnum(d); }
    case NID_Boolean: return vbool(js_truthy(ARG(0)));
    case NID_Function: js_throw_err("TypeError", "Function() no está soportado"); return vundef();
    case NID_Date: {
        Val o = js_isnew ? thisv : js_onewv(OB_PLAIN, js_objs[P_obj].proto); if (js_thr) return vundef();
        if (!js_isnew) return js_cstr("Date");
        PUSH(o);
        double t = argc && ARG(0).t == T_NUM ? ARG(0).u.n : (js_now ? js_now() : 0);
        js_setc(o.u.r, "t", vnum(t));
        return o; }
    case NID_Error: case NID_TypeError: case NID_RangeError: case NID_ReferenceError: case NID_SyntaxError: return js_err_ctor(nid, thisv, base, argc);
    case NID_D_now: return vnum(js_now ? js_now() : 0);
    case NID_DP_getTime: { Val t = js_get(thisv, vstr(p_intern("t", 1))); return t; }
    case NID_EP_toString: {
        Val nm = js_getk(thisv, S_name), ms = js_getk(thisv, S_message); if (js_thr) return vundef();
        PUSH(nm); nm = nm.t == T_UNDEF ? js_cstr("Error") : js_tostr(nm); PUSH(nm); ms = ms.t == T_UNDEF ? vstr(S_empty) : js_tostr(ms); PUSH(ms);
        if (js_thr) return vundef();
        if (!SLEN(ms.u.r)) return nm;
        Val sep = js_cstr(": "); PUSH(sep); Val r = js_concat(nm, sep); PUSH(r); return js_concat(r, ms); }

    /* ---- Object ---- */
    case NID_O_keys: case NID_O_values: case NID_O_entries: case NID_O_names: {
        Val o = ARG(0); Val r = js_arrnew(); if (js_thr) return vundef(); PUSH(r);
        if (o.t == T_STR && nid != NID_O_names) { for (ju32 i = 0; i < SLEN(o.u.r) && !js_thr; i++) { Val k = js_tostr(vnum(i)); PUSH(k); Val v = js_str(SCH(o.u.r) + i, 1); PUSH(v); if (js_thr) break;
            if (nid == NID_O_keys) js_eadd(r.u.r, k); else if (nid == NID_O_values) js_eadd(r.u.r, v); else { Val p = js_arrnew(); PUSH(p); js_eadd(p.u.r, k); js_eadd(p.u.r, v); js_eadd(r.u.r, p); } } return r; }
        if (o.t != T_OBJ) return r;
        PUSH(o);
        ju32 oi = o.u.r;
        if (js_objs[oi].cls == OB_ARR) for (ju32 i = 0; i < js_objs[oi].ne && !js_thr; i++) {
            Val k = js_tostr(vnum(i)); if (js_thr) break; PUSH(k); Val v = EL(oi)[i];
            if (nid == NID_O_keys || nid == NID_O_names) js_eadd(r.u.r, k); else if (nid == NID_O_values) js_eadd(r.u.r, v);
            else { Val p = js_arrnew(); if (js_thr) break; PUSH(p); js_eadd(p.u.r, k); js_eadd(p.u.r, v); js_eadd(r.u.r, p); }
        }
        for (ju32 k = 0; k < js_objs[oi].np && !js_thr; k++) {
            struct Prop *p = (struct Prop *)(js_heap + js_objs[oi].props + 8) + k; Val key = vstr(p->key), v = p->v;
            if (nid == NID_O_keys || nid == NID_O_names) js_eadd(r.u.r, key); else if (nid == NID_O_values) js_eadd(r.u.r, v);
            else { Val pr = js_arrnew(); if (js_thr) break; PUSH(pr); js_eadd(pr.u.r, key); js_eadd(pr.u.r, v); js_eadd(r.u.r, pr); }
        }
        return r; }
    case NID_O_assign: {
        Val t = ARG(0); if (t.t != T_OBJ) { js_throw_err("TypeError", "destino no válido"); return vundef(); }
        for (ju32 a = 1; a < argc && !js_thr; a++) {
            Val s = js_vs[base + a]; if (s.t != T_OBJ) continue;
            if (js_objs[s.u.r].cls == OB_ARR) for (ju32 i = 0; i < js_objs[s.u.r].ne && !js_thr; i++) js_set(t, vnum(i), EL(s.u.r)[i]);
            for (ju32 k = 0; k < js_objs[s.u.r].np && !js_thr; k++) { struct Prop *p = (struct Prop *)(js_heap + js_objs[s.u.r].props + 8) + k; js_set(t, vstr(p->key), p->v); }
        }
        return t; }
    case NID_O_freeze: return ARG(0);
    case NID_O_isFrozen: return vbool(0);
    case NID_O_create: { Val p = ARG(0); return js_onewv(OB_PLAIN, p.t == T_OBJ ? p.u.r : JS_NONE); }
    case NID_O_getProto: { Val o = ARG(0); if (o.t != T_OBJ) return vnull(); ju32 p = js_objs[o.u.r].proto; return p == JS_NONE ? vnull() : vobj(p); }
    case NID_O_setProto: { Val o = ARG(0), p = ARG(1); if (o.t == T_OBJ) js_objs[o.u.r].proto = p.t == T_OBJ ? p.u.r : JS_NONE; return o; }
    case NID_O_defProp: { Val o = ARG(0), d = ARG(2); if (o.t == T_OBJ && d.t == T_OBJ) { Val v = js_getk(d, S_value); js_set(o, ARG(1), v); } return o; }
    case NID_O_fromEntries: {
        Val a = ARG(0); Val o = js_onewv(OB_PLAIN, P_obj); if (js_thr) return vundef(); PUSH(o);
        if (js_isarr(a)) for (ju32 i = 0; i < js_objs[a.u.r].ne && !js_thr; i++) { Val e = EL(a.u.r)[i]; if (js_isarr(e) && js_objs[e.u.r].ne >= 1) js_set(o, EL(e.u.r)[0], js_objs[e.u.r].ne > 1 ? EL(e.u.r)[1] : vundef()); }
        return o; }
    case NID_OP_hasOwn: {
        Val k = js_tostr(ARG(0)); if (js_thr) return vundef(); PUSH(k);
        ju32 idx; if (thisv.t == T_OBJ && js_objs[thisv.u.r].cls == OB_ARR && js_idxkey(k, &idx)) return vbool(idx < js_objs[thisv.u.r].ne);
        return vbool(js_has(thisv, k.u.r)); }
    case NID_OP_toString: {
        if (js_isarr(thisv)) return js_cstr("[object Array]");
        if (thisv.t == T_NULL) return js_cstr("[object Null]");
        if (thisv.t == T_UNDEF) return js_cstr("[object Undefined]");
        if (js_isfn(thisv)) return js_cstr("[object Function]");
        return js_cstr("[object Object]"); }
    case NID_OP_valueOf: return thisv;

    /* ---- Function.prototype ---- */
    case NID_F_call: return js_call(thisv, ARG(0), base + 1, argc ? argc - 1 : 0);
    case NID_F_apply: {
        Val a = ARG(1); ju32 nb = js_vsp, n = 0;
        if (js_isarr(a)) { for (ju32 i = 0; i < js_objs[a.u.r].ne; i++) { PUSH(EL(a.u.r)[i]); n++; } }
        return js_call(thisv, ARG(0), nb, n); }
    case NID_F_bind: {
        if (!js_isfn(thisv)) { js_throw_err("TypeError", "bind sobre algo que no es una función"); return vundef(); }
        Val b = js_onewv(OB_BOUND, P_fn); if (js_thr) return vundef(); PUSH(b);
        js_objs[b.u.r].env = thisv.u.r; js_objs[b.u.r].bthis = ARG(0);
        if (argc > 1) { Val a = js_arrnew(); if (js_thr) return vundef(); js_objs[b.u.r].node = a.u.r; PUSH(a); for (ju32 i = 1; i < argc && !js_thr; i++) js_eadd(a.u.r, js_vs[base + i]); }
        return b; }
    case NID_F_toString: return js_cstr("function () { [código] }");

    /* ---- Array ---- */
    case NID_A_isArray: return vbool(js_isarr(ARG(0)));
    case NID_A_of: { Val a = js_arrnew(); if (js_thr) return vundef(); PUSH(a); for (ju32 i = 0; i < argc && !js_thr; i++) js_eadd(a.u.r, js_vs[base + i]); return a; }
    case NID_A_from: {
        Val s = ARG(0), f = ARG(1); Val a = js_arrnew(); if (js_thr) return vundef(); PUSH(a); PUSH(s);
        if (s.t == T_STR) {
            for (ju32 i = 0; i < SLEN(s.u.r) && !js_thr; ) { ju32 l = js_utf8len((ju8)SCH(s.u.r)[i], SLEN(s.u.r) - i); Val c = js_str(SCH(s.u.r) + i, l); if (js_thr) break; PUSH(c); js_eadd(a.u.r, c); i += l; }
        } else if (s.t == T_OBJ) {
            Val ln = js_getk(s, S_length); ju32 n = js_toint(js_tonum(ln));
            if (n > 1000000) n = 1000000;
            for (ju32 i = 0; i < n && !js_thr; i++) { Val e = js_get(s, vnum(i)); if (js_thr) break; PUSH(e); js_eadd(a.u.r, e); }
        }
        if (js_isfn(f)) for (ju32 i = 0; i < js_objs[a.u.r].ne && !js_thr; i++) { Val r = js_callv(f, vundef(), EL(a.u.r)[i], vnum(i)); if (js_thr) break; EL(a.u.r)[i] = r; }
        return a; }
    case NID_AP_push: { THISARR for (ju32 i = 0; i < argc && !js_thr; i++) js_eadd(thisv.u.r, js_vs[base + i]); return vnum(js_objs[thisv.u.r].ne); }
    case NID_AP_pop: { THISARR struct Obj *o = &js_objs[thisv.u.r]; if (!o->ne) return vundef(); return EL(thisv.u.r)[--o->ne]; }
    case NID_AP_shift: { THISARR struct Obj *o = &js_objs[thisv.u.r]; if (!o->ne) return vundef(); Val f = EL(thisv.u.r)[0]; js_mv(EL(thisv.u.r), EL(thisv.u.r) + 1, (o->ne - 1) * (ju32)sizeof(Val)); o->ne--; return f; }
    case NID_AP_unshift: {
        THISARR ju32 oi = thisv.u.r, n = js_objs[oi].ne;
        for (ju32 i = 0; i < argc && !js_thr; i++) js_eadd(oi, vundef());
        if (js_thr) return vundef();
        js_mv(EL(oi) + argc, EL(oi), n * (ju32)sizeof(Val));
        for (ju32 i = 0; i < argc; i++) EL(oi)[i] = js_vs[base + i];
        return vnum(js_objs[oi].ne); }
    case NID_AP_slice: {
        THISARR ju32 len = js_objs[thisv.u.r].ne;
        ju32 s = (ju32)js_relidx(NUMARG(0), len, 0, argc > 0 && ARG(0).t != T_UNDEF), e = (ju32)js_relidx(NUMARG(1), len, len, argc > 1 && ARG(1).t != T_UNDEF);
        Val r = js_arrnew(); if (js_thr) return vundef(); PUSH(r);
        for (ju32 i = s; i < e && !js_thr; i++) js_eadd(r.u.r, EL(thisv.u.r)[i]);
        return r; }
    case NID_AP_splice: {
        THISARR ju32 oi = thisv.u.r, len = js_objs[oi].ne;
        ju32 s = (ju32)js_relidx(NUMARG(0), len, 0, argc > 0);
        ju32 dc = argc == 0 ? 0 : argc == 1 ? len - s : (ju32)(NUMARG(1) < 0 ? 0 : NUMARG(1) > len - s ? len - s : js_tointeger(NUMARG(1)));
        ju32 k = argc > 2 ? argc - 2 : 0;
        Val r = js_arrnew(); if (js_thr) return vundef(); PUSH(r);
        for (ju32 i = 0; i < dc && !js_thr; i++) js_eadd(r.u.r, EL(oi)[s + i]);
        if (js_thr) return vundef();
        if (k > dc) { for (ju32 i = 0; i < k - dc && !js_thr; i++) js_eadd(oi, vundef()); if (js_thr) return vundef(); js_mv(EL(oi) + s + k, EL(oi) + s + dc, (len - s - dc) * (ju32)sizeof(Val)); }
        else if (k < dc) { js_mv(EL(oi) + s + k, EL(oi) + s + dc, (len - s - dc) * (ju32)sizeof(Val)); js_objs[oi].ne = len - (dc - k); }
        for (ju32 i = 0; i < k; i++) EL(oi)[s + i] = js_vs[base + 2 + i];
        return r; }
    case NID_AP_concat: {
        THISARR Val r = js_arrnew(); if (js_thr) return vundef(); PUSH(r);
        for (ju32 a = 0; a <= argc && !js_thr; a++) {
            Val s = a == 0 ? thisv : js_vs[base + a - 1];
            if (js_isarr(s)) { for (ju32 i = 0; i < js_objs[s.u.r].ne && !js_thr; i++) js_eadd(r.u.r, EL(s.u.r)[i]); } else js_eadd(r.u.r, s);
        }
        return r; }
    case NID_AP_join: case NID_AP_toString: {
        THISARR Val sep = vundef();
        if (nid == NID_AP_join && argc && ARG(0).t != T_UNDEF) { sep = js_tostr(ARG(0)); if (js_thr) return vundef(); PUSH(sep); }
        struct JSB sb; sb_init(&sb);
        for (ju32 i = 0; i < js_objs[thisv.u.r].ne && !js_thr; i++) {
            if (i) { if (sep.t == T_STR) sb_add(&sb, SCH(sep.u.r), SLEN(sep.u.r)); else sb_ch(&sb, ','); }
            Val e = EL(thisv.u.r)[i];
            if (e.t == T_UNDEF || e.t == T_NULL) continue;
            Val s = js_tostr(e); if (js_thr) break; sb_add(&sb, SCH(s.u.r), SLEN(s.u.r));
        }
        if (js_thr) { sb_free(&sb); return vundef(); }
        return sb_done(&sb); }
    case NID_AP_indexOf: case NID_AP_includes: case NID_AP_lastIndexOf: {
        THISARR ju32 len = js_objs[thisv.u.r].ne; Val x = ARG(0);
        if (nid == NID_AP_lastIndexOf) { for (int i = (int)len - 1; i >= 0; i--) if (js_seq(EL(thisv.u.r)[i], x)) return vnum(i); return vnum(-1); }
        ju32 from = (ju32)js_relidx(NUMARG(1), len, 0, argc > 1);
        for (ju32 i = from; i < len; i++) if (nid == NID_AP_includes ? js_includes_eq(EL(thisv.u.r)[i], x) : js_seq(EL(thisv.u.r)[i], x)) return nid == NID_AP_includes ? vbool(1) : vnum(i);
        return nid == NID_AP_includes ? vbool(0) : vnum(-1); }
    case NID_AP_forEach: case NID_AP_map: case NID_AP_filter: case NID_AP_some: case NID_AP_every: case NID_AP_find: case NID_AP_findIndex: case NID_AP_findLast: case NID_AP_flatMap: {
        THISARR Val f = ARG(0), ta = ARG(1);
        if (!js_isfn(f)) { js_throw_err("TypeError", "el argumento no es una función"); return vundef(); }
        Val r = vundef();
        if (nid == NID_AP_map || nid == NID_AP_filter || nid == NID_AP_flatMap) { r = js_arrnew(); if (js_thr) return vundef(); PUSH(r); }
        ju32 oi = thisv.u.r;
        for (ju32 n = 0; n < js_objs[oi].ne && !js_thr; n++) {
            ju32 i = nid == NID_AP_findLast ? js_objs[oi].ne - 1 - n : n;
            Val e = EL(oi)[i]; PUSH(e);
            Val c = js_call3(f, ta, e, vnum(i), thisv); if (js_thr) return vundef();
            if (nid == NID_AP_map) js_eadd(r.u.r, c);
            else if (nid == NID_AP_flatMap) { if (js_isarr(c)) { for (ju32 q = 0; q < js_objs[c.u.r].ne && !js_thr; q++) js_eadd(r.u.r, EL(c.u.r)[q]); } else js_eadd(r.u.r, c); }
            else if (nid == NID_AP_filter) { if (js_truthy(c)) js_eadd(r.u.r, e); }
            else if (nid == NID_AP_some) { if (js_truthy(c)) return vbool(1); }
            else if (nid == NID_AP_every) { if (!js_truthy(c)) return vbool(0); }
            else if (nid == NID_AP_find || nid == NID_AP_findLast) { if (js_truthy(c)) return e; }
            else if (nid == NID_AP_findIndex) { if (js_truthy(c)) return vnum(i); }
        }
        if (js_thr) return vundef();
        if (nid == NID_AP_some) return vbool(0);
        if (nid == NID_AP_every) return vbool(1);
        if (nid == NID_AP_findIndex) return vnum(-1);
        return r; }
    case NID_AP_reduce: case NID_AP_reduceRight: {
        THISARR Val f = ARG(0); if (!js_isfn(f)) { js_throw_err("TypeError", "el argumento no es una función"); return vundef(); }
        ju32 oi = thisv.u.r, len = js_objs[oi].ne; int right = nid == NID_AP_reduceRight;
        Val acc; ju32 n0 = 0;
        if (argc >= 2) acc = ARG(1); else { if (!len) { js_throw_err("TypeError", "reduce de un array vacío sin valor inicial"); return vundef(); } acc = right ? EL(oi)[len - 1] : EL(oi)[0]; n0 = 1; }
        for (ju32 n = n0; n < len && !js_thr; n++) {
            ju32 i = right ? len - 1 - n : n; if (i >= js_objs[oi].ne) break;
            PUSH(acc);
            ju32 sp = js_vsp; PUSH(f); PUSH(vundef()); ju32 b2 = js_vsp; PUSH(acc); PUSH(EL(oi)[i]); PUSH(vnum(i)); PUSH(thisv);
            acc = js_call(f, vundef(), b2, 4); js_vsp = sp - 1;
        }
        return js_thr ? vundef() : acc; }
    case NID_AP_sort: {
        THISARR Val f = ARG(0); ju32 oi = thisv.u.r;
        for (ju32 i = 1; i < js_objs[oi].ne && !js_thr; i++) {
            Val key = EL(oi)[i]; PUSH(key);
            int j = (int)i - 1;
            while (j >= 0 && !js_thr) {
                Val cur = EL(oi)[j]; int gt;
                if (js_isfn(f)) { Val r = js_callv(f, vundef(), cur, key); if (js_thr) break; double d = js_tonum(r); gt = d > 0; }
                else {
                    if (cur.t == T_UNDEF) gt = key.t != T_UNDEF; else if (key.t == T_UNDEF) gt = 0;
                    else { Val a = js_tostr(cur); if (js_thr) break; PUSH(a); Val b = js_tostr(key); if (js_thr) break; gt = js_cmpstr(a.u.r, b.u.r) > 0; js_vsp--; }
                }
                if (!gt) break;
                EL(oi)[j + 1] = EL(oi)[j]; j--;
            }
            EL(oi)[j + 1] = key; js_vsp--;
        }
        return thisv; }
    case NID_AP_reverse: { THISARR ju32 n = js_objs[thisv.u.r].ne; for (ju32 i = 0; i < n / 2; i++) { Val t = EL(thisv.u.r)[i]; EL(thisv.u.r)[i] = EL(thisv.u.r)[n - 1 - i]; EL(thisv.u.r)[n - 1 - i] = t; } return thisv; }
    case NID_AP_fill: {
        THISARR ju32 len = js_objs[thisv.u.r].ne;
        ju32 s = (ju32)js_relidx(NUMARG(1), len, 0, argc > 1 && ARG(1).t != T_UNDEF), e = (ju32)js_relidx(NUMARG(2), len, len, argc > 2 && ARG(2).t != T_UNDEF);
        for (ju32 i = s; i < e; i++) EL(thisv.u.r)[i] = ARG(0);
        return thisv; }
    case NID_AP_flat: { THISARR Val r = js_arrnew(); if (js_thr) return vundef(); PUSH(r); js_flat_into(r.u.r, thisv, argc && ARG(0).t != T_UNDEF ? NUMARG(0) : 1); return r; }
    case NID_AP_at: { THISARR double i = js_tointeger(NUMARG(0)); ju32 n = js_objs[thisv.u.r].ne; if (i < 0) i += n; if (i < 0 || i >= n) return vundef(); return EL(thisv.u.r)[(ju32)i]; }
    case NID_AP_keys: { THISARR Val r = js_arrnew(); if (js_thr) return vundef(); PUSH(r); for (ju32 i = 0; i < js_objs[thisv.u.r].ne && !js_thr; i++) js_eadd(r.u.r, vnum(i)); return r; }

    /* ---- String ---- */
    case NID_S_fromCharCode: {
        struct JSB sb; sb_init(&sb);
        for (ju32 i = 0; i < argc; i++) { char o[4]; ju32 l = p_utf8(o, (ju32)js_toint(js_tonum(js_vs[base + i]))); sb_add(&sb, o, l); }
        return sb_done(&sb); }
    case NID_SP_charAt: case NID_SP_charCodeAt: case NID_SP_at: case NID_SP_indexOf: case NID_SP_lastIndexOf: case NID_SP_slice: case NID_SP_substring: case NID_SP_substr:
    case NID_SP_upper: case NID_SP_lower: case NID_SP_trim: case NID_SP_trimStart: case NID_SP_trimEnd: case NID_SP_split: case NID_SP_replace: case NID_SP_replaceAll:
    case NID_SP_includes: case NID_SP_startsWith: case NID_SP_endsWith: case NID_SP_repeat: case NID_SP_padStart: case NID_SP_padEnd: case NID_SP_concat: case NID_SP_toString:
    case NID_SP_localeCompare: {
        Val ts = js_tostr(thisv); if (js_thr) return vundef(); PUSH(ts);
        ju32 tr = ts.u.r;
        ju32 len = SLEN(tr);
        switch (nid) {
        case NID_SP_toString: return ts;
        case NID_SP_charAt: { double i = js_tointeger(NUMARG(0)); if (i < 0 || i >= len) return vstr(S_empty); return js_str(SCH(tr) + (ju32)i, 1); }
        case NID_SP_charCodeAt: { double i = js_tointeger(NUMARG(0)); if (i < 0 || i >= len) return vnum(js_nan()); return vnum((ju8)SCH(tr)[(ju32)i]); }
        case NID_SP_at: { double i = js_tointeger(NUMARG(0)); if (i < 0) i += len; if (i < 0 || i >= len) return vundef(); return js_str(SCH(tr) + (ju32)i, 1); }
        case NID_SP_indexOf: case NID_SP_includes: {
            Val sub = js_tostr(ARG(0)); if (js_thr) return vundef(); PUSH(sub);
            ju32 from = (ju32)js_relidx(NUMARG(1), len, 0, argc > 1); if (argc > 1 && NUMARG(1) < 0) from = 0;
            int r = js_find(SCH(tr), len, SCH(sub.u.r), SLEN(sub.u.r), from);
            return nid == NID_SP_includes ? vbool(r >= 0) : vnum(r); }
        case NID_SP_lastIndexOf: {
            Val sub = js_tostr(ARG(0)); if (js_thr) return vundef(); ju32 sn = SLEN(sub.u.r);
            for (int i = (int)len - (int)sn; i >= 0; i--) if (js_eqn(SCH(tr) + i, SCH(sub.u.r), sn)) return vnum(i);
            return vnum(-1); }
        case NID_SP_slice: case NID_SP_substring: case NID_SP_substr: {
            double a = js_tointeger(NUMARG(0)), b;
            if (nid == NID_SP_slice) { ju32 s = (ju32)js_relidx(a, len, 0, 1), e = (ju32)js_relidx(NUMARG(1), len, len, argc > 1 && ARG(1).t != T_UNDEF); return e > s ? js_str(SCH(tr) + s, e - s) : vstr(S_empty); }
            if (nid == NID_SP_substring) {
                if (a != a || a < 0) a = 0;
                if (a > len) a = len;
                b = (argc > 1 && ARG(1).t != T_UNDEF) ? js_tointeger(NUMARG(1)) : len;
                if (b != b || b < 0) b = 0;
                if (b > len) b = len;
                if (a > b) { double t = a; a = b; b = t; } return js_str(SCH(tr) + (ju32)a, (ju32)(b - a)); }
            { ju32 s = (ju32)js_relidx(a, len, 0, 1); double l = (argc > 1 && ARG(1).t != T_UNDEF) ? js_tointeger(NUMARG(1)) : len; if (l < 0) l = 0; if (l > len - s) l = len - s; return js_str(SCH(tr) + s, (ju32)l); } }
        case NID_SP_upper: case NID_SP_lower: {
            Val r = js_str(SCH(tr), len); if (js_thr) return vundef(); char *c = SCH(r.u.r);
            for (ju32 i = 0; i < len; i++) { if (nid == NID_SP_upper && c[i] >= 'a' && c[i] <= 'z') c[i] -= 32; else if (nid == NID_SP_lower && c[i] >= 'A' && c[i] <= 'Z') c[i] += 32; }
            return r; }
        case NID_SP_trim: case NID_SP_trimStart: case NID_SP_trimEnd: {
            ju32 s = 0, e = len;
            if (nid != NID_SP_trimEnd) while (s < e && js_isws(SCH(tr)[s])) s++;
            if (nid != NID_SP_trimStart) while (e > s && js_isws(SCH(tr)[e - 1])) e--;
            return js_str(SCH(tr) + s, e - s); }
        case NID_SP_startsWith: case NID_SP_endsWith: {
            Val sub = js_tostr(ARG(0)); if (js_thr) return vundef(); ju32 sn = SLEN(sub.u.r);
            if (nid == NID_SP_startsWith) { ju32 p = (ju32)js_relidx(NUMARG(1), len, 0, argc > 1); return vbool(p + sn <= len && js_eqn(SCH(tr) + p, SCH(sub.u.r), sn)); }
            ju32 e = argc > 1 && ARG(1).t != T_UNDEF ? (ju32)js_relidx(NUMARG(1), len, len, 1) : len; return vbool(sn <= e && js_eqn(SCH(tr) + e - sn, SCH(sub.u.r), sn)); }
        case NID_SP_repeat: {
            double n = js_tointeger(NUMARG(0)); if (n < 0 || js_isinf(n) || n * len > 4e6) { js_throw_err("RangeError", "repeat: cuenta no válida"); return vundef(); }
            struct JSB sb; sb_init(&sb); for (ju32 i = 0; i < (ju32)n && !js_thr; i++) sb_add(&sb, SCH(tr), len);
            if (js_thr) { sb_free(&sb); return vundef(); } return sb_done(&sb); }
        case NID_SP_padStart: case NID_SP_padEnd: {
            double tl = js_tointeger(NUMARG(0)); Val pad = argc > 1 && ARG(1).t != T_UNDEF ? js_tostr(ARG(1)) : js_cstr(" "); if (js_thr) return vundef(); PUSH(pad);
            if (tl <= len || !SLEN(pad.u.r) || tl > 4e6) return ts;
            ju32 need = (ju32)tl - len; struct JSB sb; sb_init(&sb);
            if (nid == NID_SP_padEnd) sb_add(&sb, SCH(tr), len);
            for (ju32 i = 0; i < need; i++) sb_ch(&sb, SCH(pad.u.r)[i % SLEN(pad.u.r)]);
            if (nid == NID_SP_padStart) sb_add(&sb, SCH(tr), len);
            if (js_thr) { sb_free(&sb); return vundef(); } return sb_done(&sb); }
        case NID_SP_concat: { Val acc = ts; for (ju32 i = 0; i < argc && !js_thr; i++) { Val s = js_tostr(js_vs[base + i]); if (js_thr) break; PUSH(s); acc = js_concat(acc, s); PUSH(acc); } return acc; }
        case NID_SP_localeCompare: { Val o = js_tostr(ARG(0)); if (js_thr) return vundef(); return vnum(js_cmpstr(tr, o.u.r)); }
        case NID_SP_split: {
            Val r = js_arrnew(); if (js_thr) return vundef(); PUSH(r);
            Val sep = ARG(0); double lim = argc > 1 && ARG(1).t != T_UNDEF ? NUMARG(1) : 4294967295.0;
            if (sep.t == T_UNDEF) { js_eadd(r.u.r, ts); return r; }
            if (sep.t == T_OBJ) { js_throw_err("TypeError", "split con expresión regular no soportado"); return vundef(); }
            sep = js_tostr(sep); if (js_thr) return vundef(); PUSH(sep);
            ju32 sn = SLEN(sep.u.r), i = 0;
            if (!sn) { while (i < len && js_objs[r.u.r].ne < lim && !js_thr) { ju32 l = js_utf8len((ju8)SCH(tr)[i], len - i); Val c = js_str(SCH(tr) + i, l); if (js_thr) break; js_eadd(r.u.r, c); i += l; } return r; }
            for (;;) {
                if (js_objs[r.u.r].ne >= lim) break;
                int p = js_find(SCH(tr), len, SCH(sep.u.r), sn, i);
                Val c = js_str(SCH(tr) + i, (p < 0 ? len : (ju32)p) - i); if (js_thr) break; js_eadd(r.u.r, c);
                if (p < 0 || js_thr) break;
                i = (ju32)p + sn;
            }
            return r; }
        default: {          /* replace / replaceAll */
            Val pat = ARG(0), rep = ARG(1);
            if (pat.t == T_OBJ) { js_throw_err("TypeError", "replace con expresión regular no soportado"); return vundef(); }
            pat = js_tostr(pat); if (js_thr) return vundef(); PUSH(pat);
            int isf = js_isfn(rep);
            if (!isf) { rep = js_tostr(rep); if (js_thr) return vundef(); } PUSH(rep);
            struct JSB sb; sb_init(&sb); ju32 i = 0, pn = SLEN(pat.u.r); int all = nid == NID_SP_replaceAll;
            for (;;) {
                int p = js_find(SCH(tr), len, SCH(pat.u.r), pn, i);
                if (p < 0 || (i > len)) break;
                sb_add(&sb, SCH(tr) + i, (ju32)p - i);
                if (isf) {
                    Val m = js_str(SCH(pat.u.r), pn); if (js_thr) break; PUSH(m);
                    Val rr = js_call3(rep, vundef(), m, vnum(p), ts); if (js_thr) break; Val s = js_tostr(rr); if (js_thr) break;
                    sb_add(&sb, SCH(s.u.r), SLEN(s.u.r));
                } else {
                    const char *rs = SCH(rep.u.r); ju32 rn = SLEN(rep.u.r);
                    for (ju32 k = 0; k < rn; k++) { if (rs[k] == '$' && k + 1 < rn && rs[k + 1] == '&') { sb_add(&sb, SCH(pat.u.r), pn); k++; } else if (rs[k] == '$' && k + 1 < rn && rs[k + 1] == '$') { sb_ch(&sb, '$'); k++; } else sb_ch(&sb, rs[k]); }
                }
                i = (ju32)p + pn;
                if (!pn) { if (i < len) sb_ch(&sb, SCH(tr)[i]); i++; if (i > len) break; }
                if (!all) break;
            }
            if (js_thr) { sb_free(&sb); return vundef(); }
            if (i <= len) sb_add(&sb, SCH(tr) + i, len - i);
            return sb_done(&sb); }
        } }

    /* ---- Number / Boolean ---- */
    case NID_N_isInteger: { Val v = ARG(0); return vbool(v.t == T_NUM && v.u.n == v.u.n && !js_isinf(v.u.n) && js_floor(v.u.n) == v.u.n); }
    case NID_N_isSafe: { Val v = ARG(0); return vbool(v.t == T_NUM && v.u.n == v.u.n && !js_isinf(v.u.n) && js_floor(v.u.n) == v.u.n && v.u.n <= 9007199254740991.0 && v.u.n >= -9007199254740991.0); }
    case NID_N_isFinite: { Val v = ARG(0); return vbool(v.t == T_NUM && v.u.n == v.u.n && !js_isinf(v.u.n)); }
    case NID_N_isNaN: { Val v = ARG(0); return vbool(v.t == T_NUM && v.u.n != v.u.n); }
    case NID_NP_valueOf: return thisv;
    case NID_NP_toString: {
        double radix = argc && ARG(0).t != T_UNDEF ? NUMARG(0) : 10;
        if (thisv.t != T_NUM) return js_tostr(thisv);
        if (radix == 10 || thisv.u.n != thisv.u.n || js_isinf(thisv.u.n)) return js_tostr(thisv);
        if (radix < 2 || radix > 36) { js_throw_err("RangeError", "radix debe estar entre 2 y 36"); return vundef(); }
        static char b[1300]; ju32 n = js_numtoradix(thisv.u.n, (ju32)radix, b); return js_str(b, n); }
    case NID_NP_toFixed: {
        double d = js_tointeger(NUMARG(0)); if (d < 0 || d > 100) { js_throw_err("RangeError", "toFixed: dígitos no válidos"); return vundef(); }
        double x = thisv.t == T_NUM ? thisv.u.n : js_tonum(thisv);
        if (x != x || js_isinf(x) || x >= 1e21 || x <= -1e21) return js_tostr(vnum(x));
        int neg = x < 0; if (neg) x = -x;
        jld scaled = (jld)x * js_pow10((int)d); jld rf = (jld)js_floor((double)scaled);
        if (scaled >= 1e18L) rf = scaled; else { jld fr = scaled - rf; if (fr >= 0.5L) rf += 1; }
        char t[140]; int k = 0; jld lv = rf;
        while (lv >= 1 && k < 130) { jld q = (jld)js_floor((double)(lv / 10)); int dg = (int)(lv - q * 10 + 0.5L); if (dg >= 10) { dg -= 10; q += 1; } t[k++] = (char)('0' + dg); lv = q; }
        while (k < (int)d + 1) t[k++] = '0';
        char o[160]; int n = 0; if (neg && rf != 0) o[n++] = '-';
        for (int i = k - 1; i >= 0; i--) { o[n++] = t[i]; if (i == (int)d && d > 0) o[n++] = '.'; }
        return js_str(o, (ju32)n); }
    case NID_BP_toString: return js_tostr(thisv);

    /* ---- Math ---- */
    case NID_M_abs: { double d = NUMARG(0); return vnum(d < 0 ? -d : d); }
    case NID_M_floor: return vnum(js_floor(NUMARG(0)));
    case NID_M_ceil: return vnum(js_ceil(NUMARG(0)));
    case NID_M_trunc: return vnum(js_trunc(NUMARG(0)));
    case NID_M_round: { double d = NUMARG(0); if (d != d || js_isinf(d)) return vnum(d); double f = js_floor(d); return vnum(d - f >= 0.5 ? f + 1 : f); }
    case NID_M_sign: { double d = NUMARG(0); return vnum(d != d ? d : d > 0 ? 1 : d < 0 ? -1 : d); }
    case NID_M_sqrt: return vnum(js_sqrt(NUMARG(0)));
    case NID_M_cbrt: { double d = NUMARG(0); double a = d < 0 ? -d : d; double r = js_pow(a, 1.0 / 3.0); double rr = js_floor(r + 0.5); if (rr * rr * rr == a) r = rr; return vnum(d < 0 ? -r : r); }
    case NID_M_pow: return vnum(js_pow(NUMARG(0), NUMARG(1)));
    case NID_M_min: case NID_M_max: {
        double r = nid == NID_M_min ? js_inf() : -js_inf();
        for (ju32 i = 0; i < argc; i++) { double d = js_tonum(js_vs[base + i]); if (d != d) return vnum(d); if (nid == NID_M_min ? d < r : d > r) r = d; }
        return vnum(r); }
    case NID_M_random: { static ju32 st = 2463534242u; st ^= st << 13; st ^= st >> 17; st ^= st << 5; if (js_now) st ^= (ju32)js_now(); return vnum((double)st / 4294967296.0); }
    case NID_M_sin: return vnum((double)x_sin((jld)NUMARG(0)));
    case NID_M_cos: return vnum((double)x_cos((jld)NUMARG(0)));
    case NID_M_tan: { jld x = (jld)NUMARG(0); return vnum((double)(x_sin(x) / x_cos(x))); }
    case NID_M_atan: return vnum((double)x_atan2((jld)NUMARG(0), 1));
    case NID_M_atan2: return vnum((double)x_atan2((jld)NUMARG(0), (jld)NUMARG(1)));
    case NID_M_exp: return vnum(js_exp(NUMARG(0)));
    case NID_M_log: return vnum(js_ln(NUMARG(0)));
    case NID_M_log2: { double d = NUMARG(0); if (d < 0 || d != d) return vnum(js_nan()); if (d == 0) return vnum(-js_inf()); return vnum((double)x_log2((jld)d)); }
    case NID_M_log10: { double d = NUMARG(0); if (d < 0 || d != d) return vnum(js_nan()); if (d == 0) return vnum(-js_inf()); return vnum((double)(x_log2((jld)d) * 0.301029995663981195213738894724493027L)); }
    case NID_M_hypot: { jld s = 0; for (ju32 i = 0; i < argc; i++) { jld d = (jld)js_tonum(js_vs[base + i]); s += d * d; } return vnum((double)x_sqrt(s)); }
    case NID_M_imul: return vnum((double)(int)((ju32)js_toi32(NUMARG(0)) * (ju32)js_toi32(NUMARG(1))));

    /* ---- JSON / consola ---- */
    case NID_J_stringify: {
        Val v = ARG(0), sp = ARG(2); ju32 ind = 0;
        if (sp.t == T_NUM) { ind = sp.u.n > 10 ? 10 : sp.u.n < 0 ? 0 : (ju32)sp.u.n; } else if (sp.t == T_STR) ind = SLEN(sp.u.r) > 10 ? 10 : SLEN(sp.u.r);
        js_indch = (sp.t == T_STR && SLEN(sp.u.r)) ? SCH(sp.u.r)[0] : ' ';
        struct JSB sb; sb_init(&sb); int ok = 1;
        js_json_str(v, &sb, ind, 0, &ok);
        if (js_thr) { sb_free(&sb); return vundef(); }
        if (!ok) { sb_free(&sb); return vundef(); }
        return sb_done(&sb); }
    case NID_J_parse: {
        Val s = js_tostr(ARG(0)); if (js_thr) return vundef(); PUSH(s);
        struct JP p; p.s = SCH(s.u.r); p.n = SLEN(s.u.r); p.i = 0;
        Val r = js_json_val(&p, 0); if (js_thr) return vundef(); PUSH(r);
        js_jws(&p); if (p.i != p.n) return js_json_err();
        return r; }
    case NID_C_log: case NID_C_error: case NID_C_warn: case NID_C_info: js_log(&js_vs[base], argc); return vundef();
    }
    return vundef();
}

/* ======================= arranque y API ======================= */
static ju32 js_resolve(const char *t)
{
    if (!t[0]) return G_glob;
    ju32 n = js_len(t);
    if (n > 10 && js_eqn(t + n - 10, ".prototype", 10)) {
        char b[24]; js_cpy(b, t, n - 10); b[n - 10] = 0;
        ju32 c = js_resolve(b); Val p = js_getk(vobj(c), S_proto); return p.u.r;
    }
    struct Prop *p = js_pfind(&js_objs[G_glob], p_intern(t, n));
    return p ? p->v.u.r : G_glob;
}
static ju32 js_mkctor(const char *name, ju32 nid, ju32 proto)
{
    ju32 f = js_onew(OB_NATIVE, P_fn); js_objs[f].nid = nid;
    js_setown(G_glob, p_intern(name, js_len(name)), vobj(f));
    if (proto != JS_NONE) { js_setown(f, S_proto, vobj(proto)); js_setown(proto, S_ctor, vobj(f)); }
    return f;
}
static void js_init(void)
{
    js_inited = 0; js_thr = 0; js_exc = vundef(); js_ret = vundef(); js_vsp = 0; js_depth = 0; js_nnodes = 0; js_nnums = 0; js_natoms = 0; js_shortc = 0; js_isnew = 0; js_hint = 0;
    js_lab = JS_NONE; js_curlabel = JS_NONE;
    HB(8)->size = JS_HEAP_SZ - 8; HB(8)->fl = 0;
    for (ju32 i = 0; i < JS_MAX_OBJ; i++) js_objs[i].used = 0;
    S_length = p_intern("length", 6); S_proto = p_intern("prototype", 9); S_ctor = p_intern("constructor", 11); S_message = p_intern("message", 7);
    S_name = p_intern("name", 4); S_this = p_intern("this", 4); S_toString = p_intern("toString", 8); S_valueOf = p_intern("valueOf", 7);
    S_empty = p_intern("", 0); S_undefined = p_intern("undefined", 9); S_null = p_intern("null", 4); S_true = p_intern("true", 4); S_false = p_intern("false", 5);
    S_object = p_intern("object", 6); S_function = p_intern("function", 8); S_number = p_intern("number", 6); S_string = p_intern("string", 6);
    S_boolean = p_intern("boolean", 7); S_args = p_intern("arguments", 9); S_value = p_intern("value", 5);
    G_glob = js_onew(OB_PLAIN, JS_NONE);
    P_obj = js_onew(OB_PLAIN, JS_NONE); P_fn = js_onew(OB_PLAIN, P_obj); P_arr = js_onew(OB_PLAIN, P_obj); P_str = js_onew(OB_PLAIN, P_obj);
    P_num = js_onew(OB_PLAIN, P_obj); P_bool = js_onew(OB_PLAIN, P_obj); P_err = js_onew(OB_PLAIN, P_obj);
    js_inited = 1; js_nogc = 1;
    ju32 P_date = js_onew(OB_PLAIN, P_obj);
    js_mkctor("Object", NID_Object, P_obj); js_mkctor("Array", NID_Array, P_arr); js_mkctor("String", NID_String, P_str);
    js_mkctor("Number", NID_Number, P_num); js_mkctor("Boolean", NID_Boolean, P_bool); js_mkctor("Date", NID_Date, P_date);
    js_mkctor("Error", NID_Error, P_err); js_mkctor("Function", NID_Function, P_fn);
    static const struct { const char *n; ju32 id; } ets[] = { { "TypeError", NID_TypeError }, { "RangeError", NID_RangeError }, { "ReferenceError", NID_ReferenceError }, { "SyntaxError", NID_SyntaxError } };
    for (int i = 0; i < 4; i++) { ju32 p = js_onew(OB_PLAIN, P_err); js_mkctor(ets[i].n, ets[i].id, p); js_setown(p, S_name, js_cstr(ets[i].n)); }
    js_setown(P_err, S_name, js_cstr("Error")); js_setown(P_err, S_message, vstr(S_empty));
    js_setown(G_glob, p_intern("Math", 4), js_onewv(OB_PLAIN, P_obj));
    js_setown(G_glob, p_intern("JSON", 4), js_onewv(OB_PLAIN, P_obj));
    js_setown(G_glob, p_intern("console", 7), js_onewv(OB_PLAIN, P_obj));
    static const struct { const char *t, *n; ju32 id; } nats[] = {
#define X(id, t, n) { t, n, NID_##id },
NATIVES(X)
#undef X
    };
    for (ju32 pass = 0; pass < 2; pass++)
        for (ju32 i = 0; i < sizeof nats / sizeof nats[0]; i++) {
            if (!nats[i].t[0]) continue;               /* los constructores ya existen */
            ju32 tgt = js_resolve(nats[i].t);
            ju32 f = js_onew(OB_NATIVE, P_fn); js_objs[f].nid = nats[i].id;
            js_setown(tgt, p_intern(nats[i].n, js_len(nats[i].n)), vobj(f));
            (void)pass;
        }
    for (ju32 i = 0; i < sizeof nats / sizeof nats[0]; i++)      /* las funciones globales (parseInt...) */
        if (!nats[i].t[0] && nats[i].id < NID_Object) { ju32 f = js_onew(OB_NATIVE, P_fn); js_objs[f].nid = nats[i].id; js_setown(G_glob, p_intern(nats[i].n, js_len(nats[i].n)), vobj(f)); }
    ju32 M = js_resolve("Math");
    js_setown(M, p_intern("PI", 2), vnum(3.14159265358979323846)); js_setown(M, p_intern("E", 1), vnum(2.71828182845904523536));
    js_setown(M, p_intern("LN2", 3), vnum(0.693147180559945309417)); js_setown(M, p_intern("LN10", 4), vnum(2.30258509299404568402));
    js_setown(M, p_intern("SQRT2", 5), vnum(1.41421356237309504880)); js_setown(M, p_intern("LOG2E", 5), vnum(1.44269504088896340736)); js_setown(M, p_intern("LOG10E", 6), vnum(0.434294481903251827651));
    ju32 Nn = js_resolve("Number");
    js_setown(Nn, p_intern("MAX_SAFE_INTEGER", 16), vnum(9007199254740991.0)); js_setown(Nn, p_intern("MIN_SAFE_INTEGER", 16), vnum(-9007199254740991.0));
    js_setown(Nn, p_intern("EPSILON", 7), vnum(2.220446049250313e-16)); js_setown(Nn, p_intern("MAX_VALUE", 9), vnum(1.7976931348623157e308)); js_setown(Nn, p_intern("MIN_VALUE", 9), vnum(5e-324));
    js_setown(Nn, p_intern("POSITIVE_INFINITY", 17), vnum(js_inf())); js_setown(Nn, p_intern("NEGATIVE_INFINITY", 17), vnum(-js_inf())); js_setown(Nn, p_intern("NaN", 3), vnum(js_nan()));
    js_setown(Nn, p_intern("parseFloat", 10), js_getk(vobj(G_glob), p_intern("parseFloat", 10))); js_setown(Nn, p_intern("parseInt", 8), js_getk(vobj(G_glob), p_intern("parseInt", 8)));
    js_setown(G_glob, p_intern("NaN", 3), vnum(js_nan())); js_setown(G_glob, p_intern("Infinity", 8), vnum(js_inf()));
    js_setown(G_glob, p_intern("globalThis", 10), vobj(G_glob)); js_setown(G_glob, S_this, vobj(G_glob));
    js_nnodes = 0; js_nnums = 0; js_nogc = 0;
}

static void js_report(const char *prefix, Val v)
{
    struct JSB sb; sb_init(&sb); sb_c(&sb, prefix);
    js_inspect(v, &sb, 0, 1);
    if (!js_thr) { sb_ch(&sb, '\n'); if (js_out) js_out((const char *)(js_heap + sb.blk + 8), sb.len); }
    sb_free(&sb);
}

/* Ejecuta un programa. Devuelve 0 si fue bien, 1 si hubo error de sintaxis, 2 si hubo excepción sin capturar. */
static int js_run(const char *src, ju32 len)
{
    int err; ju32 sp0 = js_vsp;
    ju32 prog = js_parse(src, len, &err);
    if (err) {
        char b[160]; ju32 n = 0; const char *a = "SyntaxError: "; js_cpy(b, a, 13); n = 13; ju32 l = js_len(js_perrmsg); js_cpy(b + n, js_perrmsg, l); n += l;
        js_cpy(b + n, " (línea ", 9); n += 8; n += js_num2s(js_perrline, b + n); b[n++] = ')'; b[n++] = '\n';
        if (js_out) js_out(b, n);
        return 1;
    }
    js_thr = 0; js_depth = 0;
    js_hoist(prog, G_glob);
    for (ju32 s = prog; s != JS_NONE && !js_thr; s = js_nodes[s].next) exec(s, G_glob);
    js_vsp = sp0;
    if (js_thr) {
        Val ex = js_exc; js_thr = 0; PUSH(ex);
        js_report("Uncaught ", ex); js_thr = 0; js_vsp = sp0;
        return 2;
    }
    return 0;
}
#endif
