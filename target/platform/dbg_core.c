/* Debug channel protocol core: framing, pass-through, peek/poke.
 * Portable C99 with no libc, built for the RX target and for host tests.
 *
 * Wire format (both directions):  FE FE 7E 7E <ASCII payload> FD
 *
 *   P                         -> p NI7O <ver>        ping
 *   R aaaaaaaa ll             -> r aaaaaaaa <hex>    read ll (1..120) bytes
 *   W aaaaaaaa <hex>          -> w aaaaaaaa ll       write 1..56 bytes
 *   C aaaaaaaa                -> c aaaaaaaa rrrrrrrr call RAM-module code
 *   anything else / bad args  -> e <code>
 *
 * <ver> is '2' by default and '4' in the INTEGRATED_BUILD profile (plat.h
 * DBG_PROFILE). v4 includes the RAM UI module ABI: framing, commands, read/write
 * limits and baud handling are identical; what differs is where a module may
 * live (MOD_HI, so it cannot reach the APRS receive state). Raw W/R stay a
 * general low-level capability in both profiles by design.
 *
 * Hex is upper or lower case. The payload is ASCII, so it can never contain
 * FD/FE and needs no escaping. Bytes outside our frames go to the stock
 * parser unchanged and in order. */
#include "plat.h"

static const char hexd[] = "0123456789ABCDEF";

int dbg_may_read(uint32_t addr, uint32_t len)
{
    uint32_t end = addr + len;
    if (len == 0 || len > DBG_MAX_READ) return 0;
    if (addr >= 0xFFF00000u) return (0u - addr) >= len;       /* code flash, to the top */
    if (end < addr) return 0;
    if (end <= 0x00020000u) return 1;                         /* RAM */
    if (addr >= 0x00080000u && end <= 0x00090000u) return 1;  /* I/O */
    return 0;
}

int mod_code_ok(uint32_t fn)
{
    return fn >= MOD_LO + MOD_HDR && fn < MOD_HI;
}

int mod_load_ok(uint32_t at, uint32_t len)
{
    uint32_t end = at + len;
    if (len < MOD_HDR || len > MOD_MAX) return 0;
    if (at < MOD_LO || (at & 3u)) return 0;
    if (end < at || end > MOD_HI) return 0;          /* no wrap, no overflow */
    return 1;
}

const struct ram_module *mod_check(uint32_t ptr, const struct ram_module *hdr)
{
    if (ptr < MOD_LO || ptr > MOD_HI - MOD_HDR || (ptr & 3u)) return 0;
    if (hdr->magic != MOD_MAGIC) return 0;
    if (hdr->page && !mod_code_ok(hdr->page)) return 0;
    if (hdr->tick && !mod_code_ok(hdr->tick)) return 0;
    return hdr;
}

const struct ram_module *mod_check_in(uint32_t ptr, const struct ram_module *hdr,
                                      uint32_t at, uint32_t len)
{
    const struct ram_module *m = mod_check(ptr, hdr);
    uint32_t lo, end;

    if (!m || !mod_load_ok(at, len) || ptr != at) return 0;
    lo = at + MOD_HDR;
    end = at + len;
    if (m->page && (m->page < lo || m->page >= end)) return 0;
    if (m->tick && (m->tick < lo || m->tick >= end)) return 0;
    return m;
}

int dbg_may_write(uint32_t addr, uint32_t len)
{
    uint32_t end = addr + len;
    if (len == 0 || len > DBG_MAX_WRITE || end < addr) return 0;
    if (end <= 0x00020000u) return 1;                         /* RAM */
    if (addr >= 0x00080000u && end <= 0x00090000u) return 1;  /* I/O */
    return 0;                                                 /* never flash */
}

static int hexval(uint8_t c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* Parse n hex digits at s into *out. Returns 0 on success. */
static int hexn(const uint8_t *s, unsigned n, uint32_t *out)
{
    uint32_t v = 0;
    unsigned i;
    for (i = 0; i < n; i++) {
        int d = hexval(s[i]);
        if (d < 0) return -1;
        v = (v << 4) | (uint32_t)d;
    }
    *out = v;
    return 0;
}

struct out { uint8_t *b; unsigned n; };

static void put(struct out *o, uint8_t c) { if (o->n < DBG_TX_MAX) o->b[o->n++] = c; }
/* struct out counts to DBG_TX_MAX (256): keep n wide enough */
static void puthex8(struct out *o, uint8_t v) { put(o, hexd[v >> 4]); put(o, hexd[v & 15]); }
static void puthex32(struct out *o, uint32_t v)
{
    int s;
    for (s = 24; s >= 0; s -= 8) puthex8(o, (uint8_t)(v >> s));
}

static unsigned reply_error(uint8_t *tx, char code)
{
    struct out o = { tx, 0 };
    put(&o, 0xFE); put(&o, 0xFE); put(&o, DBG_ADDR); put(&o, DBG_ADDR);
    put(&o, 'e'); put(&o, (uint8_t)code);
    put(&o, 0xFD);
    return o.n;
}

/* Execute one payload; returns the reply length in tx. */
static unsigned execute(const uint8_t *pl, unsigned n, uint8_t *tx,
                        const struct dbg_io *io)
{
    struct out o = { tx, 0 };
    uint32_t addr, len, i, v;

    if (n == 0) return reply_error(tx, 'L');
    put(&o, 0xFE); put(&o, 0xFE); put(&o, DBG_ADDR); put(&o, DBG_ADDR);

    switch (pl[0]) {
    case 'P':
        if (n != 1) return reply_error(tx, 'L');
        put(&o, 'p'); put(&o, 'N'); put(&o, 'I'); put(&o, '7'); put(&o, 'O');
        put(&o, DBG_VERSION);
        break;
    case 'R':
        if (n != 11) return reply_error(tx, 'L');
        if (hexn(pl + 1, 8, &addr) || hexn(pl + 9, 2, &len)) return reply_error(tx, 'X');
        if (!dbg_may_read(addr, len)) return reply_error(tx, 'A');
        put(&o, 'r'); puthex32(&o, addr);
        for (i = 0; i < len; i++) puthex8(&o, io->rd8(addr + i));
        break;
    case 'W':
        if (n < 11 || ((n - 9) & 1)) return reply_error(tx, 'L');
        if (hexn(pl + 1, 8, &addr)) return reply_error(tx, 'X');
        len = (n - 9) / 2;
        if (!dbg_may_write(addr, len)) return reply_error(tx, 'A');
        for (i = 0; i < len; i++)                       /* validate all first */
            if (hexn(pl + 9 + 2 * i, 2, &v)) return reply_error(tx, 'X');
        for (i = 0; i < len; i++) {
            hexn(pl + 9 + 2 * i, 2, &v);
            io->wr8(addr + i, (uint8_t)v);
        }
        put(&o, 'w'); puthex32(&o, addr); puthex8(&o, (uint8_t)len);
        break;
    case 'C':
        if (n != 9) return reply_error(tx, 'L');
        if (hexn(pl + 1, 8, &addr)) return reply_error(tx, 'X');
        if (!mod_code_ok(addr)) return reply_error(tx, 'A');
        v = io->call(addr);
        put(&o, 'c'); puthex32(&o, addr); puthex32(&o, v);
        break;
    default:
        return reply_error(tx, 'C');
    }
    put(&o, 0xFD);
    return o.n;
}

static void flush_prefix(struct plat_pool *p, const struct dbg_io *io)
{
    static const uint8_t prefix[4] = { 0xFE, 0xFE, DBG_ADDR, DBG_ADDR };
    unsigned i;
    for (i = 0; i < p->rx_len; i++) io->pass(prefix[i]);
    p->rx_len = 0;
}

void dbg_feed(struct plat_pool *p, uint8_t b, const struct dbg_io *io)
{
    static const uint8_t prefix[4] = { 0xFE, 0xFE, DBG_ADDR, DBG_ADDR };

    if (p->in_frame) {
        if (b == 0xFD) {
            p->in_frame = 0;
            if (io->tx_busy(p)) {                       /* never overwrite a live reply */
                if (p->dropped < 0xFF) p->dropped++;
            } else {
                p->tx_pending = (uint8_t)execute(p->rx, p->rx_len, p->tx, io);
            }
            p->rx_len = 0;
            return;
        }
        if (b == 0xFE || p->rx_len >= DBG_RX_MAX) {     /* abort: never leak to stock */
            p->in_frame = 0;
            p->rx_len = 0;
            if (b == 0xFE) { p->rx_len = 1; }           /* may start the next prefix */
            return;
        }
        p->rx[p->rx_len++] = b;
        return;
    }

    if (b == prefix[p->rx_len]) {
        p->rx_len++;
        if (p->rx_len == 4) { p->in_frame = 1; p->rx_len = 0; }
        return;
    }
    /* Mismatch: the held prefix bytes were stock's after all. */
    flush_prefix(p, io);
    if (b == 0xFE) { p->rx_len = 1; return; }           /* a new candidate */
    io->pass(b);
}
