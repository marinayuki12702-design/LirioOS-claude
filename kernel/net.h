/* Red de LirioOS: PCI, tarjeta Intel e1000, Ethernet, ARP, IPv4, ICMP (ping), UDP, DHCP y DNS.
 *
 * Todo va por sondeo (sin interrupciones de la tarjeta): net_poll() recoge lo que haya llegado.
 * Los manejadores de paquetes nunca esperan; solo las órdenes del usuario (ping, resolver, dhcp) bloquean,
 * y mientras esperan siguen llamando a net_poll().
 * La tarjeta se enlaza mediante dos funciones (nic_send_fn / nic_poll_fn) para poder simularla en las pruebas. */

#ifndef LIRIO_NET_H
#define LIRIO_NET_H

static int (*nic_send_fn)(const u8 *frame, u32 len);
static u32 (*nic_poll_fn)(u8 *buf, u32 max);
static u8 nic_mac[6];
static const char *nic_name = "ninguna";

static u32 my_ip, my_mask, my_gw, my_dns;          /* 10.0.2.15 = 0x0A00020F */
static u32 net_rx_count, net_tx_count;

static u16 be16(const u8 *p) { return (u16)((p[0] << 8) | p[1]); }
static u32 be32(const u8 *p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }
static void pu16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void pu32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static void net_copy(void *d, const void *s, u32 n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; }
static void net_zero(void *d, u32 n) { u8 *a = d; while (n--) *a++ = 0; }
static int net_same(const u8 *a, const u8 *b, u32 n) { while (n--) if (*a++ != *b++) return 0; return 1; }

/* ---------- PCI ---------- */

struct pci_dev { u8 bus, dev, fn, cls, sub; u16 vendor, device; };
#define PCI_MAX 32
static struct pci_dev pci_list[PCI_MAX];
static u32 pci_count;

static u32 pci_cfg_read(u32 bus, u32 dev, u32 fn, u32 off)
{
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    return inl(0xCFC);
}

static void pci_cfg_write(u32 bus, u32 dev, u32 fn, u32 off, u32 v)
{
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    outl(0xCFC, v);
}

static void pci_scan(void)
{
    pci_count = 0;
    for (u32 bus = 0; bus < 8; bus++)
        for (u32 dev = 0; dev < 32; dev++) {
            u32 id = pci_cfg_read(bus, dev, 0, 0);
            if ((id & 0xFFFF) == 0xFFFF) continue;
            u32 nf = (pci_cfg_read(bus, dev, 0, 0x0C) >> 16) & 0x80 ? 8 : 1;
            for (u32 fn = 0; fn < nf && pci_count < PCI_MAX; fn++) {
                id = pci_cfg_read(bus, dev, fn, 0);
                if ((id & 0xFFFF) == 0xFFFF) continue;
                u32 cl = pci_cfg_read(bus, dev, fn, 8);
                struct pci_dev *d = &pci_list[pci_count++];
                d->bus = (u8)bus; d->dev = (u8)dev; d->fn = (u8)fn;
                d->vendor = (u16)id; d->device = (u16)(id >> 16);
                d->cls = (u8)(cl >> 24); d->sub = (u8)(cl >> 16);
            }
        }
}

/* ---------- Tarjeta Intel e1000 (82540EM y parecidas) ---------- */

#define E1000_CTRL   (0x0000 / 4)
#define E1000_STATUS (0x0008 / 4)
#define E1000_IMC    (0x00D8 / 4)
#define E1000_RCTL   (0x0100 / 4)
#define E1000_TCTL   (0x0400 / 4)
#define E1000_TIPG   (0x0410 / 4)
#define E1000_RDBAL  (0x2800 / 4)
#define E1000_RDBAH  (0x2804 / 4)
#define E1000_RDLEN  (0x2808 / 4)
#define E1000_RDH    (0x2810 / 4)
#define E1000_RDT    (0x2818 / 4)
#define E1000_TDBAL  (0x3800 / 4)
#define E1000_TDBAH  (0x3804 / 4)
#define E1000_TDLEN  (0x3808 / 4)
#define E1000_TDH    (0x3810 / 4)
#define E1000_TDT    (0x3818 / 4)
#define E1000_MTA    (0x5200 / 4)
#define E1000_RAL    (0x5400 / 4)
#define E1000_RAH    (0x5404 / 4)

#define RX_N 32
#define TX_N 8
#define BUF_SZ 2048

struct e1000_rx { u32 addr_lo, addr_hi; u16 length, csum; u8 status, errors; u16 special; };
struct e1000_tx { u32 addr_lo, addr_hi; u16 length; u8 cso, cmd, status, css; u16 special; };

static volatile u32 *e1k;
static volatile struct e1000_rx *rx_ring;
static volatile struct e1000_tx *tx_ring;
static u8 *rx_bufs, *tx_bufs;
static u32 rx_cur, tx_cur;

static int e1000_send(const u8 *f, u32 len)
{
    if (len > BUF_SZ) return 0;
    volatile struct e1000_tx *d = &tx_ring[tx_cur];
    u32 t0 = ticks;
    while (!(d->status & 1)) if ((s32)(ticks - t0) > 50) return 0;     /* el hueco sigue ocupado */
    net_copy(tx_bufs + tx_cur * BUF_SZ, f, len);
    d->length = (u16)len;
    d->cmd = 0x0B;                                  /* fin de paquete, CRC, informar al terminar */
    d->status = 0;
    tx_cur = (tx_cur + 1) % TX_N;
    __asm__ volatile ("" ::: "memory");
    e1k[E1000_TDT] = tx_cur;
    return 1;
}

static u32 e1000_poll(u8 *buf, u32 max)
{
    volatile struct e1000_rx *d = &rx_ring[rx_cur];
    if (!(d->status & 1)) return 0;
    u32 n = d->length;
    if (n > max || (d->errors & 0xFF)) n = 0;
    else net_copy(buf, rx_bufs + rx_cur * BUF_SZ, n);
    d->status = 0;
    e1k[E1000_RDT] = rx_cur;
    rx_cur = (rx_cur + 1) % RX_N;
    return n ? n : 1;                               /* 1 = paquete descartado (demasiado corto para nada) */
}

static int e1000_init(void)
{
    struct pci_dev *nic = 0;
    for (u32 i = 0; i < pci_count && !nic; i++) {
        u16 v = pci_list[i].vendor, d = pci_list[i].device;
        if (v == 0x8086 && (d == 0x100E || d == 0x100F || d == 0x1004 || d == 0x100C)) nic = &pci_list[i];
    }
    if (!nic) return 0;

    u32 cmd = pci_cfg_read(nic->bus, nic->dev, nic->fn, 4);
    pci_cfg_write(nic->bus, nic->dev, nic->fn, 4, cmd | 6);              /* memoria + maestro del bus */
    u32 bar = pci_cfg_read(nic->bus, nic->dev, nic->fn, 0x10);
    if (bar & 1) return 0;
    bar &= ~0xFu;
    net_map_mmio(bar);
    e1k = (volatile u32 *)bar;

    e1k[E1000_IMC] = 0xFFFFFFFFu;
    e1k[E1000_CTRL] |= 1u << 26;                                       /* reinicio */
    for (u32 i = 0; i < 100000 && (e1k[E1000_CTRL] & (1u << 26)); i++) { }
    e1k[E1000_IMC] = 0xFFFFFFFFu;
    e1k[E1000_CTRL] |= 0x40 | 0x20;                                    /* enlace arriba, autodetección de velocidad */

    u32 ral = e1k[E1000_RAL], rah = e1k[E1000_RAH];
    if (ral == 0 && (rah & 0xFFFF) == 0) { ral = 0x12005452u; rah = 0x5634; }
    nic_mac[0] = (u8)ral; nic_mac[1] = (u8)(ral >> 8); nic_mac[2] = (u8)(ral >> 16); nic_mac[3] = (u8)(ral >> 24);
    nic_mac[4] = (u8)rah; nic_mac[5] = (u8)(rah >> 8);
    e1k[E1000_RAL] = ral;
    e1k[E1000_RAH] = (rah & 0xFFFF) | 0x80000000u;
    for (u32 i = 0; i < 128; i++) e1k[E1000_MTA + i] = 0;

    u32 rp = pmm_alloc_page(), tp = pmm_alloc_page();
    u32 rb = pmm_alloc_run(RX_N * BUF_SZ / 4096), tb = pmm_alloc_run(TX_N * BUF_SZ / 4096);
    if (!rp || !tp || !rb || !tb) return 0;
    rx_ring = (volatile struct e1000_rx *)rp; tx_ring = (volatile struct e1000_tx *)tp;
    rx_bufs = (u8 *)rb; tx_bufs = (u8 *)tb;
    net_zero((void *)rp, 4096); net_zero((void *)tp, 4096);
    for (u32 i = 0; i < RX_N; i++) rx_ring[i].addr_lo = rb + i * BUF_SZ;
    for (u32 i = 0; i < TX_N; i++) { tx_ring[i].addr_lo = tb + i * BUF_SZ; tx_ring[i].status = 1; }

    e1k[E1000_RDBAL] = rp; e1k[E1000_RDBAH] = 0;
    e1k[E1000_RDLEN] = RX_N * 16;
    e1k[E1000_RDH] = 0; e1k[E1000_RDT] = RX_N - 1;
    e1k[E1000_RCTL] = (1u << 1) | (1u << 15) | (1u << 26);             /* activa, difusión, sin CRC */
    e1k[E1000_TDBAL] = tp; e1k[E1000_TDBAH] = 0;
    e1k[E1000_TDLEN] = TX_N * 16;
    e1k[E1000_TDH] = 0; e1k[E1000_TDT] = 0;
    e1k[E1000_TIPG] = 0x0060200A;
    e1k[E1000_TCTL] = (1u << 1) | (1u << 3) | (0x10u << 4) | (0x40u << 12);
    rx_cur = tx_cur = 0;

    nic_send_fn = e1000_send;
    nic_poll_fn = e1000_poll;
    nic_name = "Intel e1000";
    return 1;
}

/* ---------- Espera ---------- */

static void net_poll(void);

static void net_spin(void)
{
#ifdef LIRIO_HOST
    ticks++;
#else
    if (cur_t) {                                    /* dentro de una llamada de un programa: se duerme un tic */
        proc_cur->wake = ticks + 1;
        proc_cur->state = T_SLEEP;
        schedule();
    } else {
        gui_tick();
        sched_idle();
    }
#endif
}

static int net_late(u32 deadline) { return (s32)(ticks - deadline) >= 0; }

/* ---------- Ethernet, ARP ---------- */

static const u8 mac_bcast[6] = { 255, 255, 255, 255, 255, 255 };
static u8 txf[1600];

static int eth_send(const u8 *dst, u32 type, const u8 *payload, u32 len)
{
    if (!nic_send_fn || len > 1500) return 0;
    net_copy(txf, dst, 6);
    net_copy(txf + 6, nic_mac, 6);
    pu16(txf + 12, type);
    net_copy(txf + 14, payload, len);
    u32 total = 14 + len;
    while (total < 60) txf[total++] = 0;
    net_tx_count++;
    return nic_send_fn(txf, total);
}

#define ARP_N 8
static struct { u32 ip; u8 mac[6]; } arp_cache[ARP_N];
static u32 arp_next;

static const u8 *arp_lookup(u32 ip)
{
    for (u32 i = 0; i < ARP_N; i++) if (arp_cache[i].ip == ip) return arp_cache[i].mac;
    return 0;
}

static void arp_put(u32 ip, const u8 *mac)
{
    for (u32 i = 0; i < ARP_N; i++)
        if (arp_cache[i].ip == ip) { net_copy(arp_cache[i].mac, mac, 6); return; }
    arp_cache[arp_next].ip = ip;
    net_copy(arp_cache[arp_next].mac, mac, 6);
    arp_next = (arp_next + 1) % ARP_N;
}

static void arp_send(u32 op, const u8 *tmac, u32 tip, const u8 *dmac)
{
    u8 p[28];
    pu16(p, 1); pu16(p + 2, 0x0800); p[4] = 6; p[5] = 4; pu16(p + 6, op);
    net_copy(p + 8, nic_mac, 6); pu32(p + 14, my_ip);
    if (tmac) net_copy(p + 18, tmac, 6); else net_zero(p + 18, 6);
    pu32(p + 24, tip);
    eth_send(dmac, 0x0806, p, 28);
}

static int arp_resolve(u32 ip, u8 *mac)
{
    for (u32 tries = 0; tries < 3; tries++) {
        const u8 *m = arp_lookup(ip);
        if (m) { net_copy(mac, m, 6); return 1; }
        arp_send(1, 0, ip, mac_bcast);
        u32 deadline = ticks + 100;
        while (!net_late(deadline) && !arp_lookup(ip)) { net_poll(); if (!arp_lookup(ip)) net_spin(); }
    }
    const u8 *m = arp_lookup(ip);
    if (m) { net_copy(mac, m, 6); return 1; }
    return 0;
}

/* ---------- IPv4 ---------- */

static u16 ip_csum(const u8 *p, u32 n)
{
    u32 s = 0;
    for (; n > 1; n -= 2, p += 2) s += be16(p);
    if (n) s += (u32)p[0] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (u16)~s;
}

static u8 ipbuf[1500];
static u16 ip_id;

static int ip_send_raw(u32 src, u32 dst, u8 proto, const u8 *p, u32 n, const u8 *dmac)
{
    if (n > 1480) return 0;
    ipbuf[0] = 0x45; ipbuf[1] = 0;
    pu16(ipbuf + 2, 20 + n); pu16(ipbuf + 4, ++ip_id); pu16(ipbuf + 6, 0);
    ipbuf[8] = 64; ipbuf[9] = proto; pu16(ipbuf + 10, 0);
    pu32(ipbuf + 12, src); pu32(ipbuf + 16, dst);
    pu16(ipbuf + 10, ip_csum(ipbuf, 20));
    net_copy(ipbuf + 20, p, n);
    return eth_send(dmac, 0x0800, ipbuf, 20 + n);
}

static int ip_send(u32 dst, u8 proto, const u8 *p, u32 n)
{
    u8 mac[6];
    if (!my_ip) return 0;
    if (dst == 0xFFFFFFFFu || dst == (my_ip | ~my_mask)) net_copy(mac, mac_bcast, 6);
    else {
        u32 hop = ((dst ^ my_ip) & my_mask) == 0 ? dst : my_gw;
        if (!hop || !arp_resolve(hop, mac)) return 0;
    }
    return ip_send_raw(my_ip, dst, proto, p, n, mac);
}

/* ---------- UDP: una sola ranura de recepción ---------- */

static u8 udpbuf[1480];
static volatile u16 udp_wait_port;
static volatile int udp_got;
static u8 udp_data[600];
static u32 udp_len, udp_from_ip;
static u16 udp_from_port;

static u32 udp_build(u32 sport, u32 dport, const u8 *d, u32 n)
{
    pu16(udpbuf, sport); pu16(udpbuf + 2, dport); pu16(udpbuf + 4, 8 + n); pu16(udpbuf + 6, 0);
    net_copy(udpbuf + 8, d, n);
    return 8 + n;
}

static int udp_send(u32 dst, u32 sport, u32 dport, const u8 *d, u32 n)
{
    if (n > 1400) return 0;
    u32 l = udp_build(sport, dport, d, n);
    return ip_send(dst, 17, udpbuf, l);
}

/* Espera un datagrama para 'port'. Con 1 hay uno en udp_data; hay que poner udp_got = 0 para esperar otro. */
static int udp_recv(u32 port, u32 deadline)
{
    udp_wait_port = (u16)port;
    while (!udp_got && !net_late(deadline)) { net_poll(); if (!udp_got) net_spin(); }
    return udp_got;
}

/* ---------- ICMP (ping) ---------- */

static volatile int icmp_got;
static u16 icmp_wait_id, icmp_wait_seq;
static u8 icmp_tmp[1500];

/* ---------- TCP: un cliente, una conexión a la vez ----------
 * Envío por tramos con espera de confirmación (y reenvío); recepción solo en orden (lo que llega fuera
 * de orden se descarta y la otra parte lo reenvía). Basta para HTTP sencillo. */

#define TRX_SIZE 16384
enum { TCP_CLOSED, TCP_SYN, TCP_EST, TCP_FIN };

static struct {
    u8 state; u8 peer_fin, fin_acked, reset;
    u32 rip; u16 lport, rport;
    u32 snd_una, snd_nxt, rcv_nxt;
} tcp;
static u8 trx[TRX_SIZE];
static u32 trx_head, trx_n;
static u16 tcp_next_port = 50000;

static u16 tcp_csum(u32 src, u32 dst, const u8 *seg, u32 n)
{
    u32 s = (src >> 16) + (src & 0xFFFF) + (dst >> 16) + (dst & 0xFFFF) + 6 + n;
    const u8 *p = seg;
    u32 k = n;
    for (; k > 1; k -= 2, p += 2) s += be16(p);
    if (k) s += (u32)p[0] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (u16)~s;
}

static u8 tcpbuf[1480];

static int tcp_emit(u32 seq, u32 flags, const u8 *data, u32 n, int with_mss)
{
    u32 hl = with_mss ? 24 : 20;
    if (hl + n > sizeof(tcpbuf)) return 0;
    pu16(tcpbuf, tcp.lport); pu16(tcpbuf + 2, tcp.rport);
    pu32(tcpbuf + 4, seq); pu32(tcpbuf + 8, flags & 0x10 ? tcp.rcv_nxt : 0);
    tcpbuf[12] = (u8)((hl / 4) << 4); tcpbuf[13] = (u8)flags;
    pu16(tcpbuf + 14, TRX_SIZE - trx_n);
    pu16(tcpbuf + 16, 0); pu16(tcpbuf + 18, 0);
    if (with_mss) { tcpbuf[20] = 2; tcpbuf[21] = 4; pu16(tcpbuf + 22, 1460); }
    net_copy(tcpbuf + hl, data, n);
    pu16(tcpbuf + 16, tcp_csum(my_ip, tcp.rip, tcpbuf, hl + n));
    return ip_send(tcp.rip, 6, tcpbuf, hl + n);
}

static void tcp_ack(void) { tcp_emit(tcp.snd_nxt, 0x10, 0, 0, 0); }

static void tcp_rx(u32 src, const u8 *pl, u32 pn)
{
    if (pn < 20 || tcp.state == TCP_CLOSED) return;
    if (src != tcp.rip || be16(pl) != tcp.rport || be16(pl + 2) != tcp.lport) return;
    if (tcp_csum(src, my_ip, pl, pn) != 0) return;
    u32 seq = be32(pl + 4), ack = be32(pl + 8), off = (u32)(pl[12] >> 4) * 4, fl = pl[13];
    if (off < 20 || off > pn) return;
    u32 dlen = pn - off;

    if (fl & 4) { tcp.reset = 1; tcp.state = TCP_CLOSED; return; }
    if (tcp.state == TCP_SYN) {
        if ((fl & 0x12) == 0x12 && ack == tcp.snd_nxt) {
            tcp.rcv_nxt = seq + 1; tcp.snd_una = ack; tcp.state = TCP_EST;
            tcp_ack();
        }
        return;
    }
    if (fl & 0x10) {
        if ((s32)(ack - tcp.snd_una) > 0 && (s32)(ack - tcp.snd_nxt) <= 0) tcp.snd_una = ack;
        if (tcp.state == TCP_FIN && tcp.snd_una == tcp.snd_nxt) tcp.fin_acked = 1;
    }
    if (dlen) {
        if (seq == tcp.rcv_nxt) {
            u32 n = TRX_SIZE - trx_n;
            if (n > dlen) n = dlen;
            for (u32 i = 0; i < n; i++) trx[(trx_head + trx_n + i) % TRX_SIZE] = pl[off + i];
            trx_n += n;
            tcp.rcv_nxt += n;
        }
        tcp_ack();
    }
    if (fl & 1) {
        if (!tcp.peer_fin && seq + dlen == tcp.rcv_nxt) { tcp.peer_fin = 1; tcp.rcv_nxt++; tcp_ack(); }
        else if (tcp.peer_fin) tcp_ack();
    }
}

static int tcp_connect(u32 ip, u32 port)
{
    if (!my_ip) return 0;
    net_zero(&tcp, sizeof(tcp));
    trx_head = trx_n = 0;
    tcp.rip = ip; tcp.rport = (u16)port;
    tcp.lport = tcp_next_port++;
    if (tcp_next_port > 60000) tcp_next_port = 50000;
    u32 iss = ticks * 7919u + 0x1000;
    tcp.snd_una = iss; tcp.snd_nxt = iss + 1;
    tcp.state = TCP_SYN;
    for (u32 tries = 0; tries < 4 && tcp.state == TCP_SYN; tries++) {
        tcp_emit(iss, 0x02, 0, 0, 1);
        u32 deadline = ticks + 100;
        while (tcp.state == TCP_SYN && !net_late(deadline)) { net_poll(); if (tcp.state == TCP_SYN) net_spin(); }
    }
    if (tcp.state == TCP_EST) return 1;
    tcp.state = TCP_CLOSED;
    return 0;
}

static int tcp_write(const u8 *d, u32 n)
{
    for (u32 off = 0; off < n;) {
        u32 chunk = n - off > 1000 ? 1000 : n - off;
        u32 seq = tcp.snd_nxt;
        tcp.snd_nxt += chunk;
        for (u32 tries = 0; tries < 6 && tcp.snd_una != tcp.snd_nxt; tries++) {
            if (tcp.state != TCP_EST) return 0;
            tcp_emit(seq, 0x18, d + off, chunk, 0);
            u32 deadline = ticks + 60;
            while (tcp.snd_una != tcp.snd_nxt && tcp.state == TCP_EST && !net_late(deadline)) { net_poll(); net_spin(); }
        }
        if (tcp.snd_una != tcp.snd_nxt) return 0;
        off += chunk;
    }
    return 1;
}

/* Lee datos: >0 bytes leídos, 0 la otra parte ha cerrado, -1 se acabó el tiempo o la conexión se cayó */
static int tcp_read(u8 *buf, u32 max, u32 timeout)
{
    u32 deadline = ticks + timeout;
    while (!trx_n && !tcp.peer_fin && tcp.state != TCP_CLOSED) {
        if (net_late(deadline)) return -1;
        net_poll();
        if (!trx_n && !tcp.peer_fin) net_spin();
    }
    if (!trx_n) return tcp.peer_fin ? 0 : -1;
    u32 before = trx_n, n = before < max ? before : max;
    for (u32 i = 0; i < n; i++) buf[i] = trx[(trx_head + i) % TRX_SIZE];
    trx_head = (trx_head + n) % TRX_SIZE;
    trx_n -= n;
    if (TRX_SIZE - before < 3000 && tcp.state == TCP_EST) tcp_ack();       /* aviso de que hay hueco otra vez */
    return (int)n;
}

static void tcp_close(void)
{
    if (tcp.state == TCP_EST) {
        tcp_emit(tcp.snd_nxt, 0x11, 0, 0, 0);
        tcp.snd_nxt++;
        tcp.state = TCP_FIN;
        u32 deadline = ticks + 100;
        while (!tcp.fin_acked && !net_late(deadline) && tcp.state == TCP_FIN) { net_poll(); net_spin(); }
    }
    tcp.state = TCP_CLOSED;
}

/* ---------- Recepción ---------- */

static void net_rx_ip(const u8 *f, u32 len)
{
    const u8 *ip = f + 14;
    if (len < 34 || (ip[0] >> 4) != 4) return;
    u32 ihl = (u32)(ip[0] & 15) * 4, tot = be16(ip + 2);
    if (ihl < 20 || tot < ihl || 14 + tot > len) return;
    if (be16(ip + 6) & 0x3FFF) return;                                     /* fragmentos: no se admiten */
    u32 src = be32(ip + 12), dst = be32(ip + 16), proto = ip[9];
    if (my_ip && dst != my_ip && dst != 0xFFFFFFFFu && dst != (my_ip | ~my_mask)) return;
    const u8 *pl = ip + ihl;
    u32 pn = tot - ihl;

    if (proto == 1 && my_ip && pn >= 8 && pn <= 1480) {
        if (pl[0] == 8) {                                                  /* petición de eco: se contesta */
            net_copy(icmp_tmp, pl, pn);
            icmp_tmp[0] = 0; pu16(icmp_tmp + 2, 0);
            pu16(icmp_tmp + 2, ip_csum(icmp_tmp, pn));
            ip_send_raw(my_ip, src, 1, icmp_tmp, pn, f + 6);
        } else if (pl[0] == 0 && be16(pl + 4) == icmp_wait_id && be16(pl + 6) == icmp_wait_seq) {
            icmp_got = 1;
        }
    } else if (proto == 6 && my_ip) {
        tcp_rx(src, pl, pn);
    } else if (proto == 17 && pn >= 8) {
        u32 dport = be16(pl + 2), ulen = be16(pl + 4);
        if (ulen < 8 || ulen > pn) return;
        if (udp_wait_port && dport == udp_wait_port && !udp_got) {
            udp_len = ulen - 8 > sizeof(udp_data) ? (u32)sizeof(udp_data) : ulen - 8;
            net_copy(udp_data, pl + 8, udp_len);
            udp_from_ip = src; udp_from_port = be16(pl);
            udp_got = 1;
        }
    }
}

static void net_rx(const u8 *f, u32 len)
{
    if (len < 14) return;
    net_rx_count++;
    u32 type = be16(f + 12);
    if (type == 0x0800) net_rx_ip(f, len);
    else if (type == 0x0806 && len >= 42) {
        const u8 *a = f + 14;
        if (be16(a) != 1 || be16(a + 2) != 0x0800 || a[4] != 6 || a[5] != 4) return;
        u32 op = be16(a + 6), spa = be32(a + 14), tpa = be32(a + 24);
        if (spa) arp_put(spa, a + 8);
        if (op == 1 && my_ip && tpa == my_ip) arp_send(2, a + 8, spa, a + 8);
    }
}

static u8 rxf[1600];

static void net_poll(void)
{
    if (!nic_poll_fn) return;
    for (u32 i = 0; i < 16; i++) {
        u32 n = nic_poll_fn(rxf, sizeof(rxf));
        if (!n) break;
        net_rx(rxf, n);
    }
}

/* ---------- Direcciones ---------- */

static int parse_ip(const char *s, u32 *out)
{
    u32 v = 0, parts = 0, cur = 0, digits = 0;
    for (;; s++) {
        if (*s >= '0' && *s <= '9') {
            cur = cur * 10 + (u32)(*s - '0');
            if (++digits > 3 || cur > 255) return 0;
        } else if (*s == '.' || *s == 0) {
            if (!digits) return 0;
            v = (v << 8) | cur; parts++; cur = 0; digits = 0;
            if (*s == 0) break;
        } else return 0;
    }
    if (parts != 4) return 0;
    *out = v;
    return 1;
}

/* ---------- Ping ---------- */

/* Envía un eco y espera la respuesta. Devuelve 1 si llegó y deja el tiempo en 'ms'. */
static int net_ping(u32 ip, u32 seq, u32 *ms)
{
    u8 p[40];
    p[0] = 8; p[1] = 0; pu16(p + 2, 0); pu16(p + 4, 0x4C49); pu16(p + 6, seq);
    for (u32 i = 8; i < 40; i++) p[i] = (u8)('a' + (i % 23));
    pu16(p + 2, ip_csum(p, 40));
    icmp_wait_id = 0x4C49; icmp_wait_seq = (u16)seq; icmp_got = 0;
    u32 t0 = ticks, deadline = t0 + 200;
    if (!ip_send(ip, 1, p, 40)) return 0;
    while (!icmp_got && !net_late(deadline)) { net_poll(); if (!icmp_got) net_spin(); }
    if (icmp_got) *ms = (ticks - t0) * 10;
    return icmp_got;
}

/* ---------- DNS ---------- */

static u16 dns_id = 0x1234;
static u16 dns_port = 40000;

static const u8 *dns_skip_name(const u8 *p, const u8 *end)
{
    while (p < end) {
        if ((*p & 0xC0) == 0xC0) return p + 2;                             /* puntero de compresión */
        if (*p == 0) return p + 1;
        p += 1 + *p;
    }
    return 0;
}

/* Busca el primer registro A de la respuesta. 1 si lo encuentra. */
static int dns_parse(const u8 *d, u32 n, u32 id, u32 *ip)
{
    if (n < 12 || be16(d) != id || !(d[2] & 0x80) || (d[3] & 15)) return 0;
    u32 qd = be16(d + 4), an = be16(d + 6);
    const u8 *p = d + 12, *end = d + n;
    for (u32 i = 0; i < qd; i++) {
        p = dns_skip_name(p, end);
        if (!p || p + 4 > end) return 0;
        p += 4;
    }
    for (u32 i = 0; i < an; i++) {
        p = dns_skip_name(p, end);
        if (!p || p + 10 > end) return 0;
        u32 type = be16(p), rdlen = be16(p + 8);
        p += 10;
        if (p + rdlen > end) return 0;
        if (type == 1 && rdlen == 4) { *ip = be32(p); return 1; }          /* los CNAME se saltan */
        p += rdlen;
    }
    return 0;
}

static int net_resolve(const char *name, u32 *ip)
{
    if (parse_ip(name, ip)) return 1;
    if (!my_dns) return 0;
    u32 nl = 0;
    while (name[nl]) nl++;
    if (nl == 0 || nl > 200) return 0;

    u8 q[260];
    u32 n = 12;
    pu16(q + 2, 0x0100); pu16(q + 4, 1); pu16(q + 6, 0); pu16(q + 8, 0); pu16(q + 10, 0);
    for (u32 i = 0; i < nl;) {                                             /* nombre en etiquetas: 3www6google3com0 */
        u32 l = 0;
        while (name[i + l] && name[i + l] != '.') l++;
        if (l == 0 || l > 63) return 0;
        q[n++] = (u8)l;
        for (u32 k = 0; k < l; k++) q[n++] = (u8)name[i + k];
        i += l;
        if (name[i] == '.') i++;
    }
    q[n++] = 0;
    pu16(q + n, 1); pu16(q + n + 2, 1); n += 4;                            /* tipo A, clase IN */

    for (u32 tries = 0; tries < 3; tries++) {
        u32 id = ++dns_id, sport = dns_port++;
        if (dns_port > 49000) dns_port = 40000;
        pu16(q, id);
        udp_got = 0;
        udp_wait_port = (u16)sport;
        if (!udp_send(my_dns, sport, 53, q, n)) continue;
        u32 deadline = ticks + 200;
        while (udp_recv(sport, deadline)) {
            if (dns_parse(udp_data, udp_len, id, ip)) { udp_wait_port = 0; udp_got = 0; return 1; }
            udp_got = 0;
        }
    }
    udp_wait_port = 0;
    return 0;
}

/* ---------- DHCP ---------- */

struct dhcp_info { u32 type, yiaddr, mask, router, dns, server; };

static int dhcp_parse(const u8 *d, u32 n, u32 xid, struct dhcp_info *r)
{
    if (n < 241 || d[0] != 2 || be32(d + 4) != xid || be32(d + 236) != 0x63825363u) return 0;
    if (!net_same(d + 28, nic_mac, 6)) return 0;
    net_zero(r, sizeof(*r));
    r->yiaddr = be32(d + 16);
    for (u32 i = 240; i < n;) {
        u32 op = d[i];
        if (op == 255) break;
        if (op == 0) { i++; continue; }
        if (i + 1 >= n) break;
        u32 l = d[i + 1];
        if (i + 2 + l > n) break;
        const u8 *v = d + i + 2;
        if (op == 53 && l == 1) r->type = v[0];
        else if (op == 1 && l == 4) r->mask = be32(v);
        else if (op == 3 && l >= 4) r->router = be32(v);
        else if (op == 6 && l >= 4) r->dns = be32(v);
        else if (op == 54 && l == 4) r->server = be32(v);
        i += 2 + l;
    }
    return r->type != 0;
}

static u32 dhcp_build(u8 *p, u32 xid, u32 type, u32 want_ip, u32 server)
{
    net_zero(p, 300);
    p[0] = 1; p[1] = 1; p[2] = 6; p[3] = 0;
    pu32(p + 4, xid); pu16(p + 10, 0x8000);                                /* pide respuesta por difusión */
    net_copy(p + 28, nic_mac, 6);
    pu32(p + 236, 0x63825363u);
    u32 n = 240;
    p[n++] = 53; p[n++] = 1; p[n++] = (u8)type;
    if (want_ip) { p[n++] = 50; p[n++] = 4; pu32(p + n, want_ip); n += 4; }
    if (server) { p[n++] = 54; p[n++] = 4; pu32(p + n, server); n += 4; }
    p[n++] = 55; p[n++] = 3; p[n++] = 1; p[n++] = 3; p[n++] = 6;
    p[n++] = 255;
    return n;
}

static int dhcp_send(const u8 *p, u32 n)
{
    u32 l = udp_build(68, 67, p, n);
    return ip_send_raw(0, 0xFFFFFFFFu, 17, udpbuf, l, mac_bcast);
}

static int net_dhcp(void)
{
    static u8 pk[300];
    struct dhcp_info in;
    if (!nic_send_fn) return 0;
    my_ip = my_mask = my_gw = my_dns = 0;
    net_poll();
    u32 xid = 0x4C495249u ^ (ticks * 2654435761u);
    for (u32 tries = 0; tries < 3; tries++) {
        int offered = 0;
        udp_got = 0;
        dhcp_send(pk, dhcp_build(pk, xid, 1, 0, 0));
        u32 deadline = ticks + 150;
        while (udp_recv(68, deadline)) {
            if (dhcp_parse(udp_data, udp_len, xid, &in) && in.type == 2) { offered = 1; break; }
            udp_got = 0;
        }
        udp_got = 0;
        if (!offered) continue;
        struct dhcp_info offer = in;
        dhcp_send(pk, dhcp_build(pk, xid, 3, offer.yiaddr, offer.server));
        deadline = ticks + 150;
        while (udp_recv(68, deadline)) {
            if (dhcp_parse(udp_data, udp_len, xid, &in)) {
                if (in.type == 5) {
                    my_ip = in.yiaddr;
                    my_mask = in.mask ? in.mask : 0xFFFFFF00u;
                    my_gw = in.router; my_dns = in.dns;
                    udp_wait_port = 0; udp_got = 0;
                    return 1;
                }
                if (in.type == 6) break;
            }
            udp_got = 0;
        }
        udp_got = 0;
    }
    udp_wait_port = 0;
    return 0;
}

/* ---------- TLS sobre TCP ---------- */

#ifdef LIRIO_HOST
#define TLS_HEAVY_BEGIN
#define TLS_HEAVY_END
#else
#define TLS_HEAVY_BEGIN u32 irq_saved_ = net_irq_save();
#define TLS_HEAVY_END   net_irq_restore(irq_saved_);
static u32 net_irq_save(void) { u32 f; __asm__ volatile ("pushf; pop %0; sti" : "=r"(f) : : "memory"); return f; }
static void net_irq_restore(u32 f) { if (!(f & 0x200)) __asm__ volatile ("cli" : : : "memory"); }
#endif
#include "tls.h"

#ifndef LIRIO_HOST
static u32 net_today(void)                                          /* fecha del reloj, en días desde 1970 */
{
    u32 y, mo, d, h, mi, sc;
    rtc_now(&y, &mo, &d, &h, &mi, &sc);
    return days_from_civil((int)y, (int)mo, (int)d);
}
#endif

static int tcp_tx_hook(const u8 *d, u32 n) { return tcp_write(d, n); }
static int tcp_rx_hook(u8 *b, u32 max, u32 timeout) { return tcp_read(b, max, timeout); }

/* ---------- Direcciones web ---------- */

#define HTTP_MAX (512u * 1024u)
#define HTTP_CMD_MAX (64u * 1024u)

/* "[http://|https://]equipo[:puerto][/ruta]" -> equipo, puerto, ruta, cifrado. 0 = bien, 1 = no válida */
static int net_split_url(const char *u, char *host, u32 hmax, u32 *port, char *path, u32 pmax, int *tls)
{
    u32 hn = 0, pn = 0;
    *port = 80; *tls = 0;
    if (u[0] == 'h' && u[1] == 't' && u[2] == 't' && u[3] == 'p') {
        if (u[4] == 's' && u[5] == ':' && u[6] == '/' && u[7] == '/') { u += 8; *tls = 1; *port = 443; }
        else if (u[4] == ':' && u[5] == '/' && u[6] == '/') u += 7;
    }
    while (*u && *u != '/' && *u != ':' && *u != '?' && *u != '#') {
        if (hn + 1 >= hmax) return 1;
        host[hn++] = *u++;
    }
    host[hn] = 0;
    if (hn == 0) return 1;
    if (*u == ':') {
        u++; *port = 0;
        if (*u < '0' || *u > '9') return 1;
        while (*u >= '0' && *u <= '9') { *port = *port * 10 + (u32)(*u++ - '0'); if (*port > 65535) return 1; }
        if (*port == 0) return 1;
    }
    if (*u != '/' && *u != 0 && *u != '?') return 1;
    if (pmax < 2) return 1;
    path[pn++] = '/';
    if (*u == '/') u++;
    while (*u && *u != '#') {
        if (pn + 1 >= pmax) return 1;
        path[pn++] = *u++;
    }
    path[pn] = 0;
    return 0;
}

/* ---------- HTTP ---------- */

static u32 http_body_off;

/* Pide http://host:port/path. Deja la respuesta entera (cabeceras y cuerpo) en 'out'. Devuelve el código (200...) o 0. */
static u32 http_fail;                               /* por qué falló la última descarga: 1 conexión, 2 cifrado */

static const u8 *http_post_body;                    /* si no es 0, la petición es POST con este cuerpo */
static u32 http_post_len;
static const char *http_extra_hdrs;                 /* cabeceras extra ya terminadas en \r\n (cookies...) */

static u32 http_get(u32 ip, u32 port, const char *host, const char *path, u8 *out, u32 max, u32 *outlen, int use_tls)
{
    static char req[2600];
    u32 n = 0;
    char clen[24];
    u32 cl = 0;
    {
        u32 v = http_post_len; char tmp[12]; int d = 0;
        do { tmp[d++] = (char)('0' + v % 10); v /= 10; } while (v);
        while (d) clen[cl++] = tmp[--d];
        clen[cl] = 0;
    }
    const char *post_hdr1 = "Content-Type: application/x-www-form-urlencoded\r\nContent-Length: ";
    const char *parts[10] = { http_post_body ? "POST " : "GET ", path, " HTTP/1.0\r\nHost: ", host, "\r\nUser-Agent: LirioOS\r\nConnection: close\r\n",
                              http_extra_hdrs ? http_extra_hdrs : "", http_post_body ? post_hdr1 : "", http_post_body ? clen : "", http_post_body ? "\r\n\r\n" : "\r\n", "" };
    for (u32 i = 0; i < 10; i++)
        for (const char *p = parts[i]; *p; p++) {
            if (n >= sizeof(req) - 1) return 0;
            req[n++] = *p;
        }
    if (http_post_body) {
        if (n + http_post_len > sizeof(req)) return 0;
        for (u32 i = 0; i < http_post_len; i++) req[n++] = (char)http_post_body[i];
    }
    *outlen = 0; http_body_off = 0; http_fail = 1;
    if (!tcp_connect(ip, port)) return 0;
    if (use_tls) {
        tls_tx = tcp_tx_hook; tls_rx = tcp_rx_hook;
        if (!tls_connect(host)) { http_fail = 2; tcp_close(); return 0; }
    }
    if (use_tls ? !tls_write((const u8 *)req, n) : !tcp_write((const u8 *)req, n)) { if (use_tls) tls_close(); tcp_close(); return 0; }
    u32 got = 0;
    for (;;) {
        if (got >= max) break;
        int r = use_tls ? tls_read(out + got, max - got, 500) : tcp_read(out + got, max - got, 500);
        if (r <= 0) break;
        got += (u32)r;
    }
    if (use_tls) tls_close();
    tcp_close();
    *outlen = got;
    if (got < 12 || out[0] != 'H' || out[1] != 'T' || out[2] != 'T' || out[3] != 'P' || out[8] != ' ') return 0;
    u32 code = 0;
    for (u32 i = 9; i < 12; i++) { if (out[i] < '0' || out[i] > '9') return 0; code = code * 10 + (u32)(out[i] - '0'); }
    for (u32 i = 0; i + 3 < got; i++)
        if (out[i] == '\r' && out[i + 1] == '\n' && out[i + 2] == '\r' && out[i + 3] == '\n') { http_body_off = i + 4; break; }
    return code;
}

/* ---------- Llamada al sistema 18: red_http(url, buf, max, &[estado, inicio_cuerpo]) ---------- */

static u32 net_busy;                                /* quién usa la red: índice de proceso + 1 (0 = nadie) */

/* Reserva la red para un mandato largo (ping, http...). 0 si la usa otro programa. */
static int net_enter(u32 who)
{
#ifndef LIRIO_HOST
    if (net_busy && tasks[net_busy - 1].state != T_READY && tasks[net_busy - 1].state != T_SLEEP) net_busy = 0;
#endif
    if (net_busy) return 0;
    net_busy = who + 1;
    return 1;
}
static void net_leave(void) { net_busy = 0; }

#ifndef LIRIO_HOST
static u8 sys_http_buf[HTTP_MAX];

/* Devuelve los bytes de respuesta (cabeceras y cuerpo) en buf, o un número negativo:
 * -1 argumentos, -2 red ocupada, -3 sin red, -4 dirección no válida, -6 no se encuentra, -7 fallo de conexión, -8 fallo del cifrado (TLS),
 * -11..-17 certificado no válido (10 + X_*: 1 ilegible, 2 emisor desconocido, 3 firma, 4 fecha, 5 nombre, 6 no es una CA, 7 algoritmo) */
static void sys_http(struct exc_frame *f)
{
    char url[240], host[100], path[160];
    u32 port, ip, len = 0;
    if (!user_cstr(f->ebx, url, sizeof(url)) || f->edx == 0 || !user_range_ok(f->ecx, f->edx) || !user_range_ok(f->esi, 8)) { f->eax = (u32)-1; return; }
    if (!nic_send_fn || !my_ip) { f->eax = (u32)-3; return; }
    static char xh[700];
    const u8 *pbody = 0; u32 plen = 0;
    xh[0] = 0;
    u32 flags = 0;
    if (f->edi) {                                   /* edi -> [cuerpo POST o 0, largo, cabeceras extra o 0, indicadores] */
        if (!user_range_ok(f->edi, 16)) { f->eax = (u32)-1; return; }
        flags = ((const u32 *)f->edi)[3];
        const u32 *rq = (const u32 *)f->edi;
        if (rq[0]) {
            plen = rq[1];
            if (plen == 0 || plen > 1500 || !user_range_ok(rq[0], plen)) { f->eax = (u32)-1; return; }
            pbody = (const u8 *)rq[0];
        }
        if (rq[2] && !user_cstr(rq[2], xh, sizeof(xh))) { f->eax = (u32)-1; return; }
    }
    int tls;
    int e = net_split_url(url, host, sizeof(host), &port, path, sizeof(path), &tls);
    if (e) { f->eax = (u32)-4; return; }
    if (!net_enter(cur_t)) { f->eax = (u32)-2; return; }
    u32 code = 0;
    if (!net_resolve(host, &ip)) f->eax = (u32)-6;
    else {
        tls_strict = !(flags & 1);                  /* indicador 1: seguir aunque el certificado no se pueda verificar */
        http_post_body = pbody; http_post_len = plen; http_extra_hdrs = xh[0] ? xh : 0;
        code = http_get(ip, port, host, path, sys_http_buf, HTTP_MAX, &len, tls);
        http_post_body = 0; http_post_len = 0; http_extra_hdrs = 0;
        tls_strict = 1;
        if (!code) f->eax = (u32)(http_fail == 2 ? (tls_fail_reason ? -(10 + (int)tls_fail_reason) : -8) : -7);
    }
    net_leave();
    if (!code) return;
    if (len > f->edx) len = f->edx;
    for (u32 i = 0; i < len; i++) ((u8 *)f->ecx)[i] = sys_http_buf[i];
    ((u32 *)f->esi)[0] = code;
    ((u32 *)f->esi)[1] = http_body_off > len ? len : http_body_off;
    f->eax = len;
}
#endif

/* Busca la tarjeta y pide una dirección. 0 = no hay tarjeta; 1 = tarjeta sin dirección; 2 = con dirección. */
static int net_init(void)
{
    pci_scan();
#ifndef LIRIO_HOST
    x509_today = net_today;
#endif
    if (!e1000_init()) return 0;
    return net_dhcp() ? 2 : 1;
}

#endif
