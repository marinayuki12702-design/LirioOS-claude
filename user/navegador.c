#include "lirio.h"
#include "imagen.h"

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
#define PIC_POOL  300000            /* píxeles reservados para todas las imágenes de la página */
#define IMG_DL    400000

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

/* ---- composición del texto ---- */
static int cx, cy, lh, line_has, need_space, pending_gap;
static int left = 12, right = VW - 12;
static int hscale = 1, in_pre, emph, in_title, cur_link = -1;
static u32 hcolor;

static void reset_layout(void)
{
    nit = 0; pool_n = 0; nlinks = 0; title[0] = 0; full = 0;
    cx = left; cy = 8; lh = 0; line_has = 0; need_space = 0; pending_gap = 0;
    hscale = 1; hcolor = 0; emph = 0; in_pre = 0; in_title = 0; cur_link = -1; pic_seq = 0;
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

static u32 cur_color(void)
{
    if (cur_link >= 0) return C_LINK;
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

static void pic_size(int p, int *w, int *h)
{
    if (pics[p].state == 1) { *w = pics[p].dw; *h = pics[p].dh; return; }
    *w = pics[p].pw ? pics[p].pw : 120;
    *h = pics[p].ph ? pics[p].ph : (pics[p].pw ? pics[p].pw * 3 / 4 : 60);
    if (*w > right - left) *w = right - left;
    if (*h > 400) *h = 400;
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

    if (seq(name, "h1")) {
        if (!closing) { block_break(12); hscale = 2; hcolor = C_H1; } else { hscale = 1; hcolor = 0; block_break(8); }
    } else if (seq(name, "h2") || seq(name, "h3") || seq(name, "h4")) {
        if (!closing) { block_break(10); hcolor = name[1] == '2' ? C_H2 : C_EMPH; } else { hcolor = 0; block_break(6); }
    } else if (seq(name, "p") || seq(name, "ul") || seq(name, "ol") || seq(name, "blockquote") || seq(name, "table") || seq(name, "form")) {
        block_break(8);
    } else if (seq(name, "div") || seq(name, "tr") || seq(name, "section") || seq(name, "article") || seq(name, "header") ||
               seq(name, "footer") || seq(name, "nav") || seq(name, "main") || seq(name, "dl") || seq(name, "dt") || seq(name, "dd")) {
        block_break(0);
    } else if (seq(name, "br")) {
        if (line_has) newline(); else { cy += 16; }
    } else if (seq(name, "li")) {
        if (!closing) { block_break(2); add_word("*", 1); need_space = 1; }
    } else if (seq(name, "hr")) {
        add_rule();
    } else if (seq(name, "td") || seq(name, "th")) {
        if (!closing) need_space = 1;
    } else if (seq(name, "a")) {
        if (!closing) {
            char h[HREF_SZ];
            if (attr(t, tn, "href", h, HREF_SZ) && nlinks < MAX_LINKS) { scopy(hrefs[nlinks], h, HREF_SZ); cur_link = nlinks++; }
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
                i = k;
                continue;
            }
            tag(t, tn);
            i = j + 1;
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
    npics = 0; pic_used = 0; is_html_page = 0;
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
        if (img_decode(imgdl + info[1], (u32)r - info[1], &wt, C_PAGE, dst, PIC_POOL - pic_used, &dw, &dh) != IMG_OK) return 0;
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
    int r = sys5(18, (u32)full_url, (u32)resp, RESP_SZ, (u32)info, 0);
    loading = 0;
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
        if (!has_html && !has_text) { show_error("Este tipo de archivo no se puede mostrar."); return; }
    }
    npics = 0; pic_used = 0;
    reset_layout();
    scroll = 0; hover_link = -1;
    is_html_page = html; html_off = body_off; html_len = (u32)r - body_off;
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
    if (cifrado) { const char *t3 = " - cifrado, sin verificar el certificado"; for (u32 i = 0; t3[i]; i++) st[q++] = t3[i]; }
    if (full) { const char *t2 = " - página recortada"; for (u32 i = 0; t2[i]; i++) st[q++] = t2[i]; }
    st[q] = 0;
    set_status(st);
    if (is_html_page && npics) { dibujar(); load_images(st); }
}

/* ---- dibujo ---- */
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

static void dibujar(void)
{
    ventana_rect(v, 0, TB, VW, VH, C_PAGE);
    for (int i = 0; i < nit; i++) {
        struct item *t = &it[i];
        int sy = t->y - scroll + TB;
        if (sy + 8 * t->scale < TB || sy >= TB + VH) continue;
        if (!t->scale) {                                                  /* imagen */
            int pw, ph;
            struct pic *pc = &pics[t->off];
            pic_size(t->off, &pw, &ph);
            if (sy + ph < TB || sy >= TB + VH) continue;
            if (pc->state == 1) ventana_pixeles(v, t->x, sy, pw, ph, pc->px);
            else {
                ventana_rect(v, t->x, sy, pw, ph, C_SOFT);
                ventana_rect(v, t->x + 1, sy + 1, pw - 2, ph - 2, C_PAGE);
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
    ventana_texto(v, 8, CH - SB + 6, msg, 0xE8DEFF, 1);
    ventana_mostrar(v);
}

/* ---- navegación ---- */
static void load(const char *target, int push)
{
    if (push && url[0] && nhist < 16) { scopy(hist[nhist++], url, 200); }
    else if (push && url[0]) { for (int i = 1; i < 16; i++) scopy(hist[i - 1], hist[i], 200); scopy(hist[15], url, 200); }
    scopy(addr, target, sizeof(addr));
    alen = (int)largo(addr);
    fetch(target, 0);
    scopy(addr, url, sizeof(addr));
    alen = (int)largo(addr);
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

static void tecla(u32 c)
{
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
    if (t == H_BACK) go_back();
    else if (t == H_HOME) { if (url[0] && nhist < 16) scopy(hist[nhist++], url, 200); go_home(); }
    else if (t == H_GO) { if (alen) load(addr, 1); }
    else if (x >= VW && y >= TB && y < TB + VH) {
        int th = doc_h > VH ? VH * VH / doc_h : VH;
        if (th < 20) th = 20;
        int ty = TB + (doc_h > VH ? scroll * (VH - th) / (doc_h - VH) : 0);
        if (y < ty) scroll_by(-VH + 32); else if (y >= ty + th) scroll_by(VH - 32);
    } else {
        int l = link_at(x, y);
        if (l >= 0) {
            char dest[200];
            resolve(hrefs[l], dest);
            if (dest[0]) load(dest, 1);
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
        if (ventana_evento(v, &e, 1) < 0) salir(0);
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
