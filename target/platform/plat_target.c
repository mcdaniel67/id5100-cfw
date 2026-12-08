/* RX glue for the debug channel: memory access, stock pass-through and the
 * SCI5 reply path through stock's own TX interrupt machinery.
 *
 * Called from plat_asm.S (dbg_entry) only once the gate saw PLAT_MAGIC,
 * i.e. after FUN_fff62ec3 returned (the QUICK+power update check). */
#include "plat.h"
#include "link_watch.h"

#define POOL ((struct plat_pool *)PLAT_POOL)

/* Stock SCI5 TX state (FUN_fff42f5b, FUN_fff60af4). */
#define TX_PTR    (*(volatile uint32_t *)0x00002234u)  /* buffer being sent   */
#define TX_IDX    (*(volatile uint16_t *)0x00002238u)  /* 0 = idle            */
#define TX_LEN    (*(volatile uint8_t  *)0x00002304u)
#define IR_TXI5   (*(volatile uint8_t  *)0x000870ECu)
#define IER1D     (*(volatile uint8_t  *)0x0008721Du)
#define SCR5      (*(volatile uint8_t  *)0x0008826Au)
#define TDR5      (*(volatile uint8_t  *)0x0008826Bu)
#define SSR5      (*(volatile uint8_t  *)0x0008826Cu)
#define LINK ((struct dbg_link_watch *)DBG_LINK_ADDR)

static uint32_t irq_lock(void)
{
    uint32_t psw;
    __asm__ volatile("mvfc psw, %0\n\tclrpsw i" : "=r"(psw) :: "memory");
    return psw;
}
static void irq_unlock(uint32_t psw)
{
    if (psw & (1u << 16)) __asm__ volatile("setpsw i" ::: "memory");
}
static void link_init(void)
{
    if (LINK->magic != DBG_LINK_MAGIC)
        dbg_watch_reset(LINK, ((struct plat_tick *)TICK_ADDR)->passes);
}

typedef void (*stock_byte_fn)(uint32_t b);
#define STOCK_BYTE ((stock_byte_fn)0xFFF42A6Cu)        /* FUN_fff42a6c */

static void pass(uint8_t b) { STOCK_BYTE(b); }
static uint8_t rd8(uint32_t a) { return *(volatile uint8_t *)a; }
static void wr8(uint32_t a, uint8_t v) { *(volatile uint8_t *)a = v; }

static int tx_busy(const struct plat_pool *p)
{
    return TX_IDX != 0 && TX_PTR == (uint32_t)p->tx;
}

/* Same register order as FUN_fff42f5b; only ever started while TX is idle. */
static void try_tx(struct plat_pool *p)
{
    uint32_t psw = irq_lock();
    if (p->tx_pending == 0 || TX_IDX != 0) { irq_unlock(psw); return; }
    /* Publish every shared field before enabling TXI5. The old sequence
     * enabled its interrupt before TX_IDX=1 and could lose the first kick. */
    SCR5 &= (uint8_t)~0x80u;
    IER1D &= (uint8_t)~0x10u;
    TX_PTR = (uint32_t)p->tx;
    TX_LEN = p->tx_pending;
    TX_IDX = 1;
    IR_TXI5 = 0;
    TDR5 = p->tx[0];
    IER1D |= 0x10;
    SCR5 |= 0x80;
    p->tx_pending = 0;
    irq_unlock(psw);
}

/* Can also run as a RAM rescue module on older platform builds. Never abort
 * a stock-owned serial transfer. No dependency on the APRS CMT0 clock. */
void dbg_link_poll(void)
{
    struct plat_pool *p = POOL;
    uint32_t psw;
    unsigned actions;
    psw = irq_lock();
    link_init();
    actions = dbg_watch_step(LINK, ((struct plat_tick *)TICK_ADDR)->passes,
                             p->in_frame || p->rx_len, tx_busy(p), TX_IDX);
    if ((SCR5 & 0x10u) && (SSR5 & 0x38u)) {
        /* Same error bits as stock FFF60A8F, but one bounded attempt. Ones
         * preserve TDRE/RDRF rather than clearing a newly arrived byte. */
        SSR5 = (uint8_t)((SSR5 & ~0x38u) | 0xc0u);
        ++LINK->uart_errors;
        actions |= DBG_LINK_RESET_RX;
    }
    if (actions & DBG_LINK_RESET_RX) { p->in_frame = 0; p->rx_len = 0; }
    if ((actions & DBG_LINK_RESET_TX) && tx_busy(p)) {
        SCR5 &= (uint8_t)~0x80u; IER1D &= (uint8_t)~0x10u;
        IR_TXI5 = 0; TX_IDX = 0; TX_LEN = 0; p->tx_pending = 0;
    }
    irq_unlock(psw);
    try_tx(p); /* a queued reply no longer needs another input byte to start */
}

typedef uint32_t (*mod_fn)(void);
static uint32_t call(uint32_t fn) { return ((mod_fn)fn)(); }

static const struct dbg_io io = { pass, rd8, wr8, tx_busy, call };

void dbg_on_byte(uint32_t b)
{
    struct plat_pool *p = POOL;
    link_init(); ++LINK->rx_bytes;
    dbg_feed(p, (uint8_t)b, &io);
    try_tx(p);
}

/* ---- version-page overlay ---- */
typedef uint32_t (*builder_fn)(uint32_t, uint32_t, uint32_t, uint32_t);
#define PAGE_BUILDER ((builder_fn)0xFFF335D5u)          /* fff335d5 */
#define PAGE_BUF     ((uint8_t *)0x00000D1Cu)           /* 32 x 8 text */

uint32_t page_wrap(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t r = PAGE_BUILDER(a, b, c, d);
    struct plat_pool *p = POOL;
    overlay_apply(&p->spare[0], (struct overlay *)OVL_ADDR, PAGE_BUF);
#ifdef INTEGRATED_BUILD
    ((void (*)(uint8_t *, struct overlay *))0xFFFCDD0Cu)(PAGE_BUF, (struct overlay *)OVL_ADDR);
#endif
    {
        uint32_t ptr = p->spare[1];
        const struct ram_module *m =
            mod_check(ptr, (const struct ram_module *)(ptr >= MOD_LO && ptr <= MOD_HI - 16u ? ptr : MOD_LO));
        if (m && m->page)
            ((void (*)(uint8_t *, struct overlay *))m->page)(PAGE_BUF, (struct overlay *)OVL_ADDR);
    }
    return r;
}

/* ---- background tick: every operating-loop pass ---- */
typedef void (*service_fn)(void);
#define SCI5_SERVICE ((service_fn)0xFFF42EF2u)        /* FUN_fff42ef2 */

void tick_wrap(void)
{
    struct plat_pool *p = POOL;
    struct plat_tick *t = (struct plat_tick *)TICK_ADDR;
    uint32_t ptr;
    const struct ram_module *m;

    SCI5_SERVICE();
    t->passes++;                        /* free-running; read as a rate (deltas) */
    dbg_link_poll();
#ifdef BEACON_BUILD
    ((service_fn)0xFFFCDD04u)();          /* idle unless explicitly commanded */
#endif
    ptr = p->spare[1];
    m = mod_check(ptr, (const struct ram_module *)(ptr >= MOD_LO && ptr <= MOD_HI - 16u ? ptr : MOD_LO));
    if (m && m->tick)
        ((void (*)(void))m->tick)();
}
