#include "lirio.h"
#define IMG_RAW_MAX (64u * 1024u)
#include "imagen.h"

/* Reproductor de vídeo simple: /disco/video.avi (AVI con fotogramas Motion-JPEG, hasta ~2,5 MB) y,
 * si existe, /disco/video.wav como sonido (se lanza a la vez que empieza el vídeo). Esc sale, Espacio reinicia. */
#define FILE_MAX (2560u * 1024u)
#define MAXW 480
#define MAXH 360
static u8 fich[FILE_MAX];
static u32 pix[MAXW * MAXH];

static u32 le32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }

__attribute__((section(".text.start")))
void _start(void)
{
    int n = leer_archivo_grande("/disco/video.avi", fich, FILE_MAX);
    if (n < 12) { texto("video: pon un AVI Motion-JPEG en /disco/video.avi\n"); salir(1); }
    if (!(fich[0] == 'R' && fich[8] == 'A' && fich[9] == 'V' && fich[10] == 'I')) { texto("video: no es un AVI\n"); salir(1); }
    u32 us = 40000, movi = 0, moviend = 0;
    for (u32 p = 12; p + 12 <= (u32)n;) {            /* busca avih y la lista movi */
        u32 sz = le32(fich + p + 4);
        if (fich[p] == 'L' && fich[p + 1] == 'I' && fich[p + 2] == 'S' && fich[p + 3] == 'T') {
            if (fich[p + 8] == 'm' && fich[p + 9] == 'o' && fich[p + 10] == 'v' && fich[p + 11] == 'i') {
                movi = p + 12; moviend = p + 8 + sz; break;
            }
            p += 12;                                   /* entra en la lista (hdrl) */
        } else {
            if (fich[p] == 'a' && fich[p + 1] == 'v' && fich[p + 2] == 'i' && fich[p + 3] == 'h') us = le32(fich + p + 8);
            p += 8 + sz + (sz & 1);
        }
    }
    if (!movi) { texto("video: AVI sin fotogramas\n"); salir(1); }
    if (moviend > (u32)n) moviend = (u32)n;
    if (us < 10000) us = 10000;
    u32 tick_fr = us / 10000;                          /* los ticks son de 10 ms */
    if (!tick_fr) tick_fr = 1;

    int v = -1;
    for (;;) {
        u32 p = movi;
        u32 t0 = ticks(), k = 0;
        sonido_wav("/disco/video.wav");
        while (p + 8 <= moviend) {
            u32 sz = le32(fich + p + 4);
            if (fich[p + 2] == 'd' && fich[p + 3] == 'c' && sz > 4 && p + 8 + sz <= moviend) {
                struct want wt = { MAXW, MAXH, 0 };
                int w, h;
                if (img_decode(fich + p + 8, sz, &wt, 0, pix, MAXW * MAXH, &w, &h) == IMG_OK) {
                    if (v < 0) { v = ventana_crear(w, h, "Video"); if (v < 0) salir(1); }
                    ventana_pixeles(v, 0, 0, w, h, pix);
                    ventana_mostrar(v);
                }
                k++;
                u32 due = t0 + k * tick_fr;
                struct evento e;
                while (v >= 0 && ventana_evento(v, &e, 0) == 1) if (e.tipo == 1 && e.a == 27) salir(0);
                if (v >= 0 && ventana_evento(v, &e, 0) < 0) salir(0);
                while ((int)(due - ticks()) > 0) dormir(1);
            }
            p += 8 + sz + (sz & 1);
        }
        struct evento e;                                /* fin: espera Esc o Espacio */
        for (;;) {
            if (v < 0 || ventana_evento(v, &e, 1) < 0) salir(0);
            if (e.tipo == 1 && e.a == 27) salir(0);
            if (e.tipo == 1 && e.a == ' ') break;
        }
    }
}
