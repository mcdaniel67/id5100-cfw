/* Platform layer shared by the RX target and the host tests.
 * notes/DEBUG-CHANNEL.md has the mechanism and the evidence.
 *
 * Two build profiles share this core:
 *   default           modules 0x1D000-0x1FFFF, utility 0x1F800+, protocol v2
 *   INTEGRATED_BUILD  modules 0x1D000-0x1E7FF, APRS RX state 0x1E800-0x1F7FF,
 *                     utility 0x1F800+, protocol v4. The integrated build keeps
 *                     the receiver's demodulator state above the module
 *                     region, so a module image written over it would destroy
 *                     live receive state; the region limit makes that impossible to
 *                     do by accident (the host loader bounds itself to MOD_HI).
 */
#ifndef PLAT_H
#define PLAT_H

#include <stdint.h>

/* RAM pool: 0x1C000-0x1FFFF. The app's highest stack top is 0x1B6A4 (task
 * table 0xFFF016F0); no instruction references RAM above it, and stacks grow
 * down, away from the pool. The pool is NOT cleared by the app's RAM clear
 * (0x290-0x18308), so plat_entry zeroes the header on every reset. */
#define PLAT_POOL      0x0001C000u
#define PLAT_MAGIC     0x4E49374Fu          /* "NI7O": armed */
#define PLAT_HDR_BYTES 16u                  /* zeroed by plat_entry */

/* Pool layout (protocol v2): header 0x1C000, rx 0x1C010, tx 0x1C090,
 * overlay 0x1C200, baud param 0x1C2F0, tick state 0x1C300. */
#define DBG_RX_MAX     128u                 /* payload bytes after the prefix */
#define DBG_TX_MAX     256u
#define DBG_MAX_READ   120u                 /* bytes per read: 4+1+8+240+1 <= 256 */
#define DBG_MAX_WRITE  56u                  /* bytes per write: 1+8+112 <= 128 */

/* Private CI-V-shaped prefix: FE FE 7E 7E. 0x7E is not an Icom address. */
#define DBG_ADDR       0x7Eu

struct plat_pool {
    uint32_t armed;                         /* PLAT_MAGIC once the check passed */
    uint8_t  rx_len;                        /* prefix bytes (0-4), then payload */
    uint8_t  in_frame;                      /* 1: prefix matched, collecting */
    uint8_t  tx_pending;                    /* reply length waiting for TX idle */
    uint8_t  dropped;                       /* commands dropped while TX busy */
    uint32_t spare[2];                      /* [0] overlay init, [1] RAM module ptr */
    uint8_t  rx[DBG_RX_MAX];
    uint8_t  tx[DBG_TX_MAX];
};

/* What the core needs from its environment. */
struct dbg_io {
    void    (*pass)(uint8_t b);             /* hand a byte to the stock parser */
    uint8_t (*rd8)(uint32_t addr);
    void    (*wr8)(uint32_t addr, uint8_t v);
    int     (*tx_busy)(const struct plat_pool *p); /* our reply still sending */
    uint32_t (*call)(uint32_t fn);          /* run RAM-module code (C command) */
};

/* Feed one received byte. Bytes that are not part of a FE FE 7E 7E frame
 * reach io->pass in their original order. On a complete frame the reply is
 * built in p->tx and p->tx_pending is set. */
void dbg_feed(struct plat_pool *p, uint8_t b, const struct dbg_io *io);

/* ---- Screen overlay on the version page (notes/DEBUG-CHANNEL.md) ----
 * MAIN rebuilds the page text at 0xD1C (9-byte header + 7 x 26) ~307 times/s. After the stock
 * builder runs, overlay_apply writes one line of ours, only if line 1 still
 * carries the "CPU M" label. Settings live in the pool, so the PC changes
 * them live with a poke; defaults are reinstalled after every reset because
 * plat_entry clears overlay_init (header spare[0]). */
#define OVL_ADDR       (PLAT_POOL + 0x200u)
#define TICK_ADDR      (PLAT_POOL + 0x300u)  /* struct plat_tick */
#define OVL_INIT_MAGIC 0x4F564C31u          /* "OVL1" in spare[0] */
#define OVL_TEXT_MAX   64u
/* fff335d5 writes a 9-byte header, then 7 rows of 26 characters. */
#define PAGE_HDR       9u
#define PAGE_COLS      26u
#define PAGE_LINES     7u
#define PAGE_BYTES     (PAGE_HDR + PAGE_COLS * PAGE_LINES)

enum { OVL_OFF = 0, OVL_TEXT = 1, OVL_MARQUEE = 2, OVL_TICKS = 3 };

struct overlay {
    uint8_t  mode;                          /* OVL_* */
    uint8_t  line;                          /* row 0..6 (1 is the signature row) */
    uint8_t  col;                           /* 0..25 */
    uint8_t  width;                         /* columns to write */
    uint8_t  speed;                         /* ticks per marquee step (>=1) */
    uint8_t  text_len;                      /* used bytes of text */
    uint8_t  pad[2];
    uint32_t tick;                          /* builder calls seen while shown */
    uint32_t shown;                         /* times the overlay was applied */
    char     text[OVL_TEXT_MAX];
};

/* Apply the overlay to a page buffer. spare0 is the pool header word that
 * plat_entry clears; overlay_apply sets it after installing defaults. */
void overlay_apply(uint32_t *spare0, struct overlay *o, uint8_t *page);

/* ---- RAM modules: live code without a flash (notes/DEBUG-CHANNEL.md) ----
 * The PC uploads a linked image into the module region and stores its address
 * in pool spare[1]. plat_entry clears spare[1] on every reset, so a
 * power-cycle always returns to the flashed code.
 *
 * Region sizes are profile-dependent (see DBG_PROFILE); in both profiles a
 * module's page/tick hooks must live inside MOD_LO..MOD_HI, and in the
 * integrated profile that ceiling keeps module code away from RX state. */
#ifdef INTEGRATED_BUILD
#define DBG_PROFILE    '4'
#define MOD_LO         0x0001D000u
#define MOD_HI         0x0001E800u          /* image END; RX state starts here */
#define RX_STATE_LO    0x0001E800u          /* aprsrx demodulator state */
#define RX_STATE_HI    0x0001F800u
#else
#define DBG_PROFILE    '2'
#define MOD_LO         0x0001D000u
#define MOD_HI         0x00020000u
#endif
#define MOD_MAX        (MOD_HI - MOD_LO)
#define MOD_HDR        16u                  /* sizeof(struct ram_module) */
#define UTIL_LO        0x0001F800u          /* target/modules/util.ld */
#define UTIL_HI        0x00020000u

/* Protocol version this build answers on ping: v4 integrated, v2 otherwise. */
#define DBG_VERSION    DBG_PROFILE
#define MOD_MAGIC  0x524D4F44u              /* "RMOD" */

struct ram_module {                         /* first 16 bytes of every module */
    uint32_t magic;
    uint32_t version;
    uint32_t page;                          /* void page(uint8_t *buf, struct overlay *o) or 0 */
    uint32_t tick;                          /* void tick(void) or 0: every service pass */
};

struct plat_tick {                          /* not cleared by plat_entry */
    uint32_t passes;                        /* armed service passes, free-running */
};

/* Declare a module's header. On the host (tests) there is no 32-bit address
 * to take, so the header is compiled out. MODULE_HEADER_HOOKS adds the
 * background tick hook: plat_target's tick_wrap calls it on every armed
 * service pass (~1130/s at 1.28), which is where periodic work belongs.
 * A header-less module can also be run by hand with `dbg.py call`. */
#if defined(MODULE_HOST_TEST) || defined(MODULE_NO_HEADER)
#define MODULE_HEADER(ver, page_fn) /* host test: no header */
#define MODULE_HEADER_HOOKS(ver, page_fn, tick_fn) /* host test: no header */
#else
#define MODULE_HEADER(ver, page_fn) MODULE_HEADER_HOOKS(ver, page_fn, 0)
#define MODULE_HEADER_HOOKS(ver, page_fn, tick_fn) \
    __attribute__((section(".modhdr"), used)) \
    const struct ram_module header = { MOD_MAGIC, (ver), (uint32_t)(page_fn), (uint32_t)(tick_fn) }
#endif

/* Return the module header if ptr and every non-zero hook are inside the
 * module region, else 0. */
const struct ram_module *mod_check(uint32_t ptr, const struct ram_module *hdr);

/* Stricter variant used where the image extent is known (host loader, tests):
 * the image must fit the module region and BOTH hooks must lie inside the
 * image itself, past its header. 0 on any violation. */
const struct ram_module *mod_check_in(uint32_t ptr, const struct ram_module *hdr,
                                      uint32_t at, uint32_t len);

/* Load policy for a module image: len fits the region, base aligned, no wrap. */
int mod_load_ok(uint32_t at, uint32_t len);
int mod_code_ok(uint32_t fn);

/* Pool word addresses used by the C glue (and allow-listed by the verifier). */
#define BAUD_PARAM_ADDR (PLAT_POOL + 0x2F0u)

/* Address policy, shared with the host tool. */
int dbg_may_read(uint32_t addr, uint32_t len);
int dbg_may_write(uint32_t addr, uint32_t len);

#endif
