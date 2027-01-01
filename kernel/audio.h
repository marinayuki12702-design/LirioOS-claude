#ifndef LIRIO_AUDIO_H
#define LIRIO_AUDIO_H
/* Sonido: controlador Intel AC'97 (el que emulan VirtualBox "ICH AC97" y QEMU "AC97").
 * Reproduce PCM de 16 bits estéreo a 48000 Hz por DMA con una lista de descriptores. */

typedef short s16;
static u16 ac_nam, ac_nabm;              /* puertos: mezclador y control de DMA */
static int ac_ok;
static u32 ac_buf, ac_bdl;               /* buffer de muestras y lista de descriptores (direcciones físicas) */
#define AC_BUF_BYTES (4u * 1024u * 1024u)
#define AC_RATE 48000

static void ac_nam_w(u32 r, u32 v) { outw((u16)(ac_nam + r), (u16)v); }
static u32 ac_nam_r(u32 r) { return inw((u16)(ac_nam + r)); }

static int audio_init(void)
{
    ac_ok = 0;
    for (u32 i = 0; i < pci_count; i++) {
        const struct pci_dev *d = &pci_list[i];
        if (d->cls != 4 || d->sub != 1 || d->vendor != 0x8086) continue;
        u32 b0 = pci_cfg_read(d->bus, d->dev, d->fn, 0x10), b1 = pci_cfg_read(d->bus, d->dev, d->fn, 0x14);
        if (!(b0 & 1) || !(b1 & 1)) continue;
        ac_nam = (u16)(b0 & 0xFFFC); ac_nabm = (u16)(b1 & 0xFFFC);
        u32 cmd = pci_cfg_read(d->bus, d->dev, d->fn, 4);
        pci_cfg_write(d->bus, d->dev, d->fn, 4, cmd | 5);              /* E/S y bus master */
        outl((u16)(ac_nabm + 0x2C), 2);                                /* sale del reset */
        for (volatile u32 w = 0; w < 2000000; w++) { if (inl((u16)(ac_nabm + 0x30)) & 0x100) break; }
        ac_nam_w(0x00, 0);                                             /* reset del códec */
        ac_nam_w(0x02, 0x0000); ac_nam_w(0x18, 0x0808);                /* volumen general y PCM al máximo (sin silencio) */
        if (ac_nam_r(0x28) & 1) { ac_nam_w(0x2A, 1); ac_nam_w(0x2C, AC_RATE); }   /* frecuencia variable: 48000 */
        ac_ok = 1;
        return 1;
    }
    return 0;
}

/* Reproduce 'frames' muestras estéreo de 16 bits (L,R,L,R...) a 48000 Hz. Devuelve los frames aceptados. */
static u32 audio_play(const s16 *pcm, u32 frames)
{
    if (!ac_ok) return 0;
    if (!ac_buf) { ac_buf = pmm_alloc_run(AC_BUF_BYTES / PAGE_SIZE); ac_bdl = pmm_alloc_page(); }
    if (!ac_buf || !ac_bdl) return 0;
    outb((u16)(ac_nabm + 0x1B), 0x02);                                 /* detiene y reinicia el canal de salida */
    for (volatile u32 w = 0; w < 100000; w++) { if (!(inb((u16)(ac_nabm + 0x1B)) & 2)) break; }
    u32 words = frames * 2;
    if (words * 2 > AC_BUF_BYTES) { words = AC_BUF_BYTES / 2; frames = words / 2; }
    s16 *dst = (s16 *)ac_buf;
    for (u32 i = 0; i < words; i++) dst[i] = pcm[i];
    u32 *bdl = (u32 *)ac_bdl, n = 0, left = words, off = 0;
    while (left && n < 32) {
        u32 c = left > 65534 ? 65534 : left;
        bdl[n * 2] = ac_buf + off * 2;
        bdl[n * 2 + 1] = c | ((u32)(left == c ? 0xC000u : 0u) << 16);   /* última: interrupción y parar */
        left -= c; off += c; n++;
    }
    outl((u16)(ac_nabm + 0x10), ac_bdl);
    outb((u16)(ac_nabm + 0x15), (u8)(n - 1));
    outw((u16)(ac_nabm + 0x16), 0x1C);
    outb((u16)(ac_nabm + 0x1B), 0x01);                                 /* en marcha */
    return frames;
}

__attribute__((unused)) static int audio_busy(void) { return ac_ok && !(inw((u16)(ac_nabm + 0x16)) & 1) && (inb((u16)(ac_nabm + 0x1B)) & 1); }

/* seno aproximado (parábola) de fase 0..65535 -> -32767..32767 */
static s16 audio_sin(u32 ph)
{
    int x = (int)(ph & 0xFFFF);
    int neg = x >= 32768;
    if (neg) x -= 32768;
    int y = x * (32768 - x) / 8192;                                  /* 0..32768 */
    if (y > 32767) y = 32767;
    return (s16)(neg ? -y : y);
}

/* ---- Sonido en flujo: anillo de 32 trozos de 16 KiB que el programa va rellenando (48000 Hz, estéreo, 16 bits) ---- */
#define AS_SLOTS 32
#define AS_WORDS 8192                                   /* muestras (16 bits) por trozo: 85 ms */
static int as_on;
static u32 as_w, as_off;                                /* trozo que se está rellenando y palabras ya escritas en él */
static u32 as_done;                                     /* trozos completos entregados desde el arranque */

static void audio_stream_stop(void)
{
    if (!ac_ok) return;
    outb((u16)(ac_nabm + 0x1B), 0x02);
    for (volatile u32 w = 0; w < 100000; w++) { if (!(inb((u16)(ac_nabm + 0x1B)) & 2)) break; }
    as_on = 0; as_w = 0; as_off = 0; as_done = 0;
}

static int audio_stream_start(void)
{
    if (!ac_ok) return 0;
    if (!ac_buf) { ac_buf = pmm_alloc_run(AC_BUF_BYTES / PAGE_SIZE); ac_bdl = pmm_alloc_page(); }
    if (!ac_buf || !ac_bdl) return 0;
    audio_stream_stop();
    u32 *bdl = (u32 *)ac_bdl;
    for (u32 i = 0; i < AS_SLOTS; i++) { bdl[i * 2] = ac_buf + i * AS_WORDS * 2; bdl[i * 2 + 1] = AS_WORDS; }
    outl((u16)(ac_nabm + 0x10), ac_bdl);
    as_on = 1;
    return 1;
}

static void audio_stream_kick(void)
{
    if (as_done < 4) return;                                           /* primero se acumula un poco para no cortar */
    outb((u16)(ac_nabm + 0x15), (u8)((as_w + AS_SLOTS - 1) % AS_SLOTS));   /* último trozo válido */
    if (as_done == 4 || (inw((u16)(ac_nabm + 0x16)) & 1)) {            /* arranca o se reanuda tras vaciarse */
        outw((u16)(ac_nabm + 0x16), 0x1C);
        outb((u16)(ac_nabm + 0x1B), 0x01);
    }
}

/* Añade frames estéreo; devuelve cuántos ha aceptado (si el anillo está lleno, menos o 0: volver a intentar luego) */
static u32 audio_stream_push(const s16 *pcm, u32 frames)
{
    if (!ac_ok) return 0;
    if (!as_on && !audio_stream_start()) return 0;
    s16 *ring = (s16 *)ac_buf;
    u32 civ = (as_done >= 4) ? inb((u16)(ac_nabm + 0x14)) : 0, taken = 0;
    while (taken < frames) {
        if (as_off == 0 && ((as_w + 1) % AS_SLOTS) == civ && as_done >= 4) break;      /* no hay trozo libre */
        if (as_off == 0 && as_done < 4 && as_done >= AS_SLOTS - 1) break;
        u32 room = (AS_WORDS - as_off) / 2, n = frames - taken < room ? frames - taken : room;
        s16 *d = ring + as_w * AS_WORDS + as_off;
        for (u32 i = 0; i < n * 2; i++) d[i] = pcm[taken * 2 + i];
        as_off += n * 2; taken += n;
        if (as_off == AS_WORDS) { as_off = 0; as_w = (as_w + 1) % AS_SLOTS; as_done++; audio_stream_kick(); }
    }
    return taken;
}

/* Fin del flujo: completa con silencio el trozo a medias para que suene todo */
static void audio_stream_end(void)
{
    if (!ac_ok || !as_on) return;
    if (as_off) {
        s16 *d = (s16 *)ac_buf + as_w * AS_WORDS;
        for (u32 i = as_off; i < AS_WORDS; i++) d[i] = 0;
        as_off = 0; as_w = (as_w + 1) % AS_SLOTS; as_done++;
    }
    if (as_done < 4) as_done = 4;
    audio_stream_kick();
}
#endif
