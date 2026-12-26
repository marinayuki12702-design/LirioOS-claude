/* JavaScript del navegador: <script>, un DOM mínimo (getElementById, textContent, innerHTML, value, onclick...),
 * eventos y temporizadores. El DOM es el propio HTML de la página (resp): una edición cambia el texto y se recompone. */

static int dom_dirty, ev_prevented, js_in_script;
static char nav_pending[200];
static u32 write_pos;
#define MAX_TIMERS 16
struct timer { int id, active; u32 due, every; };
static struct timer timers[MAX_TIMERS];
static int timer_seq;
static char jsbuf[40000];
static char dombuf[8200];
static ju32 O_doc, O_loc, P_elem, P_event, S_elid;
enum { X_alert = 1000, X_setTimeout, X_setInterval, X_clearTimeout, X_getById, X_query, X_queryAll, X_write, X_addEvt, X_confirm, X_prompt, X_click,
       X_noop, X_setAttr, X_getAttr, X_prevent, X_assign, X_reload };

static void jsout(const char *s, ju32 n)
{
    char b[84]; ju32 o = 0;
    const char *pre = "JS: ";
    while (pre[o]) { b[o] = pre[o]; o++; }
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) n--;
    for (ju32 i = 0; i < n && o < 80; i++) b[o++] = s[i] == '\n' ? ' ' : s[i];
    b[o] = 0;
    set_status(b);
}
static double nowms(void) { return (double)ticks() * 10.0; }

/* ---- el HTML como DOM ---- */
struct elrec { u32 ts, os, is, ie, te; char tag[12]; };
static int is_void_tag(const char *n) { return seq(n, "input") || seq(n, "br") || seq(n, "img") || seq(n, "hr") || seq(n, "meta") || seq(n, "link"); }
/* etiqueta en s[p] == '<': devuelve la posición del '>' (o 0 si no cierra) */
static u32 tag_at(const u8 *s, u32 n, u32 p, char *name, int *closing)
{
    u32 j = p + 1; char q = 0;
    while (j < n && (q || s[j] != '>')) { if (q) { if (s[j] == q) q = 0; } else if (s[j] == '"' || s[j] == '\'') q = (char)s[j]; j++; }
    if (j >= n) return 0;
    u32 c = p + 1; int k = 0;
    *closing = 0;
    if (c < j && s[c] == '/') { *closing = 1; c++; }
    while (c < j && k < 11 && !is_space(s[c]) && s[c] != '/') name[k++] = (char)lower(s[c++]);
    name[k] = 0;
    return j;
}
static u32 skip_raw(const u8 *s, u32 n, u32 i, const char *endtag)
{
    while (i < n) { if (s[i] == '<' && starts((const char *)s + i, endtag)) break; i++; }
    return i;
}
static int find_el(const char *id, struct elrec *r)
{
    const u8 *s = resp + html_off; u32 n = html_len, i = 0;
    int body = seq(id, "__body");
    while (i < n) {
        if (s[i] != '<') { i++; continue; }
        if (i + 3 < n && s[i + 1] == '!' && s[i + 2] == '-' && s[i + 3] == '-') { i += 4; while (i + 2 < n && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++; i += 3; continue; }
        char name[12]; int closing;
        u32 j = tag_at(s, n, i, name, &closing);
        if (!j) return 0;
        if (closing || !name[0]) { i = j + 1; continue; }
        if (seq(name, "script") || seq(name, "style")) { i = skip_raw(s, n, j + 1, name[1] == 'c' ? "</script" : "</style"); continue; }
        char ib[24];
        int match = body ? seq(name, "body") : (attr((const char *)s + i + 1, (int)(j - i - 1), "id", ib, sizeof ib) && seq(ib, id));
        if (match) {
            r->ts = i; r->os = j + 1; scopy(r->tag, name, 12);
            if (is_void_tag(name) || s[j - 1] == '/') { r->is = r->ie = r->te = j + 1; return 1; }
            int depth = 1; u32 p = j + 1;
            while (p < n) {
                if (s[p] != '<') { p++; continue; }
                char n2[12]; int c2;
                u32 e = tag_at(s, n, p, n2, &c2);
                if (!e) break;
                if (seq(n2, "script") || seq(n2, "style")) { if (!c2) { p = skip_raw(s, n, e + 1, n2[1] == 'c' ? "</script" : "</style"); continue; } }
                if (seq(n2, name)) {
                    if (c2) { if (--depth == 0) { r->is = r->os; r->ie = p; r->te = e + 1; return 1; } }
                    else if (s[e - 1] != '/') depth++;
                }
                p = e + 1;
            }
            r->is = r->os; r->ie = r->te = n;
            return 1;
        }
        i = j + 1;
    }
    return 0;
}
static int dom_replace(u32 is, u32 ie, const char *txt, u32 n)
{
    if (html_off + html_len - (ie - is) + n > RESP_SZ) { set_status("JS: la página es demasiado grande para editarla"); return 0; }
    u8 *h = resp + html_off;
    js_mv(h + is + n, h + ie, html_len - ie);
    js_cpy(h + is, txt, n);
    html_len = html_len - (ie - is) + n;
    resp[html_off + html_len] = 0;
    dom_dirty = 1;
    return 1;
}
static int html_text(const u8 *s, u32 n, char *out, int max)       /* quita etiquetas y entidades básicas */
{
    int o = 0, intag = 0;
    for (u32 i = 0; i < n && o + 1 < max; i++) {
        if (intag) { if (s[i] == '>') intag = 0; continue; }
        if (s[i] == '<') { intag = 1; if (i + 7 < n && starts((const char *)s + i, "<script")) { i = skip_raw(s, n, i, "</script"); } continue; }
        if (s[i] == '&') {
            static const struct { const char *e; char c; } ents[] = { { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&nbsp;", ' ' }, { "&#39;", '\'' }, { 0, 0 } };
            int hit = 0;
            for (int k = 0; ents[k].e; k++) { u32 l = largo(ents[k].e); if (i + l <= n && starts((const char *)s + i, ents[k].e)) { out[o++] = ents[k].c; i += l - 1; hit = 1; break; } }
            if (hit) continue;
        }
        out[o++] = (char)s[i];
    }
    out[o] = 0;
    return o;
}
static int escape_html(const char *s, ju32 n, char *out, int max)
{
    int o = 0;
    for (ju32 i = 0; i < n; i++) {
        const char *r = s[i] == '&' ? "&amp;" : s[i] == '<' ? "&lt;" : s[i] == '>' ? "&gt;" : 0;
        if (r) { for (; *r; r++) { if (o + 1 >= max) return o; out[o++] = *r; } }
        else { if (o + 1 >= max) return o; out[o++] = s[i]; }
    }
    out[o] = 0;
    return o;
}
static int field_by_id(const char *id) { for (int i = 0; i < nfields; i++) if (fields[i].id[0] && seq(fields[i].id, id)) return i; return -1; }

/* ---- utilidades JS ---- */
static int keyis(Val k, const char *s) { return k.t == T_STR && SLEN(k.u.r) == largo(s) && js_eqn(SCH(k.u.r), s, SLEN(k.u.r)); }
static ju32 atomc(const char *s) { return p_intern(s, js_len(s)); }
static Val glob_get(const char *name) { return js_getk(vobj(G_glob), atomc(name)); }
static Val mk_el(const char *id)
{
    Val o = js_onewv(OB_PLAIN, P_elem); if (js_thr) return vundef();
    PUSH(o);
    js_objs[o.u.r].pad = 1;
    Val s = js_cstr(id); if (js_thr) { js_vsp--; return vundef(); }
    PUSH(s);
    js_setown(o.u.r, S_elid, s);
    js_vsp -= 2;
    return o;
}
static int el_id(Val o, char *out, int max)
{
    if (o.t != T_OBJ) return 0;
    struct Prop *p = js_pfind(&js_objs[o.u.r], S_elid);
    if (!p || p->v.t != T_STR) return 0;
    scopy(out, SCH(p->v.u.r), (u32)max);
    return 1;
}
static int tostr_buf(Val v, char *out, int max)
{
    Val s = js_tostr(v); if (js_thr) { out[0] = 0; return 0; }
    u32 n = SLEN(s.u.r); if ((int)n >= max) n = (u32)max - 1;
    js_cpy(out, SCH(s.u.r), n); out[n] = 0; return (int)n;
}

static int js_after(void);
static void report_err(void) { if (js_thr) { Val ex = js_exc; js_thr = 0; js_push(ex); js_report("Uncaught ", ex); js_thr = 0; js_vsp--; } }
static Val call_safe(Val fn, Val thisv, Val arg, int nargs)
{
    ju32 sp = js_vsp;
    js_push(fn); js_push(thisv); ju32 base = js_vsp; if (nargs) js_push(arg);
    js_depth = 0;
    Val r = js_call(fn, thisv, base, (ju32)nargs);
    js_vsp = sp;
    if (js_thr) { report_err(); return vundef(); }
    return r;
}
static Val mk_event(const char *type, Val target)
{
    Val e = js_onewv(OB_PLAIN, P_event); if (js_thr) return vundef();
    js_push(e);
    Val t = js_cstr(type); js_push(t);
    js_setc(e.u.r, "type", t); js_setc(e.u.r, "target", target);
    js_vsp -= 2;
    return e;
}
/* __L[clave] = lista de funciones */
static void listener_add(const char *key, Val fn)
{
    Val L = glob_get("__L"); if (L.t != T_OBJ) return;
    js_push(L); js_push(fn);
    Val k = js_cstr(key); js_push(k);
    Val arr = js_get(L, k);
    if (!js_isarr(arr)) { arr = js_arrnew(); if (js_thr) { js_vsp -= 3; return; } js_push(arr); js_set(L, k, arr); js_vsp--; }
    js_eadd(arr.u.r, fn);
    js_vsp -= 3;
}
static int listener_count(const char *key)
{
    Val L = glob_get("__L"); if (L.t != T_OBJ) return 0;
    struct Prop *p = 0; ju32 ka = atomc(key);
    p = js_pfind(&js_objs[L.u.r], ka);
    return p && js_isarr(p->v) ? (int)js_objs[p->v.u.r].ne : 0;
}
static int fire_key(const char *key, const char *type, Val target)
{
    int n = listener_count(key);
    ju32 sp = js_vsp;
    js_push(target);
    for (int i = 0; i < n; i++) {
        Val L = glob_get("__L"); Val arr = js_getk(L, atomc(key));
        if (!js_isarr(arr) || (ju32)i >= js_objs[arr.u.r].ne) break;
        Val fn = EL(arr.u.r)[i];
        js_push(fn);
        Val ev = mk_event(type, target); if (js_thr) { report_err(); break; }
        js_push(ev);
        Val r = call_safe(fn, target, ev, 1);
        if (r.t == T_BOOL && !r.u.r) ev_prevented = 1;
        js_vsp = sp + 1;
    }
    js_vsp = sp;
    return n;
}
static int js_listens(const char *id) { char k[40]; scopy(k, id, 30); u32 l = largo(k); scopy(k + l, ":click", 8); return listener_count(k); }

/* ---- objetos del anfitrión ---- */
static int hostget(ju32 oi, Val key, Val *out)
{
    char id[24];
    if (oi == O_doc) {
        if (keyis(key, "title")) { *out = js_cstr(title); return 1; }
        if (keyis(key, "body")) { *out = mk_el("__body"); return 1; }
        if (keyis(key, "location")) { *out = vobj(O_loc); return 1; }
        if (keyis(key, "cookie")) { *out = js_cstr(""); return 1; }
        return 0;
    }
    if (oi == O_loc) {
        if (keyis(key, "href")) { char b[260]; u32 o = 0; if (!starts(url, "http")) { scopy(b, "http://", 8); o = 7; } scopy(b + o, url, 200); *out = js_cstr(b); return 1; }
        if (keyis(key, "hostname") || keyis(key, "host")) { char h[48]; char fu[260]; scopy(fu, "http://", 8); scopy(fu + (starts(url, "http") ? 0 : 7), url, 200); url_host(fu, h, sizeof h); *out = js_cstr(h); return 1; }
        if (keyis(key, "pathname")) { const char *p = url; if (starts(p, "http://")) p += 7; else if (starts(p, "https://")) p += 8; while (*p && *p != '/') p++; char b[200]; scopy(b, *p ? p : "/", 200); for (int i = 0; b[i]; i++) if (b[i] == '?' || b[i] == '#') b[i] = 0; *out = js_cstr(b); return 1; }
        return 0;
    }
    if (!el_id(vobj(oi), id, sizeof id)) return 0;
    struct elrec r;
    if (keyis(key, "id")) { *out = js_cstr(seq(id, "__body") ? "" : id); return 1; }
    if (keyis(key, "style")) {
        struct Prop *p = js_pfind(&js_objs[oi], atomc("style"));
        if (p) { *out = p->v; return 1; }
        Val st = js_onewv(OB_PLAIN, P_obj); if (js_thr) return 1;
        js_push(st); js_setc(oi, "style", st); js_vsp--; *out = st; return 1;
    }
    if (keyis(key, "value")) { int fi = field_by_id(id); *out = js_cstr(fi >= 0 ? fields[fi].value : ""); return 1; }
    if (keyis(key, "tagName") || keyis(key, "nodeName")) { if (!find_el(id, &r)) { *out = vnull(); return 1; } char b[12]; scopy(b, r.tag, 12); for (int i = 0; b[i]; i++) if (b[i] >= 'a' && b[i] <= 'z') b[i] -= 32; *out = js_cstr(b); return 1; }
    if (keyis(key, "textContent") || keyis(key, "innerText")) {
        if (!find_el(id, &r)) { *out = vnull(); return 1; }
        html_text(resp + html_off + r.is, r.ie - r.is, dombuf, sizeof dombuf);
        *out = js_cstr(dombuf); return 1;
    }
    if (keyis(key, "innerHTML")) {
        if (!find_el(id, &r)) { *out = vnull(); return 1; }
        u32 n = r.ie - r.is; if (n > sizeof dombuf - 1) n = sizeof dombuf - 1;
        *out = js_str((const char *)resp + html_off + r.is, n); return 1;
    }
    return 0;
}
static int hostset(ju32 oi, Val key, Val v)
{
    char id[24];
    if (oi == O_doc) { if (keyis(key, "title")) { tostr_buf(v, title, sizeof title); return 1; } return 0; }
    if (oi == O_loc) { if (keyis(key, "href")) { char t[200], d[200]; tostr_buf(v, t, sizeof t); resolve(t, d); if (d[0]) scopy(nav_pending, d, sizeof nav_pending); return 1; } return 0; }
    if (!el_id(vobj(oi), id, sizeof id)) return 0;
    struct elrec r;
    if (keyis(key, "value")) { int fi = field_by_id(id); if (fi >= 0) { tostr_buf(v, fields[fi].value, sizeof fields[fi].value); dom_dirty = 1; } return 1; }
    if (keyis(key, "textContent") || keyis(key, "innerText") || keyis(key, "innerHTML")) {
        if (!find_el(id, &r)) return 1;
        Val s = js_tostr(v); if (js_thr) return 1;
        js_push(s);
        if (keyis(key, "innerHTML")) dom_replace(r.is, r.ie, SCH(s.u.r), SLEN(s.u.r));
        else { int n = escape_html(SCH(s.u.r), SLEN(s.u.r), dombuf, sizeof dombuf); dom_replace(r.is, r.ie, dombuf, (u32)n); }
        js_vsp--;
        return 1;
    }
    if (keyis(key, "onclick")) {
        char k[40]; scopy(k, id, 30); scopy(k + largo(k), ":click", 8);
        Val L = glob_get("__L"); if (L.t == T_OBJ) { Val e = js_arrnew(); if (js_thr) return 1; js_push(e); Val kk = js_cstr(k); js_push(kk); js_set(L, kk, e); js_vsp -= 2; }
        if (js_isfn(v)) listener_add(k, v);
        dom_dirty = 1;                                   /* para que la página marque el elemento como pulsable */
        return 1;
    }
    return 0;
}

/* ---- alert / confirm ---- */
static int modal(const char *msg, int ask)
{
    struct evento e;
    for (;;) {
        dibujar();
        int x = 70, y = 130, w = 500, h = 140;
        ventana_rect(v, x - 2, y - 2, w + 4, h + 4, C_H1);
        ventana_rect(v, x, y, w, h, 0xFFFFFF);
        char ln[60]; int len = (int)largo(msg), p = 0, row = 0;
        while (p < len && row < 5) {
            int k = 0;
            while (p < len && k < 56 && msg[p] != '\n') ln[k++] = msg[p++];
            if (p < len && msg[p] == '\n') p++;
            ln[k] = 0;
            ventana_texto(v, x + 14, y + 14 + row * 16, ln, C_TEXT, 1);
            row++;
        }
        ventana_texto(v, x + 14, y + h - 24, ask ? "Enter = Aceptar     Esc = Cancelar" : "Pulsa Enter o haz clic para continuar", C_EMPH, 1);
        ventana_mostrar(v);
        if (ventana_evento(v, &e, 1) < 0) salir(0);
        if (e.tipo == 1 && e.a == '\n') return 1;
        if (e.tipo == 1 && e.a == 27) return 0;
        if (e.tipo == 2 && e.c) { while (ventana_evento(v, &e, 0) == 1) { } return 1; }
    }
}

/* ---- funciones nativas del navegador ---- */
static Val jsx(ju32 nid, Val thisv, ju32 base, ju32 argc)
{
    char b1[160], id[24];
    switch (nid) {
    case X_alert: { tostr_buf(ARG(0), b1, sizeof b1); modal(b1, 0); return vundef(); }
    case X_confirm: { tostr_buf(ARG(0), b1, sizeof b1); return vbool(modal(b1, 1)); }
    case X_prompt: return vnull();
    case X_setTimeout: case X_setInterval: {
        if (!js_isfn(ARG(0))) return vundef();
        double ms = argc > 1 ? js_tonum(ARG(1)) : 0; if (ms != ms || ms < 0) ms = 0;
        u32 t = (u32)(ms / 10.0); if (t < 2) t = 2;
        int slot = -1; for (int i = 0; i < MAX_TIMERS; i++) if (!timers[i].active) { slot = i; break; }
        if (slot < 0) { js_throw_err("RangeError", "demasiados temporizadores"); return vundef(); }
        int tid = ++timer_seq;
        Val T = glob_get("__t"); if (T.t == T_OBJ) js_set(T, vnum(tid), ARG(0));
        timers[slot].id = tid; timers[slot].active = 1; timers[slot].due = ticks() + t; timers[slot].every = nid == X_setInterval ? t : 0;
        return vnum(tid); }
    case X_clearTimeout: {
        int tid = (int)js_tonum(ARG(0));
        for (int i = 0; i < MAX_TIMERS; i++) if (timers[i].active && timers[i].id == tid) timers[i].active = 0;
        return vundef(); }
    case X_getById: {
        tostr_buf(ARG(0), id, sizeof id); struct elrec r;
        if (!id[0] || !find_el(id, &r)) return vnull();
        return mk_el(id); }
    case X_query: case X_queryAll: {
        tostr_buf(ARG(0), b1, sizeof b1); struct elrec r;
        Val res = vnull();
        if (b1[0] == '#' && find_el(b1 + 1, &r)) res = mk_el(b1 + 1);
        else if (b1[0] != '#' && b1[0] != '.' && b1[0]) { if (seq(b1, "body") && find_el("__body", &r)) res = mk_el("__body"); }
        if (nid == X_query) return res;
        Val a = js_arrnew(); if (js_thr) return vundef(); js_push(a); js_push(res);
        if (res.t == T_OBJ) js_eadd(a.u.r, res);
        return a; }
    case X_write: {
        Val s = js_tostr(ARG(0)); if (js_thr) return vundef(); js_push(s);
        u32 at = js_in_script ? write_pos : html_len;
        if (dom_replace(at, at, SCH(s.u.r), SLEN(s.u.r))) write_pos = at + SLEN(s.u.r);
        return vundef(); }
    case X_addEvt: {
        tostr_buf(ARG(0), b1, sizeof b1); b1[30] = 0;
        char key[64];
        if (el_id(thisv, id, sizeof id)) { scopy(key, id, 30); }
        else if (thisv.t == T_OBJ && thisv.u.r == O_doc) scopy(key, "#doc", 8);
        else scopy(key, "#win", 8);
        u32 l = largo(key); key[l] = ':'; scopy(key + l + 1, b1, 30);
        if (js_isfn(ARG(1))) listener_add(key, ARG(1));
        dom_dirty = 1;
        return vundef(); }
    case X_click: if (el_id(thisv, id, sizeof id)) { char k[40]; scopy(k, id, 30); scopy(k + largo(k), ":click", 8); fire_key(k, "click", thisv); } return vundef();
    case X_noop: return vundef();
    case X_setAttr: {
        if (!el_id(thisv, id, sizeof id)) return vundef();
        tostr_buf(ARG(0), b1, sizeof b1);
        if (seq(b1, "value")) { int fi = field_by_id(id); if (fi >= 0) { tostr_buf(ARG(1), fields[fi].value, sizeof fields[fi].value); dom_dirty = 1; } }
        return vundef(); }
    case X_getAttr: {
        struct elrec r; char val[200];
        if (!el_id(thisv, id, sizeof id) || !find_el(id, &r)) return vnull();
        tostr_buf(ARG(0), b1, sizeof b1);
        if (attr((const char *)resp + html_off + r.ts + 1, (int)(r.os - r.ts - 2), b1, val, sizeof val)) return js_cstr(val);
        return vnull(); }
    case X_prevent: ev_prevented = 1; return vundef();
    case X_assign: { tostr_buf(ARG(0), b1, sizeof b1); char d[200]; resolve(b1, d); if (d[0]) scopy(nav_pending, d, sizeof nav_pending); return vundef(); }
    case X_reload: scopy(nav_pending, url, sizeof nav_pending); return vundef();
    }
    return vundef();
}

static void mkx(ju32 obj, const char *name, ju32 nid)
{
    ju32 f = js_onew(OB_NATIVE, P_fn); if (f == JS_NONE) return;
    js_objs[f].nid = nid;
    js_setown(obj, atomc(name), vobj(f));
}
static const char js_prelude[] =
    "var __hc=[],__L={},__t={};"
    "var window=globalThis,self=globalThis,top=globalThis,parent=globalThis;"
    "var localStorage={_d:{},getItem:function(k){return k in this._d?this._d[k]:null},setItem:function(k,v){this._d[k]=String(v)},"
    "removeItem:function(k){delete this._d[k]},clear:function(){this._d={}}};var sessionStorage=localStorage;"
    "var navigator={userAgent:'LirioOS Navegador',language:'es',platform:'LirioOS'};";

static void host_setup(void)
{
    js_out = jsout; js_ext = jsx; js_now = nowms; js_hostget = hostget; js_hostset = hostset;
    S_elid = atomc("__id");
    Val d = js_onewv(OB_PLAIN, P_obj); O_doc = d.u.r; js_objs[O_doc].pad = 1; js_setown(G_glob, atomc("document"), d);
    Val l = js_onewv(OB_PLAIN, P_obj); O_loc = l.u.r; js_objs[O_loc].pad = 1; js_setown(G_glob, atomc("location"), l);
    Val pe = js_onewv(OB_PLAIN, P_obj); P_elem = pe.u.r; js_setown(G_glob, atomc("__Element"), pe);
    Val pv = js_onewv(OB_PLAIN, P_obj); P_event = pv.u.r; js_setown(G_glob, atomc("__Event"), pv);
    mkx(G_glob, "alert", X_alert); mkx(G_glob, "confirm", X_confirm); mkx(G_glob, "prompt", X_prompt);
    mkx(G_glob, "setTimeout", X_setTimeout); mkx(G_glob, "setInterval", X_setInterval);
    mkx(G_glob, "clearTimeout", X_clearTimeout); mkx(G_glob, "clearInterval", X_clearTimeout);
    mkx(G_glob, "addEventListener", X_addEvt); mkx(G_glob, "removeEventListener", X_noop);
    mkx(O_doc, "getElementById", X_getById); mkx(O_doc, "querySelector", X_query); mkx(O_doc, "querySelectorAll", X_queryAll);
    mkx(O_doc, "write", X_write); mkx(O_doc, "writeln", X_write); mkx(O_doc, "addEventListener", X_addEvt); mkx(O_doc, "removeEventListener", X_noop);
    mkx(O_loc, "assign", X_assign); mkx(O_loc, "replace", X_assign); mkx(O_loc, "reload", X_reload);
    mkx(P_elem, "addEventListener", X_addEvt); mkx(P_elem, "removeEventListener", X_noop); mkx(P_elem, "click", X_click);
    mkx(P_elem, "focus", X_noop); mkx(P_elem, "blur", X_noop); mkx(P_elem, "setAttribute", X_setAttr); mkx(P_elem, "getAttribute", X_getAttr);
    mkx(P_event, "preventDefault", X_prevent); mkx(P_event, "stopPropagation", X_noop);
    js_run(js_prelude, sizeof js_prelude - 1);
}

/* ---- ejecución de la página ---- */
static void run_script_text(const char *s, u32 n)
{
    js_in_script = 1;
    int r = js_run(s, n);
    js_in_script = 0;
    (void)r;
}
static void run_scripts(void)
{
    u32 pos = 0; int ran = 0;
    for (;;) {
        const u8 *s = resp + html_off; u32 n = html_len;
        u32 i = pos; int found = 0; char name[12]; int closing = 0; u32 j = 0;
        while (i < n) {
            if (s[i] != '<') { i++; continue; }
            if (i + 3 < n && s[i + 1] == '!' && s[i + 2] == '-' && s[i + 3] == '-') { i += 4; while (i + 2 < n && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++; i += 3; continue; }
            j = tag_at(s, n, i, name, &closing);
            if (!j) { i = n; break; }
            if (!closing && seq(name, "style")) { i = skip_raw(s, n, j + 1, "</style"); continue; }
            if (!closing && seq(name, "script")) { found = 1; break; }
            i = j + 1;
        }
        if (!found) break;
        u32 bs = j + 1, be = skip_raw(s, n, bs, "</script"), te = be;
        while (te < n && s[te] != '>') te++;
        te++; if (te > n) te = n;
        char sv[200], ty[40];
        const char *tp = (const char *)s + i + 1; int tn = (int)(j - i - 1);
        int run = 1;
        if (attr(tp, tn, "type", ty, sizeof ty)) { run = 0; for (int k = 0; ty[k]; k++) if (starts(ty + k, "javascript")) run = 1; }
        write_pos = te;
        if (run && attr(tp, tn, "src", sv, sizeof sv)) {
            char dest[200], fu[260]; u32 info[2] = { 0, 0 };
            resolve(sv, dest);
            u32 q = 0;
            if (dest[0]) {
                if (!starts(dest, "https://") && !starts(dest, "http://")) { scopy(fu, "http://", 8); q = 7; }
                scopy(fu + q, dest, 250);
                set_status("Cargando script...");
                int r = sys5(18, (u32)fu, (u32)imgdl, IMG_DL, (u32)info, 0);
                if (r > 0 && info[0] == 200 && (u32)r - info[1] < sizeof jsbuf) { u32 l = (u32)r - info[1]; js_cpy(jsbuf, imgdl + info[1], l); jsbuf[l] = 0; run_script_text(jsbuf, l); ran = 1; }
                else set_status("JS: no se pudo cargar un script externo");
            }
        } else if (run && be - bs > 0) {
            if (be - bs >= sizeof jsbuf) set_status("JS: script demasiado grande");
            else { js_cpy(jsbuf, s + bs, be - bs); jsbuf[be - bs] = 0; run_script_text(jsbuf, be - bs); ran = 1; }
        }
        pos = write_pos;
        if (pos < te) pos = te;
    }
    (void)ran;
}

static int js_after(void)
{
    if (nav_pending[0]) { char t[200]; scopy(t, nav_pending, sizeof t); nav_pending[0] = 0; dom_dirty = 0; load(t, 1); return 1; }
    if (dom_dirty) { dom_dirty = 0; relayout(); return 1; }
    return 0;
}

static void js_page_start(void)
{
    js_on = 0; dom_dirty = 0; nav_pending[0] = 0; njsh = 0;
    for (int i = 0; i < MAX_TIMERS; i++) timers[i].active = 0;
    if (!is_html_page) return;
    js_init();
    host_setup();
    js_on = 1;
    run_scripts();
    Val ol = glob_get("onload");
    fire_key("#doc:DOMContentLoaded", "DOMContentLoaded", vobj(O_doc));
    fire_key("#doc:load", "load", vobj(O_doc));
    fire_key("#win:load", "load", vobj(G_glob));
    if (js_isfn(ol)) call_safe(ol, vobj(G_glob), vundef(), 0);
    relayout();
    dom_dirty = 0;
    if (nav_pending[0]) { char t[200]; scopy(t, nav_pending, sizeof t); nav_pending[0] = 0; load(t, 1); }
}

/* manejadores onclick="..." del HTML (jsh_code[n]) o de addEventListener ("#id") */
static int run_hid(int hid)
{
    if (!js_on || hid < 0 || hid >= njsh) return 0;
    ev_prevented = 0;
    if (jsh_code[hid][0] == '#') {
        char k[40]; scopy(k, jsh_code[hid] + 1, 30); scopy(k + largo(k), ":click", 8);
        char idb[24]; scopy(idb, jsh_code[hid] + 1, 24);
        fire_key(k, "click", mk_el(idb));
    } else {
        Val fn = vundef();
        Val H = glob_get("__hc");
        if (jsh_ok[hid]) fn = js_get(H, vnum(hid));
        if (!js_isfn(fn)) {
            static char src[220];
            u32 o = 0;
            const char *a = "__hc["; for (; *a; a++) src[o++] = *a;
            char nb[8]; int k = 0, hv = hid; do { nb[k++] = (char)('0' + hv % 10); hv /= 10; } while (hv);
            while (k) src[o++] = nb[--k];
            const char *b = "]=function(event){"; for (; *b; b++) src[o++] = *b;
            for (int i = 0; jsh_code[hid][i] && o < 205; i++) src[o++] = jsh_code[hid][i];
            src[o++] = '}'; src[o] = 0;
            js_run(src, o);
            fn = js_get(H, vnum(hid));
            jsh_ok[hid] = 1;
        }
        if (js_isfn(fn)) {
            Val r = call_safe(fn, vobj(G_glob), vundef(), 0);
            if (r.t == T_BOOL && !r.u.r) ev_prevented = 1;
        }
    }
    int pv = ev_prevented;
    if (js_after()) pv = 1;
    return pv;
}

static int run_timers(void)
{
    int ch = 0; u32 now = ticks();
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!timers[i].active || (int)(now - timers[i].due) < 0) continue;
        int tid = timers[i].id;
        if (timers[i].every) timers[i].due = now + timers[i].every; else timers[i].active = 0;
        Val T = glob_get("__t"); Val fn = js_get(T, vnum(tid));
        if (js_isfn(fn)) call_safe(fn, vobj(G_glob), vundef(), 0);
        ch = 1;
        if (nav_pending[0]) break;
    }
    if (js_after()) ch = 1;
    return ch;
}
static int timers_pending(void) { for (int i = 0; i < MAX_TIMERS; i++) if (timers[i].active) return 1; return 0; }

static void run_code(const char *code)        /* javascript:... */
{
    if (!js_on) return;
    static char buf[220]; scopy(buf, code, sizeof buf);
    js_run(buf, largo(buf));
    js_after();
}
