#include "lirio.h"
#define IMG_RAW_MAX (1200u * 1024u)
#include "imagen.h"
#include "js.h"

/* Navegador de LirioOS: descarga páginas por HTTP (llamada 18 del sistema) y pinta HTML sencillo:
 * títulos, párrafos, listas, enlaces (clic), negritas, preformateado y entidades. Sin imágenes ni estilos. */

#define CW 640
#define CH 440
#define TB 36                       /* alto de la barra de arriba */
#define SB 20                       /* alto de la barra de estado */
#define VW (CW - 16)                /* ancho de la página (a la derecha va la barra de desplazamiento) */
#define VH (CH - TB - SB)

#define POOL_SZ   40000
#define MAX_IT    2500
#define MAX_LINKS 160
#define HREF_SZ   128
#define RESP_SZ   120000
#define MAX_PICS  10
#define PIC_POOL  170000            /* píxeles reservados para todas las imágenes de la página */
#define IMG_DL    260000

#define C_PAGE  0xF4EEFF
#define C_TEXT  0x2B2147
#define C_LINK  0x1F5FCC
#define C_EMPH  0x7A3F9D
#define C_H1    0x8A2BE2
#define C_H2    0x6A2CC0
#define C_BAR   0x3A2D63
#define C_BTN   0x6E58B8
#define C_BTNH  0x9B7BE6
#define C_SOFT  0xB9A2F5

static int v;
static u32 body_off;
static void dibujar(void);
static void resolve(const char *href, char *out);

/* ---- texto ---- */
static void scopy(char *d, const char *s, u32 max) { u32 i = 0; while (s[i] && i + 1 < max) { d[i] = s[i]; i++; } d[i] = 0; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int lower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int starts(const char *s, const char *p) { while (*p) { if (lower((u8)*s) != *p) return 0; s++; p++; } return 1; }
static int is_space(int c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f'; }
static int nchars(const char *s, int n) { int c = 0; for (int i = 0; i < n; i++) if ((((u8)s[i]) & 0xC0) != 0x80) c++; return c; }

/* ---- estado de la página ---- */
struct item { short x, y; unsigned short off; unsigned char len, ch, scale; short link; u32 color; };

static u8 resp[RESP_SZ + 1];
static char pool[POOL_SZ];
static u32 pool_n;
static struct item it[MAX_IT];
static int nit;
static char hrefs[MAX_LINKS][HREF_SZ];
static int nlinks;

/* imágenes de la página: se descargan después del texto y se recompone */
struct pic { char src[200], alt[40]; short pw, ph, dw, dh; int state; u32 *px; };   /* state: 0 pendiente, 1 lista, 2 fallida */
static struct pic pics[MAX_PICS];
static int npics, pic_seq;
static u32 picpix[PIC_POOL];
static u32 pic_used;
static u8 imgdl[IMG_DL];
/* formularios (solo envío por GET) */
#define MAX_FORMS  6
#define MAX_FIELDS 24
struct field { char name[24], value[64], id[20]; short hid; unsigned char type, form, size; };   /* type: 0 texto, 1 contraseña, 2 enviar, 3 oculto */
static struct field fields[MAX_FIELDS];
static char form_action[MAX_FORMS][HREF_SZ];
static unsigned char form_post[MAX_FORMS];
static int nfields, nforms, field_seq, form_seq, cur_form = -1, focus = -1;
static u32 html_off, html_len;
static int is_html_page;
static char title[28];
static int doc_h, scroll;
static int full;                             /* la página no cabía entera en la memoria del navegador */

static char url[200];                        /* dirección abierta: equipo[:puerto]/ruta (sin "http://") */
static char addr[200];                       /* lo que hay escrito en la barra */
static int alen;
static char hist[16][200];
static int nhist;
static char status[80];
static int hover = -1, hover_link = -1;
static int loading;
static u32 page_bg = C_PAGE;
static int page_dark;                                       /* fondo oscuro y la página no fija el color del texto */
static int nrules, cs_n;
/* tablas: columnas iguales, una tabla a la vez (las anidadas se aplanan) */
static int tb_border, tb_nest, in_table, tb_cols, tb_col, tb_left, tb_right, tb_rowtop, tb_rowbot;
static const u8 *doc_s; static int doc_n, doc_pos;           /* documento en curso y posición tras la etiqueta actual */
static int attr(const char *t, int tn, const char *name, char *out, int max);
/* JavaScript: manejadores onclick de la página (se rellenan al componer; ver navjs.h) */
#define MAX_JSH 40
#define JSH_SZ 120
static char jsh_code[MAX_JSH][JSH_SZ];
static unsigned char jsh_ok[MAX_JSH];
static int njsh, js_on, tag_skip, jslink_open;
static short link_hid[MAX_LINKS];
static char jslink_tag[12];
static int js_listens(const char *id);
/* anclas (#id / name=): posición vertical de cada una en la página */
#define MAX_ANCH 48
static char anch_id[MAX_ANCH][20];
static int anch_y[MAX_ANCH], nanch;
static int jsh_add(const char *code) { if (njsh >= MAX_JSH) return -1; scopy(jsh_code[njsh], code, JSH_SZ); jsh_ok[njsh] = 0; return njsh++; }

/* ---- composición del texto ---- */
static int cx, cy, lh, line_has, need_space, pending_gap;
static int left = 12, right = VW - 12;
static int hscale = 1, in_pre, emph, in_title, cur_link = -1;
static u32 hcolor;

static void reset_layout(void)
{
    nit = 0; pool_n = 0; nlinks = 0; title[0] = 0; full = 0;
    cx = left; cy = 8; lh = 0; line_has = 0; need_space = 0; pending_gap = 0;
    hscale = 1; hcolor = 0; emph = 0; in_pre = 0; in_title = 0; cur_link = -1; pic_seq = 0; field_seq = 0; form_seq = 0; cur_form = -1;
    page_bg = C_PAGE; page_dark = 0; nrules = 0; cs_n = 0; in_table = 0;
    njsh = 0; jslink_open = 0; tag_skip = 0; nanch = 0;
}

static void newline(void)
{
    cy += lh ? lh : 16;
    cx = left; lh = 0; line_has = 0; need_space = 0;
}

static void block_break(int gap)
{
    if (line_has) newline();
    if (gap > pending_gap) pending_gap = gap;
}


/* ---- CSS básico: color y fondo (etiquetas, .clase, #id, style="...", <font color>, bgcolor) ---- */
struct rule { char sel[20]; u32 color, bg; unsigned char hc, hb; };
static struct rule rules[40];
struct cstk { char name[12]; u32 color; };
static struct cstk cstack[16];

static int hexv(int c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

static int parse_color(const char *s, u32 *out)
{
    static const struct { const char *n; u32 c; } names[] = {
        { "black", 0x000000 }, { "white", 0xFFFFFF }, { "red", 0xFF0000 }, { "green", 0x008000 }, { "blue", 0x0000FF }, { "yellow", 0xFFFF00 },
        { "orange", 0xFFA500 }, { "purple", 0x800080 }, { "pink", 0xFFC0CB }, { "gray", 0x808080 }, { "grey", 0x808080 }, { "brown", 0xA52A2A },
        { "cyan", 0x00FFFF }, { "aqua", 0x00FFFF }, { "magenta", 0xFF00FF }, { "navy", 0x000080 }, { "teal", 0x008080 }, { "silver", 0xC0C0C0 },
        { "lime", 0x00FF00 }, { "maroon", 0x800000 }, { "olive", 0x808000 }, { "gold", 0xFFD700 }, { "crimson", 0xDC143C }, { "violet", 0xEE82EE }
    };
    while (is_space(*s)) s++;
    if (*s == '#') {
        int d[6], n = 0;
        s++;
        while (n < 6 && hexv((u8)s[n]) >= 0) { d[n] = hexv((u8)s[n]); n++; }
        if (n == 3) { *out = (u32)((d[0] * 17) << 16 | (d[1] * 17) << 8 | (d[2] * 17)); return 1; }
        if (n == 6) { *out = (u32)(((d[0] << 4 | d[1]) << 16) | ((d[2] << 4 | d[3]) << 8) | (d[4] << 4 | d[5])); return 1; }
        return 0;
    }
    if (starts(s, "rgb")) {
        while (*s && *s != '(') s++;
        if (*s != '(') return 0;
        s++;
        u32 c = 0;
        for (int k = 0; k < 3; k++) {
            int val = 0;
            while (is_space(*s)) s++;
            if (*s < '0' || *s > '9') return 0;
            while (*s >= '0' && *s <= '9') val = val * 10 + *s++ - '0';
            if (*s == '%') { val = val * 255 / 100; s++; }
            if (val > 255) val = 255;
            c = (c << 8) | (u32)val;
            while (is_space(*s) || *s == ',' || *s == '/') s++;
        }
        *out = c;
        return 1;
    }
    for (u32 i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        u32 n = largo(names[i].n);
        if (starts(s, names[i].n) && !((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= 'A' && s[n] <= 'Z'))) { *out = names[i].c; return 1; }
    }
    return 0;
}

/* declaraciones "a:b; c:d" -> color y fondo */
static void css_decls(const char *d, int n, u32 *col, unsigned char *hc, u32 *bg, unsigned char *hb)
{
    int i = 0;
    while (i < n) {
        while (i < n && (is_space(d[i]) || d[i] == ';')) i++;
        int ps = i;
        while (i < n && d[i] != ':' && d[i] != ';') i++;
        int pe = i;
        while (pe > ps && is_space(d[pe - 1])) pe--;
        if (i >= n || d[i] != ':') continue;
        i++;
        int vs = i;
        while (i < n && d[i] != ';') i++;
        char val[48]; int vn = 0;
        for (int k = vs; k < i && vn < 47; k++) val[vn++] = d[k];
        val[vn] = 0;
        char pn[24]; int pl = 0;
        for (int k = ps; k < pe && pl < 23; k++) pn[pl++] = (char)lower((u8)d[k]);
        pn[pl] = 0;
        u32 c;
        if (seq(pn, "color")) { if (parse_color(val, &c)) { *col = c; *hc = 1; } }
        else if (seq(pn, "background-color") || seq(pn, "background")) {
            for (int k = 0; val[k]; k++) if (parse_color(val + k, &c) && (k == 0 || is_space(val[k - 1]))) { *bg = c; *hb = 1; break; }
        }
    }
}

static void css_parse(const char *c, int n)                 /* contenido de <style> */
{
    int i = 0;
    while (i < n) {
        if (c[i] == '/' && i + 1 < n && c[i + 1] == '*') { i += 2; while (i + 1 < n && !(c[i] == '*' && c[i + 1] == '/')) i++; i += 2; continue; }
        int ss = i;
        while (i < n && c[i] != '{') i++;
        if (i >= n) break;
        int se = i;
        i++;
        int ds = i;
        while (i < n && c[i] != '}') i++;
        int de = i;
        i++;
        u32 col = 0, bg = 0; unsigned char hc = 0, hb = 0;
        css_decls(c + ds, de - ds, &col, &hc, &bg, &hb);
        if (c[ss] == '@' || (!hc && !hb)) continue;
        int k = ss;                                          /* lista de selectores separados por coma */
        while (k < se) {
            while (k < se && (is_space(c[k]) || c[k] == ',')) k++;
            char sel[20]; int sn = 0, simple = 1;
            while (k < se && c[k] != ',') {
                if (is_space(c[k]) || c[k] == '>' || c[k] == '+' || c[k] == ':' || c[k] == '[' || c[k] == '~') simple = 0;
                if (sn < 19) sel[sn++] = (char)lower((u8)c[k]);
                k++;
            }
            while (sn && is_space(sel[sn - 1])) sn--;
            sel[sn] = 0;
            if (simple && sn && nrules < 40) {
                struct rule *r = &rules[nrules++];
                scopy(r->sel, sel, 20);
                r->color = col; r->bg = bg; r->hc = hc; r->hb = hb;
            }
        }
    }
}

static void css_pop(const char *name)
{
    for (int i = cs_n - 1; i >= 0; i--) if (seq(cstack[i].name, name)) { cs_n = i; return; }
}

static int css_color_now(u32 *c) { if (cs_n) { *c = cstack[cs_n - 1].color; return 1; } return 0; }

static void css_open(const char *name, const char *t, int tn)
{
    u32 col = 0, bg = 0; unsigned char hc = 0, hb = 0;
    char cls[40], id[24], sty[120], tmp[16];
    for (int i = 0; i < nrules; i++) {                       /* en orden: las reglas de después ganan */
        const char *sel = rules[i].sel;
        int ok = 0;
        if (sel[0] == '.' || sel[0] == '#') {
            const char *src = sel[0] == '.' ? cls : id;
            cls[0] = id[0] = 0;
            if (sel[0] == '.' && attr(t, tn, "class", cls, sizeof(cls))) {
                int k = 0;
                while (cls[k] && !ok) {
                    while (cls[k] == ' ') k++;
                    int m = 0;
                    while (cls[k + m] && cls[k + m] != ' ' && sel[1 + m] == cls[k + m]) m++;
                    if (sel[1 + m] == 0 && (cls[k + m] == 0 || cls[k + m] == ' ')) ok = 1;
                    while (cls[k] && cls[k] != ' ') k++;
                }
            } else if (sel[0] == '#' && attr(t, tn, "id", id, sizeof(id))) ok = seq(id + 0, sel + 1);
            (void)src;
        } else ok = seq(sel, name) || seq(sel, "*");
        if (ok) { if (rules[i].hc) { col = rules[i].color; hc = 1; } if (rules[i].hb) { bg = rules[i].bg; hb = 1; } }
    }
    if (attr(t, tn, "style", sty, sizeof(sty))) css_decls(sty, (int)largo(sty), &col, &hc, &bg, &hb);
    u32 c;
    if (seq(name, "font") && attr(t, tn, "color", tmp, sizeof(tmp)) && parse_color(tmp, &c)) { col = c; hc = 1; }
    if (seq(name, "body")) {
        if (attr(t, tn, "bgcolor", tmp, sizeof(tmp)) && parse_color(tmp, &c)) { bg = c; hb = 1; }
        if (attr(t, tn, "text", tmp, sizeof(tmp)) && parse_color(tmp, &c)) { col = c; hc = 1; }
    }
    if (hb && (seq(name, "body") || seq(name, "html"))) {
        page_bg = bg;
        page_dark = (((bg >> 16) & 255) * 3 + ((bg >> 8) & 255) * 6 + (bg & 255)) / 10 < 110;
    }
    if (hc && cs_n < 16) { scopy(cstack[cs_n].name, name, 12); cstack[cs_n++].color = col; }
}

static u32 cur_color(void)
{
    u32 cc;
    if (cur_link >= 0) return page_dark ? 0x9CC4FF : C_LINK;
    if (css_color_now(&cc)) return cc;
    if (page_dark) return 0xF0E8FF;
    if (hcolor) return hcolor;
    return emph ? C_EMPH : C_TEXT;
}

static void put_item(int x, int y, const char *s, int bytes, int chars, int scale, int link, u32 color)
{
    if (nit >= MAX_IT || pool_n + (u32)bytes + 1 > POOL_SZ) { full = 1; return; }
    struct item *t = &it[nit++];
    t->x = (short)x; t->y = (short)y; t->off = (unsigned short)pool_n;
    for (int i = 0; i < bytes; i++) pool[pool_n++] = s[i];
    pool[pool_n++] = 0;
    t->len = (unsigned char)bytes; t->ch = (unsigned char)chars; t->scale = (unsigned char)scale;
    t->link = (short)link; t->color = color;
}

/* Una palabra (o un trozo de línea en preformateado) */
static void add_word(const char *w, int bytes)
{
    int scale = hscale, link = cur_link;
    u32 color = cur_color();
    int cw = 8 * scale;
    int maxc = (right - left) / cw;
    while (bytes > 0) {
        int chars = nchars(w, bytes), take = bytes;
        if (chars > maxc) {                                   /* palabra más larga que la línea: se parte */
            int c = 0; take = 0;
            while (take < bytes && (c < maxc || (((u8)w[take]) & 0xC0) == 0x80)) { if ((((u8)w[take]) & 0xC0) != 0x80) c++; take++; }
            chars = c;
        }
        int sp = (line_has && need_space) ? cw : 0;
        if (line_has && cx + sp + chars * cw > right) { newline(); sp = 0; }
        if (!line_has) { cy += pending_gap; pending_gap = 0; }
        int x = cx + sp;
        struct item *l = nit ? &it[nit - 1] : 0;
        if (l && line_has && sp && l->y == cy && l->scale == scale && l->link == link && l->color == color && l->ch &&
            l->x + l->ch * cw == cx && l->off + l->len + 1u == pool_n && l->len + 1 + take < 110) {
            pool_n--;                                          /* quita el 0 final y añade " palabra" */
            pool[pool_n++] = ' ';
            for (int i = 0; i < take; i++) pool[pool_n++] = w[i];
            pool[pool_n++] = 0;
            l->len = (unsigned char)(l->len + 1 + take); l->ch = (unsigned char)(l->ch + 1 + chars);
        } else {
            put_item(x, cy, w, take, chars, scale, link, color);
        }
        cx = x + chars * cw;
        line_has = 1; need_space = 0;
        if (8 * scale + 8 > lh) lh = 8 * scale + 8;
        w += take; bytes -= take;
        if (bytes > 0) newline();
    }
}

static void add_rule(void)
{
    block_break(4);
    cy += pending_gap; pending_gap = 0;
    put_item(left, cy + 4, "", 0, 0, 1, -1, 0);
    cy += 12;
}

static void field_size(int i, int *w, int *h)
{
    struct field *f = &fields[i];
    if (f->type == 2) { *w = nchars(f->value, (int)largo(f->value)) * 8 + 16; *h = 22; return; }
    int c = f->size ? f->size : 20;
    if (c > (right - left) / 8 - 2) c = (right - left) / 8 - 2;
    *w = c * 8 + 8; *h = 22;
}

static void pic_size(int p, int *w, int *h)
{
    if (pics[p].state == 1) { *w = pics[p].dw; *h = pics[p].dh; return; }
    *w = pics[p].pw ? pics[p].pw : 120;
    *h = pics[p].ph ? pics[p].ph : (pics[p].pw ? pics[p].pw * 3 / 4 : 60);
    if (*w > right - left) *w = right - left;
    if (*h > 400) *h = 400;
}

static int table_prescan(void)                              /* máximo de celdas por fila de la tabla que empieza en doc_pos */
{
    int depth = 0, cells = 0, best = 1, i = doc_pos;
    while (i < doc_n) {
        if (doc_s[i] != '<') { i++; continue; }
        const char *t = (const char *)doc_s + i + 1;
        int closing = t[0] == '/';
        if (closing) t++;
        if (starts(t, "table")) { if (closing) { if (depth == 0) break; depth--; } else depth++; }
        else if (depth == 0) {
            if (starts(t, "tr") && !closing) cells = 0;
            else if ((starts(t, "td") || starts(t, "th")) && !closing) { cells++; if (cells > best) best = cells; }
        }
        i++;
    }
    return best > 8 ? 8 : best;
}

static void cell_end(void)
{
    if (line_has) newline();
    if (cy > tb_rowbot) tb_rowbot = cy;
}

static void put_item(int x, int y, const char *s, int bytes, int chars, int scale, int link, u32 color);
static void row_end(void)
{
    cell_end();
    if (tb_border && tb_col >= 0 && tb_rowbot > tb_rowtop && tb_cols > 0) {
        int cw = (tb_right - tb_left) / tb_cols;
        for (int c = 0; c <= tb_col && c < tb_cols; c++) {
            int before = nit;
            put_item(tb_left + c * cw, tb_rowtop, "", 0, 0, 254, -1, (u32)(tb_rowbot - tb_rowtop));
            if (nit > before) it[nit - 1].off = (unsigned short)cw;
        }
    }
    left = tb_left; right = tb_right;
    cy = tb_rowbot; cx = left; lh = 0; line_has = 0; need_space = 0; pending_gap = 0;
    tb_col = -1;
}

/* ---- HTML ---- */
static int attr(const char *t, int tn, const char *name, char *out, int max)
{
    int nl = largo(name);
    for (int i = 1; i + nl < tn; i++) {
        if (!is_space(t[i - 1]) && t[i - 1] != '"' && t[i - 1] != '\'') continue;
        int ok = 1;
        for (int k = 0; k < nl; k++) if (lower((u8)t[i + k]) != name[k]) { ok = 0; break; }
        if (!ok) continue;
        int j = i + nl;
        while (j < tn && is_space(t[j])) j++;
        if (j >= tn || t[j] != '=') continue;
        j++;
        while (j < tn && is_space(t[j])) j++;
        int q = (j < tn && (t[j] == '"' || t[j] == '\'')) ? t[j++] : 0, o = 0;
        while (j < tn && o + 1 < max && (q ? t[j] != q : !(is_space(t[j]) || t[j] == '>'))) out[o++] = t[j++];
        out[o] = 0;
        return 1;
    }
    return 0;
}

static int entity(const char *s, int n, char *out)       /* s apunta tras '&'; devuelve bytes consumidos o 0 */
{
    static const char *const nombres[] = { "amp;", "lt;", "gt;", "quot;", "nbsp;", "apos;", "copy;", "aacute;", "eacute;", "iacute;",
                                           "oacute;", "uacute;", "ntilde;", "Aacute;", "Eacute;", "Iacute;", "Oacute;", "Uacute;", "Ntilde;", 0 };
    static const unsigned char valores[] = { '&', '<', '>', '"', ' ', '\'', 169, 225, 233, 237, 243, 250, 241, 193, 201, 205, 211, 218, 209 };
    if (n > 1 && s[0] == '#') {
        int i = 1, base = 10, val = 0;
        if (s[1] == 'x' || s[1] == 'X') { base = 16; i = 2; }
        int any = 0;
        while (i < n && i < 9) {
            int c = lower((u8)s[i]), d = (c >= '0' && c <= '9') ? c - '0' : (base == 16 && c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
            if (d < 0) break;
            val = val * base + d; i++; any = 1;
        }
        if (!any) return 0;
        if (i < n && s[i] == ';') i++;
        out[0] = (char)(val < 256 && val >= 32 ? val : '?');
        return i;
    }
    for (int k = 0; nombres[k]; k++) {
        int l = largo(nombres[k]);
        if (n >= l && seq(nombres[k], "") == 0) {
            int ok = 1;
            for (int j = 0; j < l; j++) if (s[j] != nombres[k][j]) { ok = 0; break; }
            if (ok) { out[0] = (char)valores[k]; return l; }
        }
    }
    return 0;
}

static void put_latin1(char *dst, int *n, int c)         /* añade un carácter Latin-1 como UTF-8 */
{
    if (c < 128) dst[(*n)++] = (char)c;
    else { dst[(*n)++] = (char)(0xC0 | (c >> 6)); dst[(*n)++] = (char)(0x80 | (c & 0x3F)); }
}

static void tag(const char *t, int tn)                    /* t = contenido entre < y >, tn bytes */
{
    char name[12];
    int closing = 0, i = 0, nn = 0;
    if (tn && t[0] == '/') { closing = 1; i = 1; }
    while (i < tn && nn < 11 && !is_space(t[i]) && t[i] != '/') name[nn++] = (char)lower((u8)t[i++]);
    name[nn] = 0;
    if (!nn) return;
    if (closing) css_pop(name); else css_open(name, t, tn);
    int hid = -1;
    if (!closing && nanch < MAX_ANCH) {
        char ai[20];
        if (attr(t, tn, "id", ai, sizeof(ai)) || (seq(name, "a") && attr(t, tn, "name", ai, sizeof(ai)))) {
            scopy(anch_id[nanch], ai, 20);
            anch_y[nanch++] = (line_has ? cy : cy + pending_gap) - 4;
        }
    }
    if (!closing) {
        char oc[JSH_SZ], ib[20];
        if (attr(t, tn, "onclick", oc, sizeof(oc))) hid = jsh_add(oc);
        else if (js_on && attr(t, tn, "id", ib, sizeof(ib)) && js_listens(ib)) { oc[0] = '#'; scopy(oc + 1, ib, 20); hid = jsh_add(oc); }
        if (hid >= 0 && nlinks < MAX_LINKS && !seq(name, "a") && !seq(name, "button") && !seq(name, "input") && !seq(name, "img") && !seq(name, "br") && !seq(name, "hr") &&
            !seq(name, "body") && !seq(name, "html") && !seq(name, "form") && !seq(name, "select") && !seq(name, "textarea") && !seq(name, "script") && !seq(name, "style")) {
            hrefs[nlinks][0] = 0; link_hid[nlinks] = (short)hid; cur_link = nlinks++; jslink_open = 1; scopy(jslink_tag, name, 12);
        }
    } else if (jslink_open && seq(name, jslink_tag)) { cur_link = -1; jslink_open = 0; }

    if (seq(name, "h1")) {
        if (!closing) { block_break(12); hscale = 2; hcolor = C_H1; } else { hscale = 1; hcolor = 0; block_break(8); }
    } else if (seq(name, "h2") || seq(name, "h3") || seq(name, "h4")) {
        if (!closing) { block_break(10); hcolor = name[1] == '2' ? C_H2 : C_EMPH; } else { hcolor = 0; block_break(6); }
    } else if (seq(name, "form")) {
        block_break(8);
        if (closing) cur_form = -1;
        else {
            char tmp[HREF_SZ];
            if (form_seq < nforms) cur_form = form_seq++;
            else if (nforms < MAX_FORMS) {
                cur_form = nforms++; form_seq = nforms;
                if (!attr(t, tn, "action", tmp, HREF_SZ)) tmp[0] = 0;
                scopy(form_action[cur_form], tmp, HREF_SZ);
                form_post[cur_form] = attr(t, tn, "method", tmp, HREF_SZ) && starts(tmp, "post");
            } else cur_form = -1;
        }
    } else if ((seq(name, "input") || seq(name, "button")) && !closing) {
        char ty[16], nb[12], val[64];
        int type = 0, isbtn = seq(name, "button");
        char blabel[44]; blabel[0] = 0;
        if (isbtn) {                                                      /* el texto del botón es su contenido */
            int p = doc_pos, o = 0, intag = 0;
            while (p < doc_n) {
                if (doc_s[p] == '<') { if (starts((const char *)doc_s + p, "</button")) { while (p < doc_n && doc_s[p] != '>') p++; p++; break; } intag = 1; }
                else if (doc_s[p] == '>' && intag) intag = 0;
                else if (!intag && o < 40) { if (is_space(doc_s[p])) { if (o && blabel[o - 1] != ' ') blabel[o++] = ' '; } else blabel[o++] = (char)doc_s[p]; }
                p++;
            }
            while (o && blabel[o - 1] == ' ') o--;
            blabel[o] = 0; tag_skip = p; type = 2;
        }
        if (!isbtn && attr(t, tn, "type", ty, sizeof(ty))) {
            if (starts(ty, "password")) type = 1;
            else if (starts(ty, "submit") || starts(ty, "button")) type = 2;
            else if (starts(ty, "hidden")) type = 3;
            else if (starts(ty, "text") || starts(ty, "search") || starts(ty, "email") || starts(ty, "url") || starts(ty, "number") || starts(ty, "tel")) type = 0;
            else return;                                                  /* casillas, archivos, etc.: no se admiten */
        }
        int fi = -1;
        if (field_seq < nfields) fi = field_seq++;
        else if (nfields < MAX_FIELDS) {
            fi = nfields++; field_seq = nfields;
            struct field *f = &fields[fi];
            if (!attr(t, tn, "name", f->name, sizeof(f->name))) f->name[0] = 0;
            if (isbtn && blabel[0]) scopy(val, blabel, sizeof(val));
            else if (!attr(t, tn, "value", val, sizeof(val))) val[0] = 0;
            if (!attr(t, tn, "id", f->id, sizeof(f->id))) f->id[0] = 0;
            if (type == 2 && !val[0]) scopy(val, "Enviar", sizeof(val));
            scopy(f->value, val, sizeof(f->value));
            f->type = (unsigned char)type; f->form = (unsigned char)(cur_form < 0 ? 255 : cur_form);
            int sz = 0;
            if (attr(t, tn, "size", nb, sizeof(nb))) for (int k = 0; nb[k] >= '0' && nb[k] <= '9'; k++) sz = sz * 10 + nb[k] - '0';
            f->size = (unsigned char)(sz > 60 ? 60 : sz);
        }
        if (fi >= 0) fields[fi].hid = (short)hid;
        if (fi >= 0 && fields[fi].type != 3) {
            int w, h;
            field_size(fi, &w, &h);
            int sp = (line_has && need_space) ? 8 : 0;
            if (line_has && cx + sp + w > right) { newline(); sp = 0; }
            if (!line_has) { cy += pending_gap; pending_gap = 0; }
            int before = nit;
            put_item(cx + sp, cy, "", 0, 0, 255, -1, 0);
            if (nit > before) it[nit - 1].off = (unsigned short)fi;
            cx += sp + w + 4; line_has = 1; need_space = 0;
            if (h + 4 > lh) lh = h + 4;
        }
    } else if (seq(name, "p") || seq(name, "ul") || seq(name, "ol") || seq(name, "blockquote")) {
        block_break(8);
    } else if (seq(name, "div") || (seq(name, "tr") && !in_table) || seq(name, "section") || seq(name, "article") || seq(name, "header") ||
               seq(name, "footer") || seq(name, "nav") || seq(name, "main") || seq(name, "dl") || seq(name, "dt") || seq(name, "dd")) {
        block_break(0);
    } else if (seq(name, "br")) {
        if (line_has) newline(); else { cy += 16; }
    } else if (seq(name, "li")) {
        if (!closing) { block_break(2); add_word("*", 1); need_space = 1; }
    } else if (seq(name, "hr")) {
        add_rule();
    } else if (seq(name, "table") && !closing && !in_table) {
        block_break(8);
        if (line_has) newline();
        tb_cols = table_prescan();
        { char bv[8]; tb_border = attr(t, tn, "border", bv, sizeof bv) && bv[0] != '0'; }
        tb_left = left; tb_right = right; tb_col = -1;
        tb_rowtop = tb_rowbot = cy + pending_gap;
        cy = tb_rowtop; pending_gap = 0;
        in_table = 1; tb_nest = 0;
    } else if (seq(name, "table") && in_table && !closing) {
        tb_nest++; block_break(4);
    } else if (seq(name, "table") && in_table && closing && tb_nest > 0) {
        tb_nest--; block_break(4);
    } else if (seq(name, "table") && closing && in_table) {
        row_end();
        in_table = 0;
        block_break(8);
    } else if ((seq(name, "tr") || seq(name, "td") || seq(name, "th")) && in_table && tb_nest > 0) {
        if (seq(name, "tr")) block_break(0); else if (!closing) need_space = 1;
    } else if (seq(name, "tr") && in_table) {
        if (!closing) { if (tb_col >= 0 || line_has) row_end(); tb_rowtop = tb_rowbot; cy = tb_rowtop; }
        else row_end();
    } else if ((seq(name, "td") || seq(name, "th")) && in_table) {
        if (!closing) {
            if (tb_col >= 0) cell_end();
            tb_col++;
            if (tb_col >= tb_cols) tb_col = tb_cols - 1;
            int cw = (tb_right - tb_left) / tb_cols;
            left = tb_left + tb_col * cw + 4; right = tb_left + (tb_col + 1) * cw - 4;
            if (right < left + 24) right = left + 24;
            cx = left; cy = tb_rowtop; lh = 0; line_has = 0; need_space = 0; pending_gap = 0;
        } else cell_end();
    } else if (seq(name, "td") || seq(name, "th")) {
        if (!closing) need_space = 1;
    } else if ((seq(name, "audio") || seq(name, "video") || seq(name, "source")) && !closing) {
        char sv[HREF_SZ];
        if (attr(t, tn, "src", sv, HREF_SZ) && nlinks < MAX_LINKS) {      /* medios: un enlace que descarga y reproduce */
            int save = cur_link;
            scopy(hrefs[nlinks], sv, HREF_SZ); link_hid[nlinks] = -1; cur_link = nlinks++;
            add_word(seq(name, "audio") ? "[Audio]" : "[Video]", seq(name, "audio") ? 7 : 7);
            cur_link = save;
        }
    } else if (seq(name, "a")) {
        if (!closing) {
            char h[HREF_SZ];
            if (attr(t, tn, "href", h, HREF_SZ) && nlinks < MAX_LINKS) { scopy(hrefs[nlinks], h, HREF_SZ); link_hid[nlinks] = (short)hid; cur_link = nlinks++; }
            else if (hid >= 0 && nlinks < MAX_LINKS) { hrefs[nlinks][0] = 0; link_hid[nlinks] = (short)hid; cur_link = nlinks++; }
        } else cur_link = -1;
    } else if (seq(name, "b") || seq(name, "strong") || seq(name, "em") || seq(name, "i")) {
        if (!closing) emph++; else if (emph > 0) emph--;
    } else if (seq(name, "pre")) {
        block_break(6);
        in_pre = !closing;
    } else if (seq(name, "title")) {
        in_title = !closing;
    } else if (seq(name, "img")) {
        if (closing) return;
        char alt[40], sv[200], res[200], nb[12];
        int aw = 0, ah = 0, p = -1;
        if (attr(t, tn, "width", nb, sizeof(nb))) for (int k = 0; nb[k] >= '0' && nb[k] <= '9'; k++) aw = aw * 10 + nb[k] - '0';
        if (attr(t, tn, "height", nb, sizeof(nb))) for (int k = 0; nb[k] >= '0' && nb[k] <= '9'; k++) ah = ah * 10 + nb[k] - '0';
        if ((aw && aw <= 2) || (ah && ah <= 2)) return;                  /* píxeles de seguimiento */
        if (!attr(t, tn, "alt", alt, sizeof(alt))) alt[0] = 0;
        if (attr(t, tn, "src", sv, sizeof(sv)) && !starts(sv, "data:")) {
            resolve(sv, res);
            if (res[0]) {
                if (pic_seq < npics) p = pic_seq++;
                else if (npics < MAX_PICS) {
                    p = npics++; pic_seq = npics;
                    scopy(pics[p].src, res, 200); scopy(pics[p].alt, alt, 40);
                    pics[p].pw = (short)(aw > 600 ? 600 : aw); pics[p].ph = (short)(ah > 400 ? 400 : ah);
                    pics[p].state = 0; pics[p].px = 0;
                }
            }
        }
        if (p >= 0 && pics[p].state != 2) {
            int w, h;
            pic_size(p, &w, &h);
            int sp = (line_has && need_space) ? 8 : 0;
            if (line_has && cx + sp + w > right) { newline(); sp = 0; }
            if (!line_has) { cy += pending_gap; pending_gap = 0; }
            int before = nit;
            put_item(cx + sp, cy, "", 0, 0, 0, cur_link, 0);
            if (nit > before) it[nit - 1].off = (unsigned short)p;
            cx += sp + w + 4; line_has = 1; need_space = 0;
            if (h + 4 > lh) lh = h + 4;
        } else {
            if (alt[0]) {
                char w[48]; int n = 0;
                w[n++] = '[';
                for (int k = 0; alt[k] && n < 44; k++) w[n++] = alt[k];
                w[n++] = ']';
                need_space = 1; add_word(w, n);
            } else { need_space = 1; add_word("[imagen]", 8); }
        }
    }
}
static void parse_html(const u8 *s, int n)
{
    int i = 0;
    char word[130];
    while (i < n) {
        if (s[i] == '<') {
            if (i + 3 < n && s[i + 1] == '!' && s[i + 2] == '-' && s[i + 3] == '-') {      /* comentario */
                i += 4;
                while (i + 2 < n && !(s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>')) i++;
                i += 3;
                continue;
            }
            int j = i + 1;
            char q = 0;
            while (j < n && (q || s[j] != '>')) { if (q) { if (s[j] == q) q = 0; } else if (s[j] == '"' || s[j] == '\'') q = (char)s[j]; j++; }
            if (j >= n) break;
            const char *t = (const char *)s + i + 1;
            int tn = j - i - 1;
            if (tn > 0 && (starts(t, "script") || starts(t, "style"))) {                   /* se salta su contenido */
                const char *end = starts(t, "script") ? "</script" : "</style";
                int k = j + 1;
                while (k < n) { if (s[k] == '<' && starts((const char *)s + k, end)) break; k++; }
                if (starts(t, "style")) css_parse((const char *)s + j + 1, k - j - 1);
                i = k;
                continue;
            }
            doc_s = s; doc_n = n; doc_pos = j + 1;
            tag(t, tn);
            i = j + 1;
            if (tag_skip > i) { i = tag_skip; }
            tag_skip = 0;
            continue;
        }
        if (in_pre) {                                          /* preformateado: líneas tal cual */
            int wn = 0;
            while (i < n && s[i] != '<' && s[i] != '\n' && wn < 120) {
                if (s[i] == '\r') { i++; continue; }
                if (s[i] == '\t') { for (int k = 0; k < 4 && wn < 120; k++) word[wn++] = ' '; i++; continue; }
                if (s[i] == '&') { char o; int c = entity((const char *)s + i + 1, n - i - 1, &o); if (c) { put_latin1(word, &wn, (u8)o); i += 1 + c; continue; } }
                word[wn++] = (char)s[i++];
            }
            if (wn) { need_space = 0; add_word(word, wn); }
            if (i < n && s[i] == '\n') { i++; if (line_has) newline(); else cy += 16; }
            continue;
        }
        if (is_space(s[i])) { need_space = 1; i++; continue; }
        int wn = 0;
        while (i < n && s[i] != '<' && !is_space(s[i]) && wn < 120) {
            if (s[i] == '&') { char o; int c = entity((const char *)s + i + 1, n - i - 1, &o); if (c) { put_latin1(word, &wn, (u8)o); i += 1 + c; continue; } }
            word[wn++] = (char)s[i++];
        }
        if (wn) {
            word[wn] = 0;
            if (in_title) { u32 tl = largo(title); if (tl && tl + 1 < sizeof(title)) title[tl++] = ' '; for (int k = 0; k < wn && tl + 1 < sizeof(title); k++) title[tl++] = word[k]; title[tl] = 0; }
            else add_word(word, wn);
        }
    }
    if (line_has) newline();
    doc_h = cy + 16;
}

static void parse_plain(const u8 *s, int n)
{
    in_pre = 1;
    int i = 0;
    char word[130];
    while (i < n) {
        int wn = 0;
        while (i < n && s[i] != '\n' && wn < 120) { if (s[i] >= 32 || s[i] >= 128) word[wn++] = (char)s[i]; i++; }
        if (wn) { need_space = 0; add_word(word, wn); }
        if (i < n && s[i] == '\n') { i++; if (line_has) newline(); else cy += 16; }
    }
    if (line_has) newline();
    doc_h = cy + 16;
}

static void page_html(const char *html)
{
    js_on = 0;
    npics = 0; pic_used = 0; is_html_page = 0; nfields = 0; nforms = 0; focus = -1;
    reset_layout();
    scroll = 0; hover_link = -1;
    parse_html((const u8 *)html, (int)largo(html));
}

/* ---- direcciones ---- */
static void split_url(const char *u, char *base, char *path)       /* "host[:p]/a/b" -> "host[:p]", "/a/b" */
{
    int i = 0;
    if (starts(u, "https://")) { for (; i < 8; i++) base[i] = u[i]; }
    while (u[i] && u[i] != '/' && i < 99) { base[i] = u[i]; i++; }
    base[i] = 0;
    scopy(path, u[i] ? u + i : "/", 160);
}

static void resolve(const char *href, char *out)                    /* enlace -> dirección completa; out[0]=0 si no vale */
{
    char base[100], path[160];
    out[0] = 0;
    if (!href[0] || href[0] == '#' || starts(href, "mailto:") || starts(href, "javascript:")) return;
    if (starts(href, "lirio-inseguro:")) { scopy(out, href, 200); return; }
    if (starts(href, "https://")) { scopy(out, href, 200); return; }
    if (starts(href, "http://")) { scopy(out, href + 7, 200); return; }
    split_url(url, base, path);
    char tmp[200];
    u32 n = 0;
    if (href[0] == '/' && href[1] == '/') {                          /* //equipo/ruta: mismo esquema que la página */
        if (starts(url, "https://")) { scopy(out, "https:", 200); scopy(out + 6, href, 194); } else scopy(out, href + 2, 200);
        return;
    }
    for (u32 i = 0; base[i]; i++) tmp[n++] = base[i];
    if (href[0] == '/') { for (u32 i = 0; href[i] && n < 198; i++) tmp[n++] = href[i]; }
    else {                                                           /* relativa: carpeta de la página actual */
        u32 pl = largo(path);
        while (pl > 1 && path[pl - 1] != '/') pl--;
        for (u32 i = 0; i < pl && n < 198; i++) tmp[n++] = path[i];
        for (u32 i = 0; href[i] && n < 198; i++) tmp[n++] = href[i];
    }
    tmp[n] = 0;
    /* quita "./" y "dir/../" */
    char res[200]; u32 o = 0, i = 0;
    if (starts(tmp, "https://")) { for (; i < 8; i++) res[o++] = tmp[i]; }
    while (tmp[i] && tmp[i] != '/') res[o++] = tmp[i++];
    u32 floor_ = o;                                                  /* no se sube por encima del equipo */
    while (tmp[i]) {
        if (tmp[i] == '/' && tmp[i + 1] == '.' && tmp[i + 2] == '/') { i += 2; continue; }
        if (tmp[i] == '/' && tmp[i + 1] == '.' && tmp[i + 2] == '.' && (tmp[i + 3] == '/' || tmp[i + 3] == 0)) {
            while (o > floor_ && res[o - 1] != '/') o--;
            if (o > floor_) o--;
            i += 3;
            if (!tmp[i]) res[o++] = '/';
            continue;
        }
        res[o++] = tmp[i++];
    }
    res[o] = 0;
    scopy(out, res, 200);
}

/* ---- descarga ---- */
static const char *inicio =
    "<h1>Navegador de LirioOS</h1>"
    "<p>Escribe una dirección arriba y pulsa Enter. Funcionan <b>http://</b> y <b>https://</b>. "
    "Con https la conexión va cifrada, pero <b>todavía no se comprueba</b> que el certificado del servidor sea el verdadero: "
    "no metas contraseñas ni datos importantes.</p>"
    "<h2>Para probar</h2>"
    "<ul><li>En QEMU, un servidor en tu equipo es <a href=\"10.0.2.2:8080/\">10.0.2.2:8080</a>.</li>"
    "<li>Escribe una dirección con puerto así: equipo:puerto/ruta</li>"
    "<li>Flechas arriba y abajo para desplazarte; clic en los enlaces.</li>"
    "<li>Una página con https: <a href=\"https://example.com/\">example.com</a>.</li></ul>"
    "<hr><p>Esta página está dentro del navegador.</p>";

static void set_status(const char *s) { scopy(status, s, sizeof(status)); }

static void show_error(const char *msg)
{
    static char html[400];
    u32 n = 0;
    const char *a = "<h2>No se pudo abrir la página</h2><p>";
    for (u32 i = 0; a[i]; i++) html[n++] = a[i];
    for (u32 i = 0; msg[i] && n < 340; i++) html[n++] = msg[i];
    const char *b = "</p><p>Comprueba la dirección y que la red funciona (escribe 'red' en el terminal).</p>";
    for (u32 i = 0; b[i]; i++) html[n++] = b[i];
    html[n] = 0;
    page_html(html);
    set_status("Error");
}

static int insecure_next, page_insecure;                       /* continuar aunque el certificado no se verifique */

static void show_cert_error(int reason, const char *target)
{
    scopy(url, target, sizeof(url));
    static char html[700];
    static const char *why[8] = { "", "El certificado del servidor no se puede leer.",
        "El certificado lo firma una entidad que LirioOS no conoce, o el servidor no envia la cadena completa.",
        "La firma del certificado no es valida: podria ser una suplantacion del sitio.",
        "El certificado ha caducado o aun no es valido (comprueba la fecha del reloj con 'date').",
        "El certificado no corresponde a este nombre de servidor.",
        "Un certificado intermedio no es una entidad certificadora.",
        "El certificado usa un algoritmo de firma que LirioOS no admite." };
    u32 n = 0;
    const char *a = "<h2>Conexion no segura</h2><p>No se pudo comprobar la identidad del servidor.</p><p>";
    for (u32 i = 0; a[i]; i++) html[n++] = a[i];
    for (u32 i = 0; why[reason & 7][i] && n < 400; i++) html[n++] = why[reason & 7][i];
    const char *b = "</p><p>Alguien podria estar haciendose pasar por el sitio. Si sabes lo que haces:</p><p><a href=\"lirio-inseguro:";
    for (u32 i = 0; b[i]; i++) html[n++] = b[i];
    for (u32 i = 0; target[i] && n < 620; i++) if (target[i] != '"' && target[i] != '<' && target[i] != '>') html[n++] = target[i];
    const char *c = "\">Continuar de todos modos (inseguro)</a></p>";
    for (u32 i = 0; c[i]; i++) html[n++] = c[i];
    html[n] = 0;
    page_html(html);
    set_status("Certificado no valido");
}

static void load(const char *target, int push);
static void load_images(const char *final_status);

static int find_header_in(const u8 *resp, u32 body_off, const char *name, char *out, int max)
{
    int nl = largo(name);
    for (u32 i = 0; i + nl + 1 < body_off; i++) {
        if (i && resp[i - 1] != '\n') continue;
        int ok = 1;
        for (int k = 0; k < nl; k++) if (lower(resp[i + k]) != name[k]) { ok = 0; break; }
        if (!ok || resp[i + nl] != ':') continue;
        u32 j = i + nl + 1;
        while (j < body_off && resp[j] == ' ') j++;
        int o = 0;
        while (j < body_off && resp[j] != '\r' && resp[j] != '\n' && o + 1 < max) out[o++] = (char)resp[j++];
        out[o] = 0;
        return 1;
    }
    return 0;
}

static int find_header(const char *name, char *out, int max) { return find_header_in(resp, body_off, name, out, max); }

static void relayout(void)
{
    int keep = scroll;
    reset_layout();
    parse_html(resp + html_off, (int)html_len);
    scroll = keep;
    int max = doc_h > VH ? doc_h - VH : 0;
    if (scroll > max) scroll = max;
}

static int img_fetch(int i)
{
    u32 info[2] = { 0, 0 };
    char u[260];
    scopy(u, pics[i].src, 200);
    for (int redir = 0; redir < 4; redir++) {
        char full_url[260];
        u32 n = 0;
        if (!starts(u, "https://") && !starts(u, "http://")) { const char *pre = "http://"; for (; n < 7; n++) full_url[n] = pre[n]; }
        for (u32 k = 0; u[k] && n < 258; k++) full_url[n++] = u[k];
        full_url[n] = 0;
        int r = sys5(18, (u32)full_url, (u32)imgdl, IMG_DL, (u32)info, 0);
        if (r < 0) return 0;
        u32 code = info[0];
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            char loc[200], dest[200];
            if (!find_header_in(imgdl, info[1], "location", loc, sizeof(loc))) return 0;
            resolve(loc, dest);
            if (!dest[0]) return 0;
            scopy(u, dest, 200);
            continue;
        }
        if (code != 200) return 0;
        struct want wt = { right - left, 400, pics[i].pw };
        int dw, dh;
        u32 *dst = picpix + pic_used;
        if (img_decode(imgdl + info[1], (u32)r - info[1], &wt, page_bg, dst, PIC_POOL - pic_used, &dw, &dh) != IMG_OK) return 0;
        pics[i].px = dst; pics[i].dw = (short)dw; pics[i].dh = (short)dh;
        pic_used += (u32)(dw * dh);
        return 1;
    }
    return 0;
}

static void load_images(const char *final_status)
{
    for (int i = 0; i < npics; i++) {
        if (pics[i].state) continue;
        char st[24] = "Imagen ";
        int n = 7, a1 = i + 1;
        if (a1 >= 10) st[n++] = (char)('0' + a1 / 10);
        st[n++] = (char)('0' + a1 % 10); st[n++] = '/';
        if (npics >= 10) st[n++] = (char)('0' + npics / 10);
        st[n++] = (char)('0' + npics % 10); st[n] = 0;
        set_status(st);
        dibujar();
        loading = 1;
        pics[i].state = img_fetch(i) ? 1 : 2;
        loading = 0;
        relayout();
        dibujar();
    }
    set_status(final_status);
}

/* ---- cookies (solo para el mismo equipo; sin caducidad, dominio ni ruta) ---- */
struct cookie { char host[48], name[32], val[96]; };
static struct cookie jar[16];
static int njar, jar_next;
static const char *pending_post;                         /* cuerpo del formulario POST para la próxima petición */
static int pending_post_len;

static void url_host(const char *u, char *h, int max)
{
    if (starts(u, "https://")) u += 8; else if (starts(u, "http://")) u += 7;
    int n = 0;
    while (u[n] && u[n] != '/' && u[n] != ':' && n + 1 < max) { h[n] = (char)lower((u8)u[n]); n++; }
    h[n] = 0;
}

static void cookie_header(const char *host, char *out, int max)
{
    int o = 0, first = 1;
    out[0] = 0;
    for (int i = 0; i < njar; i++) {
        if (!seq(jar[i].host, host)) continue;
        int need = (int)largo(jar[i].name) + (int)largo(jar[i].val) + 3;
        if (o + need + (first ? 10 : 0) + 4 >= max) break;
        if (first) { const char *p = "Cookie: "; while (*p) out[o++] = *p++; first = 0; } else { out[o++] = ';'; out[o++] = ' '; }
        for (const char *p = jar[i].name; *p; p++) out[o++] = *p;
        out[o++] = '=';
        for (const char *p = jar[i].val; *p; p++) out[o++] = *p;
    }
    if (!first) { out[o++] = '\r'; out[o++] = '\n'; }
    out[o] = 0;
}

static void store_cookies(const u8 *b, u32 hl, const char *host)
{
    for (u32 i = 0; i + 12 < hl; i++) {
        if (i && b[i - 1] != '\n') continue;
        const char *nm = "set-cookie:";
        int ok = 1;
        for (int k = 0; nm[k]; k++) if (lower(b[i + k]) != nm[k]) { ok = 0; break; }
        if (!ok) continue;
        u32 j = i + 11;
        while (j < hl && b[j] == ' ') j++;
        char name[32], val[96];
        int nn = 0, vn = 0;
        while (j < hl && b[j] != '=' && b[j] != ';' && b[j] != '\r' && nn < 31) name[nn++] = (char)b[j++];
        name[nn] = 0;
        if (j >= hl || b[j] != '=' || !nn) continue;
        j++;
        while (j < hl && b[j] != ';' && b[j] != '\r' && vn < 95) val[vn++] = (char)b[j++];
        val[vn] = 0;
        int del = !vn;
        for (u32 k = j; k + 8 < hl && b[k] != '\n'; k++)         /* Max-Age=0 borra la cookie */
            if (lower(b[k]) == 'm' && lower(b[k + 1]) == 'a' && lower(b[k + 2]) == 'x' && b[k + 3] == '-' && b[k + 7] == '=' && b[k + 8] == '0' && (k + 9 >= hl || b[k + 9] == ';' || b[k + 9] == '\r')) del = 1;
        int idx = -1;
        for (int c = 0; c < njar; c++) if (seq(jar[c].host, host) && seq(jar[c].name, name)) idx = c;
        if (del) { if (idx >= 0) { jar[idx] = jar[--njar]; } continue; }
        if (idx < 0) { if (njar < 16) idx = njar++; else { idx = jar_next; jar_next = (jar_next + 1) % 16; } }
        scopy(jar[idx].host, host, 48); scopy(jar[idx].name, name, 32); scopy(jar[idx].val, val, 96);
    }
}

static void js_page_start_fwd(void);
static u32 le32v(const u8 *q) { return q[0] | (q[1] << 8) | (q[2] << 16) | ((u32)q[3] << 24); }
/* Reproduce un AVI Motion-JPEG (ya descargado en 'a') dentro de la ventana; devuelve 1 si mostró algún fotograma */
static int play_avi_inline(u8 *a, u32 n)
{
    if (n < 12 || a[8] != 'A' || a[9] != 'V' || a[10] != 'I') return 0;
    u32 us = 40000, movi = 0, end = 0;
    for (u32 q = 12; q + 12 <= n;) {
        u32 sz = le32v(a + q + 4);
        if (a[q] == 'L' && a[q + 1] == 'I' && a[q + 2] == 'S' && a[q + 3] == 'T') {
            if (a[q + 8] == 'm' && a[q + 9] == 'o' && a[q + 10] == 'v' && a[q + 11] == 'i') { movi = q + 12; end = q + 8 + sz; break; }
            q += 12;
        } else {
            if (a[q] == 'a' && a[q + 1] == 'v' && a[q + 2] == 'i' && a[q + 3] == 'h') us = le32v(a + q + 8);
            q += 8 + sz + (sz & 1);
        }
    }
    if (!movi) return 0;
    if (end > n) end = n;
    u32 tf = us / 10000; if (!tf) tf = 1;
    u32 t0 = ticks(), k = 0;
    int shown = 0;
    set_status("Reproduciendo vídeo (Esc para parar)");
    ventana_rect(v, 0, TB, CW, VH, 0x000000);
    for (u32 q = movi; q + 8 <= end;) {
        u32 sz = le32v(a + q + 4);
        if (a[q + 2] == 'd' && a[q + 3] == 'c' && sz > 4 && q + 8 + sz <= end) {
            struct want wt = { CW, VH, 0 };
            int w, h;
            if (img_decode(a + q + 8, sz, &wt, 0, picpix, PIC_POOL, &w, &h) == IMG_OK) {
                ventana_pixeles(v, (CW - w) / 2, TB + (VH - h) / 2, w, h, picpix);
                ventana_mostrar(v);
                shown = 1;
            }
            k++;
            struct evento e;
            int r;
            while ((r = ventana_evento(v, &e, 0)) == 1) if (e.tipo == 1 && e.a == 27) return shown;
            if (r < 0) salir(0);
            while ((int)(t0 + k * tf - ticks()) > 0) dormir(1);
        }
        q += 8 + sz + (sz & 1);
    }
    return shown;
}

/* Pide un trozo del archivo con "Range" y lo deja en resp; devuelve los bytes del cuerpo o -1 */
static int rng_fetch(const char *target, u32 off, u32 len)
{
    u32 info[2] = { 0, 0 };
    char full_url[260], hdr[64];
    u32 n = 0, rq[4] = { 0, 0, 0, 0 };
    if (!starts(target, "https://") && !starts(target, "http://")) { const char *pre = "http://"; for (; n < 7; n++) full_url[n] = pre[n]; }
    for (u32 i = 0; target[i] && n < 258; i++) full_url[n++] = target[i];
    full_url[n] = 0;
    int m = 0;
    const char *h1 = "Range: bytes=";
    while (*h1) hdr[m++] = *h1++;
    u32 vals[2] = { off, off + len - 1 };
    for (int j = 0; j < 2; j++) {
        char tmp[12]; int d = 0; u32 x = vals[j];
        do { tmp[d++] = (char)('0' + x % 10); x /= 10; } while (x);
        while (d) hdr[m++] = tmp[--d];
        if (!j) hdr[m++] = '-';
    }
    hdr[m++] = '\r'; hdr[m++] = '\n'; hdr[m] = 0;
    rq[2] = (u32)hdr;
    int r = sys5(18, (u32)full_url, (u32)resp, RESP_SZ, (u32)info, (u32)rq);
    if (r < 0) return -1;
    if (info[0] != 206 && !(info[0] == 200 && off == 0)) return -1;
    body_off = info[1];
    return r - (int)info[1];
}

/* ---- sonido acompañante del vídeo: el WAV con el mismo nombre (x.avi -> x.wav), leído también por trozos ---- */
typedef short s16;
#define AWAV_SZ 90000
static u8 awav[AWAV_SZ + 4];
static s16 apcm[2048 * 2 * 6];                  /* bloque convertido (hasta 6x de remuestreo) */
static char aurl[220];
static u32 a_rate, a_ch, a_bits, a_next, a_end, a_len, a_pos, a_acc, a_pend, a_pend_at, a_okay;

static void audio_open(const char *target)
{
    a_okay = 0;
    int n = 0;
    while (target[n] && n < 200) { aurl[n] = target[n]; n++; }
    aurl[n] = 0;
    int q = n;
    while (q > 0 && aurl[q - 1] != '/' && aurl[q - 1] != '.') q--;
    if (q == 0 || aurl[q - 1] != '.') return;
    aurl[q] = 'w'; aurl[q + 1] = 'a'; aurl[q + 2] = 'v'; aurl[q + 3] = 0;
    int r = rng_fetch(aurl, 0, 4096);
    if (r < 44) return;
    u8 *a = resp + body_off;
    if (a[0] != 'R' || a[8] != 'W') return;
    u32 ds = 0;
    for (u32 c = 12; c + 8 <= (u32)r;) {
        u32 sz = le32v(a + c + 4);
        if (a[c] == 'f' && a[c + 1] == 'm' && a[c + 2] == 't' && c + 24 <= (u32)r) {
            if ((a[c + 8] | (a[c + 9] << 8)) != 1) return;                     /* solo PCM */
            a_ch = a[c + 10] | (a[c + 11] << 8);
            a_rate = le32v(a + c + 12);
            a_bits = a[c + 22] | (a[c + 23] << 8);
        } else if (a[c] == 'd' && a[c + 1] == 'a' && a[c + 2] == 't' && a[c + 3] == 'a') { ds = c + 8; a_len = sz; break; }
        c += 8 + sz + (sz & 1);
    }
    if (!ds || a_bits != 16 || a_ch < 1 || a_ch > 2 || a_rate < 8000 || a_rate > 48000) return;
    a_next = ds; a_end = ds + a_len;
    a_pos = a_pend = a_pend_at = 0; a_acc = 0; a_okay = 1;
    awav[0] = 0;
    a_pos = 0; a_len = 0;                                                       /* a_len = bytes cargados en awav */
    a_pos = 0;
}

/* Mantiene el flujo de sonido alimentado: rellena awav si queda poco y convierte a 48 kHz estéreo */
static void audio_pump(int allow_fetch)
{
    if (!a_okay) return;
    u32 fb = a_ch * 2;                                                          /* bytes por frame de entrada */
    for (int guard = 0; guard < 8; guard++) {
        if (a_pend_at < a_pend) {                                               /* primero lo que quedó sin aceptar */
            u32 acc = (u32)audio_empujar(apcm + a_pend_at * 2, a_pend - a_pend_at);
            a_pend_at += acc;
            if (a_pend_at < a_pend) return;
        }
        a_pend = a_pend_at = 0;
        if (a_len - a_pos < fb * 1024 && a_next < a_end && allow_fetch && (a_len - a_pos) < AWAV_SZ / 2) {
            u32 left = a_len - a_pos;
            for (u32 i = 0; i < left; i++) awav[i] = awav[a_pos + i];
            a_len = left; a_pos = 0;
            u32 want = AWAV_SZ - a_len, rest = a_end - a_next;
            if (want > rest) want = rest;
            want -= want % fb;
            if (want) {
                int r = rng_fetch(aurl, a_next, want);
                if (r <= 0) { a_next = a_end; }
                else { if ((u32)r > want) r = (int)want; for (int i = 0; i < r; i++) awav[a_len + (u32)i] = resp[body_off + (u32)i]; a_len += (u32)r; a_next += (u32)r; }
            }
        }
        u32 frames = (a_len - a_pos) / fb;
        if (frames == 0) { if (a_next >= a_end) { audio_fin(0); a_okay = 0; } return; }
        if (frames > 1024) frames = 1024;
        u32 no = 0;
        for (u32 i = 0; i < frames; i++) {
            const u8 *s = awav + a_pos + i * fb;
            s16 l = (s16)(s[0] | (s[1] << 8)), rr = a_ch == 2 ? (s16)(s[2] | (s[3] << 8)) : l;
            a_acc += 48000;
            while (a_acc >= a_rate) { a_acc -= a_rate; apcm[no * 2] = l; apcm[no * 2 + 1] = rr; no++; }
        }
        a_pos += frames * fb;
        a_pend = no; a_pend_at = 0;
    }
}

/* Vídeo grande: se lee por trozos con "Range" (el servidor debe admitirlo) y se reproduce a medida que llega */
static int play_avi_stream(const char *target, u32 total)
{
    int n = rng_fetch(target, 0, 100000);
    if (n < 12) return 0;
    u8 *a = resp + body_off;
    if (a[8] != 'A' || a[9] != 'V' || a[10] != 'I') return 0;
    u32 us = 40000, pos = 0, end = 0;
    for (u32 q = 12; q + 12 <= (u32)n;) {
        u32 sz = le32v(a + q + 4);
        if (a[q] == 'L' && a[q + 1] == 'I' && a[q + 2] == 'S' && a[q + 3] == 'T') {
            if (a[q + 8] == 'm' && a[q + 9] == 'o' && a[q + 10] == 'v' && a[q + 11] == 'i') { pos = q + 12; end = q + 8 + sz; break; }
            q += 12;
        } else {
            if (a[q] == 'a' && a[q + 1] == 'v' && a[q + 2] == 'i' && a[q + 3] == 'h') us = le32v(a + q + 8);
            q += 8 + sz + (sz & 1);
        }
    }
    if (!pos) return 0;
    if (end > total) end = total;
    u32 tf = us / 10000; if (!tf) tf = 1;
    audio_open(target);
    audio_pump(1);
    u32 t0 = ticks(), k = 0;
    int shown = 0;
    ventana_rect(v, 0, TB, CW, VH, 0x000000);
    while (pos + 8 <= end) {
        audio_pump(1);
        n = rng_fetch(target, pos, 100000);
        if (n < 8) break;
        a = resp + body_off;
        u32 q = 0;
        while (q + 8 <= (u32)n) {
            u32 sz = le32v(a + q + 4);
            if (8 + sz > (u32)n - q) break;                       /* el resto llega en el siguiente trozo */
            if (a[q + 2] == 'd' && a[q + 3] == 'c' && sz > 4) {
                struct want wt = { CW, VH, 0 };
                int w, h;
                if (img_decode(a + q + 8, sz, &wt, 0, picpix, PIC_POOL, &w, &h) == IMG_OK) {
                    ventana_pixeles(v, (CW - w) / 2, TB + (VH - h) / 2, w, h, picpix);
                    ventana_mostrar(v);
                    shown = 1;
                }
                k++;
                struct evento e;
                int r;
                while ((r = ventana_evento(v, &e, 0)) == 1) if (e.tipo == 1 && e.a == 27) { audio_fin(1); return shown; }
                if (r < 0) { audio_fin(1); salir(0); }
                audio_pump(0);
                while ((int)(t0 + k * tf - ticks()) > 0) { audio_pump(0); dormir(1); }
            }
            q += 8 + sz + (sz & 1);
        }
        if (q == 0) break;                                        /* un fotograma no cabe en el trozo */
        pos += q;
    }
    if (a_okay) { audio_pump(0); audio_fin(0); }
    return shown;
}

static void fetch(const char *target, int redirects)
{
    u32 info[2] = { 0, 0 };
    char full_url[260];
    u32 n = 0;
    if (!starts(target, "https://") && !starts(target, "http://")) { const char *pre = "http://"; for (; n < 7; n++) full_url[n] = pre[n]; }
    for (u32 i = 0; target[i] && n < 258; i++) full_url[n++] = target[i];
    full_url[n] = 0;
    set_status("Cargando...");
    loading = 1;
    dibujar();
    static char chdr[480];
    char hostn[48];
    u32 rq[4] = { 0, 0, 0, 0 };
    page_insecure = insecure_next; rq[3] = (u32)insecure_next; insecure_next = 0;
    url_host(full_url, hostn, sizeof(hostn));
    cookie_header(hostn, chdr, sizeof(chdr));
    if (chdr[0]) rq[2] = (u32)chdr;
    if (pending_post) { rq[0] = (u32)pending_post; rq[1] = (u32)pending_post_len; }
    pending_post = 0;                                    /* tras una redirección se vuelve a GET */
    int r = sys5(18, (u32)full_url, (u32)resp, RESP_SZ, (u32)info, (u32)rq);
    loading = 0;
    if (r <= -11 && r >= -17) { show_cert_error(-r - 10, target); return; }
    if (r < 0) {
        const char *m = r == -2 ? "La red está ocupada con otro programa. Inténtalo de nuevo." :
                        r == -3 ? "No hay conexión de red." :
                        r == -4 ? "La dirección no es válida." :
                        r == -6 ? "No se encuentra ese equipo (DNS)." :
                        r == -8 ? "No se pudo establecer la conexión cifrada (TLS). Puede que el servidor no admita los cifrados que conoce LirioOS (TLS 1.2 con AES-GCM)." :
                                  "El servidor no responde o la conexión falló.";
        show_error(m);
        return;
    }
    resp[r] = 0;
    body_off = info[1];
    u32 code = info[0];
    store_cookies(resp, body_off, hostn);
    if ((code == 301 || code == 302 || code == 303 || code == 307 || code == 308) && redirects < 5) {
        char loc[200], dest[200];
        if (find_header("location", loc, sizeof(loc))) {
            scopy(url, target, sizeof(url));
            resolve(loc, dest);
            if (dest[0]) { scopy(url, dest, sizeof(url)); fetch(dest, redirects + 1); return; }
        }
    }
    scopy(url, target, sizeof(url));
    char ctype[60];
    int html = 1, text = 0;
    if (find_header("content-type", ctype, sizeof(ctype))) {
        int has_html = 0, has_text = starts(ctype, "text/");
        for (int i = 0; ctype[i]; i++) if (starts(ctype + i, "html")) has_html = 1;
        html = has_html; text = has_text && !has_html;
        if (starts(ctype, "audio/") || starts(ctype, "video/")) {
            int isv = starts(ctype, "video/");
            if (r - (int)body_off < 12) { show_error("Archivo de medios vacío."); return; }
            char cl[20];
            u32 clen = 0;
            if (isv && find_header("content-length", cl, sizeof(cl))) for (int i = 0; cl[i] >= '0' && cl[i] <= '9'; i++) clen = clen * 10 + (u32)(cl[i] - '0');
            if (isv && clen > (u32)r - body_off) {
                char tgt[200];
                scopy(tgt, target, sizeof(tgt));
                set_status("Reproduciendo vídeo (Esc para parar)");
                if (play_avi_stream(tgt, clen)) { page_html("<h2>Vídeo terminado</h2><p>Usa Atrás para volver.</p>"); set_status("Listo"); }
                else show_error("No se pudo reproducir el vídeo por trozos (hace falta un AVI Motion-JPEG y un servidor con Range).");
                return;
            }
            if (isv && play_avi_inline(resp + body_off, (u32)r - body_off)) {
                page_html("<h2>Vídeo terminado</h2><p>Usa Atrás para volver.</p>"); set_status("Listo");
                return;
            }
            if (escribir_archivo(isv ? "/disco/video.avi" : "/disco/sonido.wav", resp + body_off, (u32)r - body_off) != 0) { show_error("No se pudo guardar el archivo (hace falta el disco)."); return; }
            int ok = isv || sonido_wav("/disco/sonido.wav") == 0;
            page_html(isv ? "<h2>Vídeo guardado</h2><p>Se guardó en /disco/video.avi. En el terminal escribe <b>ejecutar video</b> para verlo (AVI Motion-JPEG con sonido en /disco/video.wav).</p><p>Usa Atrás para volver.</p>"
                          : ok ? "<h2>Reproduciendo audio</h2><p>Sonando desde /disco/sonido.wav.</p><p>Usa Atrás para volver.</p>"
                               : "<h2>No se pudo reproducir</h2><p>Hace falta un WAV PCM (8/16 bits) y una tarjeta de sonido AC97.</p><p>Usa Atrás para volver.</p>");
            return;
        }
        if (!has_html && !has_text) { show_error("Este tipo de archivo no se puede mostrar."); return; }
    }
    npics = 0; pic_used = 0; nfields = 0; nforms = 0; focus = -1;
    reset_layout();
    scroll = 0; hover_link = -1;
    is_html_page = html; html_off = body_off; html_len = (u32)r - body_off;
    js_on = 0;
    if (html) parse_html(resp + body_off, (int)(r - body_off));
    else if (text) parse_plain(resp + body_off, (int)(r - body_off));
    char st[80];
    u32 q = 0;
    const char *ok = code == 200 ? "Listo" : "Respuesta";
    int cifrado = starts(target, "https://");
    for (u32 i = 0; ok[i]; i++) st[q++] = ok[i];
    st[q++] = ' '; st[q++] = '(';
    char dg[12]; int dn = 0; u32 cc = code;
    do { dg[dn++] = (char)('0' + cc % 10); cc /= 10; } while (cc);
    while (dn) st[q++] = dg[--dn];
    st[q++] = ')';
    if (cifrado) { const char *t3 = page_insecure ? " - cifrado, SIN verificar el certificado" : " - cifrado y verificado"; for (u32 i = 0; t3[i]; i++) st[q++] = t3[i]; }
    if (full) { const char *t2 = " - página recortada"; for (u32 i = 0; t2[i]; i++) st[q++] = t2[i]; }
    st[q] = 0;
    set_status(st);
    js_page_start_fwd();
    if (is_html_page && npics) { dibujar(); load_images(st); }
}

/* ---- dibujo ---- */
#define MAX_TABS 4
static char tab_url[MAX_TABS][200];
static int tab_scroll[MAX_TABS], ntabs = 1, curtab;
static int pressed;

static void boton(int x, int w, const char *t, int hot)
{
    ventana_rect(v, x, 6, w, 24, hot ? C_BTNH : C_BTN);
    ventana_texto(v, x + (w - (int)largo(t) * 8) / 2, 14, t, 0xFFFFFF, 1);
}

#define H_BACK 1
#define H_HOME 2
#define H_GO   3
#define H_ADDR 4

static int target_at(int x, int y)
{
    if (y >= 6 && y < 30) {
        if (x >= 8 && x < 36) return H_BACK;
        if (x >= 42 && x < 98) return H_HOME;
        if (x >= CW - 54 && x < CW - 8) return H_GO;
        if (x >= 104 && x < CW - 62) return H_ADDR;
    }
    return 0;
}

static int link_at(int x, int y)
{
    if (y < TB || y >= TB + VH || x >= VW) return -1;
    int dy = y - TB + scroll;
    for (int i = 0; i < nit; i++) {
        struct item *t = &it[i];
        if (t->link < 0 || !t->ch) { if (t->link >= 0 && !t->scale) { int pw, ph; pic_size(t->off, &pw, &ph); if (x >= t->x && x < t->x + pw && dy >= t->y && dy < t->y + ph) return t->link; } continue; }
        int w = t->ch * 8 * t->scale, h = 8 * t->scale + 4;
        if (x >= t->x && x < t->x + w && dy >= t->y && dy < t->y + h) return t->link;
    }
    return -1;
}

static int field_at(int x, int y)
{
    if (y < TB || y >= TB + VH || x >= VW) return -1;
    int dy = y - TB + scroll;
    for (int i = 0; i < nit; i++) {
        struct item *t = &it[i];
        if (t->scale != 255) continue;
        int w, h;
        field_size(t->off, &w, &h);
        if (x >= t->x && x < t->x + w && dy >= t->y && dy < t->y + h) return t->off;
    }
    return -1;
}

static void enviar_form(int fi)
{
    int fm = fields[fi].form;
    if (fm == 255) { set_status("Este campo no esta dentro de un formulario"); return; }
    char dest[200];
    static char qb[1100];
    int o = 0, qn = 0;
    if (form_action[fm][0]) resolve(form_action[fm], dest);
    else { scopy(dest, url, 200); }
    for (int k = 0; dest[k]; k++) if (dest[k] == '?') dest[k] = 0;
    if (!dest[0]) { set_status("Formulario sin direccion"); return; }
    int first = 1;
    static const char hx[] = "0123456789ABCDEF";
    for (int i = 0; i < nfields; i++) {
        struct field *f = &fields[i];
        if (f->form != fm || !f->name[0] || (f->type == 2 && i != fi)) continue;
        if (qn + 4 >= 1000) break;
        if (!first) qb[qn++] = '&';
        first = 0;
        for (int pass = 0; pass < 2; pass++) {
            const char *src = pass ? f->value : f->name;
            for (int k = 0; src[k] && qn + 4 < 1090; k++) {
                u8 c = (u8)src[k];
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') qb[qn++] = (char)c;
                else if (c == ' ') qb[qn++] = '+';
                else { qb[qn++] = '%'; qb[qn++] = hx[c >> 4]; qb[qn++] = hx[c & 15]; }
            }
            if (!pass) qb[qn++] = '=';
        }
    }
    qb[qn] = 0;
    if (form_post[fm] && qn > 0) { pending_post = qb; pending_post_len = qn; }
    else if (qn > 0) {
        o = (int)largo(dest);
        dest[o++] = '?';
        for (int k = 0; k < qn && o < 199; k++) dest[o++] = qb[k];
        dest[o] = 0;
    }
    load(dest, 1);
}

static void dibujar(void)
{
    ventana_rect(v, 0, TB, VW, VH, page_bg);
    for (int i = 0; i < nit; i++) {
        struct item *t = &it[i];
        int sy = t->y - scroll + TB;
        if (t->scale == 254) {                                            /* borde de celda */
            int bw = t->off, bh = (int)t->color;
            if (sy + bh < TB || sy >= TB + VH) continue;
            ventana_rect(v, t->x, sy, bw, 1, C_SOFT); ventana_rect(v, t->x, sy + bh - 1, bw, 1, C_SOFT);
            ventana_rect(v, t->x, sy, 1, bh, C_SOFT); ventana_rect(v, t->x + bw - 1, sy, 1, bh, C_SOFT);
            continue;
        }
        if (t->scale && t->scale != 255 && (sy + 8 * t->scale < TB || sy >= TB + VH)) continue;
        if (t->scale == 255) {                                            /* campo de formulario */
            int fw, fh;
            struct field *f = &fields[t->off];
            field_size(t->off, &fw, &fh);
            if (sy + fh < TB || sy >= TB + VH) continue;
            if (f->type == 2) {
                ventana_rect(v, t->x, sy, fw, fh, C_BTN);
                ventana_texto(v, t->x + 8, sy + 3, f->value, 0xFFFFFF, 1);
            } else {
                char tmp[70];
                int n = 0, vl = (int)largo(f->value), maxc = (fw - 8) / 8 - (t->off == focus ? 1 : 0), st = 0;
                if (nchars(f->value, vl) > maxc) { int skip = nchars(f->value, vl) - maxc; while (skip > 0 && st < vl) { st++; if ((((u8)f->value[st]) & 0xC0) != 0x80) skip--; } }
                for (int k = st; k < vl && n < 64; k++) tmp[n++] = f->type == 1 ? ((((u8)f->value[k]) & 0xC0) == 0x80 ? 0 : '*') : f->value[k];
                if (f->type == 1) { int m = 0; for (int k = 0; k < n; k++) if (tmp[k]) tmp[m++] = tmp[k]; n = m; }
                if (t->off == focus) tmp[n++] = '_';
                tmp[n] = 0;
                ventana_rect(v, t->x, sy, fw, fh, t->off == focus ? C_H1 : C_SOFT);
                ventana_rect(v, t->x + 1, sy + 1, fw - 2, fh - 2, 0xFFFFFF);
                ventana_texto(v, t->x + 4, sy + 3, tmp, C_TEXT, 1);
            }
            continue;
        }
        if (!t->scale) {                                                  /* imagen */
            int pw, ph;
            struct pic *pc = &pics[t->off];
            pic_size(t->off, &pw, &ph);
            if (sy + ph < TB || sy >= TB + VH) continue;
            if (pc->state == 1) ventana_pixeles(v, t->x, sy, pw, ph, pc->px);
            else {
                ventana_rect(v, t->x, sy, pw, ph, C_SOFT);
                ventana_rect(v, t->x + 1, sy + 1, pw - 2, ph - 2, page_bg);
                ventana_texto(v, t->x + 6, sy + 6, pc->alt[0] ? pc->alt : "imagen", C_SOFT, 1);
            }
            if (t->link >= 0 && t->link == hover_link) ventana_rect(v, t->x, sy + ph, pw, 2, 0xD0307A);
            continue;
        }
        if (!t->ch) { ventana_rect(v, left, sy, right - left, 2, C_SOFT); continue; }
        ventana_texto(v, t->x, sy, pool + t->off, t->color, t->scale);
        if (t->link >= 0) ventana_rect(v, t->x, sy + 8 * t->scale + 1, t->ch * 8 * t->scale, 1, t->link == hover_link ? 0xD0307A : C_LINK);
    }
    /* barra de desplazamiento */
    ventana_rect(v, VW, TB, 16, VH, 0x2F2552);
    if (doc_h > VH) {
        int th = VH * VH / doc_h;
        if (th < 20) th = 20;
        int ty = TB + scroll * (VH - th) / (doc_h - VH);
        ventana_rect(v, VW + 2, ty, 12, th, C_SOFT);
    }
    /* barra de arriba */
    ventana_rect(v, 0, 0, CW, TB, C_BAR);
    boton(8, 28, "<", hover == H_BACK);
    boton(42, 56, "Inicio", hover == H_HOME);
    ventana_rect(v, 104, 6, CW - 62 - 104, 24, 0xFFFFFF);
    char shown[64];
    int al = (int)largo(addr), maxc = (CW - 62 - 104 - 12) / 8 - 1, st = al > maxc ? al - maxc : 0, o = 0;
    for (int i = st; addr[i] && o < 62; i++) shown[o++] = addr[i];
    if (!loading) shown[o++] = '_';
    shown[o] = 0;
    ventana_texto(v, 110, 14, shown, C_TEXT, 1);
    boton(CW - 54, 46, "Ir", hover == H_GO);
    /* barra de estado */
    ventana_rect(v, 0, CH - SB, CW, SB, C_BAR);
    const char *msg = status;
    if (hover_link >= 0) msg = hrefs[hover_link];
    char sm[40]; scopy(sm, msg, 40);
    ventana_texto(v, 8, CH - SB + 6, sm, 0xE8DEFF, 1);
    {
        int n = ntabs + (ntabs < MAX_TABS ? 1 : 0), x0 = CW - 26 * n - 4;
        ventana_rect(v, x0 - 34, CH - SB, CW - x0 + 34, SB, C_BAR);
        ventana_rect(v, x0 - 30, CH - SB + 2, 26, SB - 4, C_BTN);
        ventana_texto(v, x0 - 26, CH - SB + 6, "Gd", 0xFFFFFF, 1);
        for (int i = 0; i < n; i++) {
            char lb[2] = { (char)(i < ntabs ? '1' + i : '+'), 0 };
            ventana_rect(v, x0 + 26 * i + 1, CH - SB + 2, 24, SB - 4, i == curtab ? C_H1 : C_BTN);
            ventana_texto(v, x0 + 26 * i + 8, CH - SB + 6, lb, 0xFFFFFF, 1);
        }
    }
    ventana_mostrar(v);
}

/* ---- navegación ---- */
static void load(const char *target, int push)
{
    if (starts(target, "lirio-inseguro:")) { target += 15; insecure_next = 1; }
    if (push && url[0] && nhist < 16) { scopy(hist[nhist++], url, 200); }
    else if (push && url[0]) { for (int i = 1; i < 16; i++) scopy(hist[i - 1], hist[i], 200); scopy(hist[15], url, 200); }
    scopy(addr, target, sizeof(addr));
    alen = (int)largo(addr);
    fetch(target, 0);
    scopy(addr, url, sizeof(addr));
    alen = (int)largo(addr);
}

/* pestañas: cada una recuerda su dirección y su desplazamiento; al cambiar se vuelve a cargar la página */
static void go_home(void);
static void scroll_by(int d);
static void tab_save(void) { scopy(tab_url[curtab], url, 200); tab_scroll[curtab] = scroll; }
static void tab_switch(int i)
{
    if (i == curtab || i < 0 || i >= ntabs) return;
    tab_save();
    curtab = i;
    if (tab_url[i][0]) { char t[200]; scopy(t, tab_url[i], 200); int sc = tab_scroll[i]; load(t, 0); scroll = 0; scroll_by(sc); }
    else go_home();
}
static void tab_new(void)
{
    if (ntabs >= MAX_TABS) return;
    tab_save();
    curtab = ntabs++; tab_url[curtab][0] = 0; tab_scroll[curtab] = 0;
    go_home();
}
static int save_n;
static void guardar_pagina(void)
{
    if (!is_html_page || !html_len) { set_status("No hay pagina que guardar"); return; }
    char nm[40] = "/disco/pagina0.html";
    nm[13] = (char)('0' + (save_n % 10));
    int r = escribir_archivo(nm, resp + html_off, html_len);
    if (r == 0) { char m[60] = "Guardada en "; scopy(m + 12, nm, 40); set_status(m); save_n++; }
    else set_status("No se pudo guardar (hace falta un disco con formato)");
}
static int tab_at(int x, int y)          /* casilla de pestaña bajo (x, y): 0..n-1, n = "+", -1 nada */
{
    if (y < CH - SB) return -1;
    int n = ntabs + (ntabs < MAX_TABS ? 1 : 0);
    int x0 = CW - 26 * n - 4;
    if (x >= x0 - 30 && x < x0 - 4) return 100;
    if (x < x0 || x >= x0 + 26 * n) return -1;
    return (x - x0) / 26;
}

static void go_home(void)
{
    page_html(inicio);
    url[0] = 0;
    addr[0] = 0; alen = 0;
    set_status("Listo");
}

static void go_back(void)
{
    if (nhist > 0) {
        char t[200];
        scopy(t, hist[--nhist], 200);
        load(t, 0);
    } else go_home();
}

static void scroll_by(int d)
{
    int max = doc_h > VH ? doc_h - VH : 0;
    scroll += d;
    if (scroll > max) scroll = max;
    if (scroll < 0) scroll = 0;
}

#include "navjs.h"
static void js_page_start_fwd(void) { js_page_start(); }

static void tecla(u32 c)
{
    if (c == '\t' && nfields) {                                   /* Tab: siguiente campo visible */
        int k = focus;
        for (int n = 0; n < nfields; n++) {
            k = (k + 1) % nfields;
            if (fields[k].type != 3) { focus = k; break; }
        }
        return;
    }
    if (focus >= 0 && c != 0x100 && c != 0x101) {
        struct field *f = &fields[focus];
        int vl = (int)largo(f->value);
        if (c == '\n') { enviar_form(focus); return; }
        if (f->type == 2) return;
        if (c == '\b') {
            while (vl > 0 && (((u8)f->value[vl - 1]) & 0xC0) == 0x80) vl--;
            if (vl > 0) vl--;
            f->value[vl] = 0;
        } else if (c >= 32 && c < 256 && c != 127 && vl + 3 < (int)sizeof(f->value)) {
            put_latin1(f->value, &vl, (int)c);
            f->value[vl] = 0;
        }
        return;
    }
    if (c == 0x100) scroll_by(-32);
    else if (c == 0x101) scroll_by(32);
    else if (c == '\n') { if (alen) load(addr, 1); }
    else if (c == '\b') {
        while (alen > 0 && (((u8)addr[alen - 1]) & 0xC0) == 0x80) alen--;
        if (alen > 0) alen--;
        addr[alen] = 0;
    } else if (c >= 32 && c < 256 && c != 127) {
        if (alen + 2 < (int)sizeof(addr) - 1) {
            put_latin1(addr, &alen, (int)c);
            addr[alen] = 0;
        }
    }
}

static void clic(int x, int y)
{
    int t = target_at(x, y);
    int ta = tab_at(x, y);
    if (ta == 100) { guardar_pagina(); return; }
    if (ta >= 0) { if (ta >= ntabs) tab_new(); else tab_switch(ta); return; }
    if (t == H_BACK) go_back();
    else if (t == H_HOME) { if (url[0] && nhist < 16) scopy(hist[nhist++], url, 200); go_home(); }
    else if (t == H_GO) { if (alen) load(addr, 1); }
    else if (x >= VW && y >= TB && y < TB + VH) {
        int th = doc_h > VH ? VH * VH / doc_h : VH;
        if (th < 20) th = 20;
        int ty = TB + (doc_h > VH ? scroll * (VH - th) / (doc_h - VH) : 0);
        if (y < ty) scroll_by(-VH + 32); else if (y >= ty + th) scroll_by(VH - 32);
    } else if (field_at(x, y) >= 0) {
        int fi = field_at(x, y);
        if (fields[fi].type == 2) {
            focus = fi;
            int pv = fields[fi].hid >= 0 ? run_hid(fields[fi].hid) : 0;
            if (!pv && fields[fi].form != 255) enviar_form(fi);
        } else focus = fi;
    } else {
        focus = -1;
        int l = link_at(x, y);
        if (l >= 0) {
            char dest[200], hr[HREF_SZ];
            scopy(hr, hrefs[l], HREF_SZ);
            int pv = link_hid[l] >= 0 ? run_hid(link_hid[l]) : 0;
            const char *hash = 0;
            if (hr[0] == '#') hash = hr + 1;
            else {
                int hp = -1;
                for (int k = 0; hr[k]; k++) if (hr[k] == '#') { hp = k; break; }
                if (hp > 0 && !starts(hr, "javascript:")) { resolve(hr, dest); for (int k = 0; dest[k]; k++) if (dest[k] == '#') dest[k] = 0; if (seq(dest, url)) hash = hr + hp + 1; }
            }
            if (!pv && hash) {
                if (!*hash) scroll_by(-doc_h);
                for (int k = 0; k < nanch; k++) if (seq(anch_id[k], hash)) { scroll = 0; scroll_by(anch_y[k] < 0 ? 0 : anch_y[k]); break; }
            } else if (!pv && hr[0]) {
                if (starts(hr, "javascript:")) run_code(hr + 11);
                else { resolve(hr, dest); if (dest[0]) load(dest, 1); }
            }
        }
    }
}

__attribute__((section(".text.start"))) void _start(void)
{
    v = ventana_crear(CW, CH, "Navegador");
    if (v < 0) { texto("navegador: no pude abrir la ventana\n"); salir(1); }
    go_home();
    dibujar();

    struct evento e;
    for (;;) {
        int busy = timers_pending();
        int got = ventana_evento(v, &e, busy ? 0 : 1);
        if (got < 0) salir(0);
        if (got == 0) {                                      /* sin eventos: toca atender temporizadores */
            if (run_timers()) dibujar();
            dormir(1);
            continue;
        }
        do {
            if (e.tipo == 1) tecla(e.a);
            else if (e.tipo == 2) {
                int x = (int)e.a, y = (int)e.b;
                hover = target_at(x, y);
                hover_link = link_at(x, y);
                if (e.c && !pressed) clic(x, y);
                pressed = (int)e.c;
            }
        } while (ventana_evento(v, &e, 0) == 1);
        dibujar();
    }
}
