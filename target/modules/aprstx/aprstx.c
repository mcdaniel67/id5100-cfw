/* RAM orchestrator for one bounded APRS burst.
 *
 * Owns the sequencing the cave deliberately does not: key through the stock
 * arbiter, enter the stock audio route (the proven unmute path for RF), start
 * one frame from the cave, wait for packet completion, leave the route and
 * release. The cave keeps the refill ISR and the frame begin.
 *
 * Commands: 1 = the fixed bench frame, 2 = the validated staged packet
 * (descriptor at 0x1C480, published by tools/aprsctl.py stage). 0xFF aborts
 * modulation and releases; it never retries TX.
 *
 * Firmware ABI comes from the RAM record aprs_beacon_reset() publishes at
 * BEACON_API_ADDR, so cave code addresses may move between builds. The 1.29
 * build predates that record and keeps its pinned, signature-checked entry
 * points. No GPIO writes, no stock state-bit pokes. */
#include "../../platform/plat.h"
#include "../../aprs_fixed.h"
void page(uint8_t *,struct overlay *);
void tick(void);
MODULE_HEADER_HOOKS(1,page,tick);
#define CORE 0x1c400u
#define CMD 0x1c440u
#define SLOT 0x1c480u
#define TX_REQUEST 0xfff44506u
#define ROUTE_ON 0xfff1b65au
#define ROUTE_OFF 0xfff1b545u
#define BAND 0xfff45941u
#define V129_BEGIN 0xfffcde99u
#define V129_ABORT 0xfffcded7u

enum { IDLE, KEY, ROUTE, STREAM, RELEASE, DONE, FAULT };
enum { OK, ABI_BAD, BUSY, KEY_TIMEOUT, ROUTE_TIMEOUT, LOST, STALL, DEADLINE,
       STOPPED, STALE };
uint8_t aprstx_cmd;
volatile uint8_t aprstx_phase, aprstx_fault, aprstx_mode;
volatile uint32_t aprstx_started, aprstx_streamed, aprstx_finished;
volatile uint8_t aprstx_trace[16][12], aprstx_trace_count;
static uint32_t begin_fn, dyn_begin_fn, abort_fn, ready_fn;
static uint8_t has_dynamic, mode, owned_tx, owned_route, outcome, band;
static uint32_t entered, last_isr, stall;

#ifdef MODULE_HOST_TEST
static uint8_t ram[0x90000];
static uint32_t passes;
static uint8_t host_abi, host_dynamic, host_ready, host_route_disabled;
static unsigned host_asserts, host_releases, host_begins, host_aborts, host_dyn_begins;
static uint8_t rd(uint32_t a) { return a<sizeof ram?ram[a]:0; }
static uint32_t now(void) { return passes++; }
static uint16_t reg16(uint32_t a) { return (uint16_t)(((unsigned)rd(a)<<8)|rd(a+1)); }
static uint32_t reg32(uint32_t a)
{ return ((uint32_t)rd(a)<<24)|((uint32_t)rd(a+1)<<16)|((uint32_t)rd(a+2)<<8)|rd(a+3); }
static int ready(void) { return host_dynamic && host_ready; }
static void request(uint8_t value)
{
    if(value) { ++host_asserts; ram[0x12422]=0xc0; ram[0x65c]=0xc0; }
    else { ++host_releases; ram[0x12422]=0; ram[0x65c]=0; }
}
static void call(uint32_t fn)
{
    if(fn==ROUTE_ON && !host_route_disabled) {
        ram[0xe686]=0x4c; ram[0xad09]=0x78; ram[0x8c030]=8;
        ram[0x10319]=0; ram[0x1034b]=1; ram[0x880c4]=0xdf;
        ram[0x88148]=0; ram[0x88149]=189; ram[0x881a8]=1; ram[0x881a9]=123;
    }
    if(fn==ROUTE_OFF) { ram[0xe686]=0; ram[0xad09]&=0xef; ram[0x8c030]=0; ram[0x10319]=0x30; }
}
static void abort_call(void) { ++host_aborts; ram[CORE+16]=0; }
static uint8_t get_band(void) { return 1; }
static int begin(void)
{ if(mode==2) ++host_dyn_begins; else ++host_begins;
  ram[CORE+16]=1; ram[CORE+17]=0; return 1; }
#else
static uint8_t rd(uint32_t a) __attribute__((noipa));
static uint8_t rd(uint32_t a) { return *(volatile uint8_t *)a; }
static uint32_t now(void) { return ((volatile struct plat_tick *)TICK_ADDR)->passes; }
static uint16_t reg16(uint32_t a) { return *(volatile uint16_t *)a; }
static uint32_t reg32(uint32_t a) { return *(volatile uint32_t *)a; }
static int ready(void) { return ready_fn ? ((int (*)(void))ready_fn)() : 0; }
static void request(uint8_t value) { ((void (*)(uint8_t))TX_REQUEST)(value); }
static void call(uint32_t fn) { ((void (*)(void))fn)(); }
static void abort_call(void) { ((void (*)(void))abort_fn)(); }
static uint8_t get_band(void) { return ((uint8_t (*)(void))BAND)(); }
/* Command 2 must go through the staged begin: the record publishes both,
 * and they are different functions (the fixed one ignores the slot). */
static int begin(void)
{ return ((int (*)(uint8_t))(mode==2 ? dyn_begin_fn : begin_fn))(band); }
#endif
/* Cave entry points are not aligned: `rts` is a one-byte RX instruction, so
 * this build really does start _aprs_fixed_abort at 0xFFFCE031. */
static int in_cave(uint32_t fn) __attribute__((unused));
static int in_cave(uint32_t fn)
{ return fn >= APRS_CAVE_START && fn < APRS_CAVE_END; }
/* 1.29: pinned, byte-checked entry points and no staged-packet support.
 * Later builds: the RAM record, so only its magic/rev gates a call. */
static int abi_ok(void)
{
#ifdef MODULE_HOST_TEST
    begin_fn = V129_BEGIN; dyn_begin_fn = 0; abort_fn = V129_ABORT; ready_fn = 0;
    has_dynamic = host_dynamic;
    return host_abi;
#else
    static const uint8_t version[8]={'1','.','2','9','-','E','0','0'};
    static const uint8_t sig[12]={0xa7,0x7e,0x01,0x61,0x17,0x5b,0x40,0xfb,0x32,0x24,0x37,0x08};
    static const uint8_t abort_sig[12]={0x01,0x01,0xc4,0x00,0xee,0x74,0x05,0xe4,0xed,0x50,0x52,0x53};
    volatile const struct beacon_api *api =
        (volatile const struct beacon_api *)BEACON_API_ADDR;
    unsigned i, v129=1;
    for(i=0;i<8;++i) if(rd(0xfff00480u+i)!=version[i]) { v129=0; break; }
    if(v129) {
        for(i=0;i<12;++i) if(rd(V129_BEGIN+i)!=sig[i] || rd(V129_ABORT+i)!=abort_sig[i]) return 0;
        begin_fn=V129_BEGIN; dyn_begin_fn=0; abort_fn=V129_ABORT; ready_fn=0; has_dynamic=0;
        return reg32(PLAT_POOL)==PLAT_MAGIC;
    }
    if(api->magic!=BEACON_API_MAGIC || api->rev!=BEACON_API_REV) return 0;
    has_dynamic=(api->flags&BEACON_API_DYNAMIC)?1:0;
    begin_fn=api->fixed_begin; dyn_begin_fn=api->begin; abort_fn=api->abort;
    ready_fn=has_dynamic?api->ready:0; dyn_begin_fn=has_dynamic?dyn_begin_fn:0;
    if(!in_cave(begin_fn) || !in_cave(abort_fn)) return 0;
    if(has_dynamic && (!in_cave(ready_fn) || !in_cave(dyn_begin_fn))) return 0;
    return reg32(PLAT_POOL)==PLAT_MAGIC;
#endif
}
static int keyed(void)
{ return (rd(0x12422)&0x80) && (rd(0x65c)&0x80) && rd(0x11fdd)==0; }
static void enter(uint8_t phase,uint32_t pass) { aprstx_phase=phase; entered=pass; }
static void finish(uint8_t fault,uint32_t pass)
{
    /* Never disturb someone else's request when this module is idle. */
    if (owned_tx && rd(CORE+16)) abort_call();
    if (owned_route) { call(ROUTE_OFF); owned_route=0; }
    outcome=fault; aprstx_fault=fault;
    if(owned_tx) { request(0); enter(RELEASE,pass); }
    else enter(fault?FAULT:DONE,pass);
}
void tick(void)
{
    uint32_t pass=now(),count;
    uint8_t cmd=aprstx_cmd;
    aprstx_cmd=0;
    if(cmd==0xff && owned_tx) { finish(STOPPED,pass); return; }
    if(aprstx_phase==IDLE) {
        if(cmd!=1 && cmd!=2) return;
        if(!abi_ok()) { finish(ABI_BAD,pass); return; }
        if(rd(CMD) || rd(CORE+16) || (rd(0x12422)&0x80) || rd(0x11fdd) ||
           (rd(0xe686)&0xf1) || (rd(0xe687)&0x40) || rd(0x10319)!=0x30 ||
           (rd(0xad09)&0x13) || rd(0x1400c) ||
           (rd(0xacfc) && (rd(0x12429)&0x40))) { finish(BUSY,pass); return; }
        /* Refuse a staged packet the firmware would reject, before keying. */
        if(cmd==2 && !ready()) { finish(has_dynamic?STALE:ABI_BAD,pass); return; }
        band=get_band();
        if(band>=4) { finish(BUSY,pass); return; }
        mode=cmd; aprstx_mode=mode;
        aprstx_started=pass; owned_tx=1;
        request(1); enter(KEY,pass); return;
    }
    if(aprstx_phase==DONE || aprstx_phase==FAULT) return;
    if(aprstx_phase==RELEASE) {
        request(0);
        if(!(rd(0x12422)&0x80)) {
            owned_tx=0; aprstx_finished=pass; enter(outcome?FAULT:DONE,pass);
        } else if((uint32_t)(pass-entered)>300u) {
            /* Remain in release: keep asking stock to release; never retry TX. */
            aprstx_fault=DEADLINE;
        }
        return;
    }
    if((uint32_t)(pass-aprstx_started)>1800u) { finish(DEADLINE,pass); return; }
    request(1);                         /* proven per-pass hold contract */
    if(aprstx_phase==KEY) {
        if(keyed()) { call(ROUTE_ON); owned_route=1; enter(ROUTE,pass); }
        else if((uint32_t)(pass-entered)>250u) finish(KEY_TIMEOUT,pass);
        return;
    }
    if(!keyed()) { finish(LOST,pass); return; }
    if(aprstx_phase==ROUTE) {
        if((rd(0xe686)&0x40) && (rd(0xad09)&0x10) && (rd(0x8c030)&8) &&
           rd(0x10319)<=15 && rd(0x1034b) && (rd(0x880c4)&0x80) &&
           reg16(0x88148)==189 && reg16(0x881a8)==379) {
            /* The packet must still match live RAM at the instant we start. */
            if(mode==2 && !ready()) { finish(STALE,pass); return; }
            if(!begin()) { finish(ABI_BAD,pass); return; }
            last_isr=reg32(CORE+4); stall=0;
            aprstx_streamed=pass; enter(STREAM,pass);
        } else if((uint32_t)(pass-entered)>250u) finish(ROUTE_TIMEOUT,pass);
        return;
    }
    if(aprstx_phase==STREAM) {
        if(aprstx_trace_count<16) {
            volatile uint8_t *r=aprstx_trace[aprstx_trace_count++];
            r[0]=rd(CORE+16); r[1]=rd(CORE+17); r[2]=rd(CORE+26);
            r[3]=rd(0xe686); r[4]=rd(0xe687); r[5]=rd(0x8c030);
            r[6]=rd(0x88144); r[7]=rd(0x88100); r[8]=rd(0x8720f);
            r[9]=rd(0x8707a); r[10]=rd(0x10319); r[11]=(uint8_t)reg32(CORE+4);
        }
        if(!(rd(0x8c030)&8) || rd(CORE+26)) { finish(LOST,pass); return; }
        if(rd(CORE+17) && !rd(CORE+16)) { finish(OK,pass); return; }
        count=reg32(CORE+4);
        if(count!=last_isr) { last_isr=count; stall=0; }
        else if(++stall >= (count == 0 ? 160u : 8u)) finish(STALL,pass);
    }
}
void page(uint8_t *buf,struct overlay *o)
{
    static const char sig[]="CPU M", hex[]="0123456789ABCDEF";
    static const char label[]="APRS ROUTE S0 F0 M0";
    unsigned i;
    uint8_t *row=buf+PAGE_HDR+4*PAGE_COLS;
    (void)o;
    for(i=0;i<5;++i) if(buf[PAGE_HDR+PAGE_COLS+7+i]!=(uint8_t)sig[i]) return;
    for(i=0;i<PAGE_COLS;++i) row[i]=' ';
    for(i=0;i<sizeof label-1;++i) row[i]=(uint8_t)label[i];
    row[13]=(uint8_t)hex[aprstx_phase&15]; row[16]=(uint8_t)hex[aprstx_fault&15];
    row[20]=(uint8_t)hex[aprstx_mode&15];
}
#ifdef MODULE_HOST_TEST
void test_hooks(unsigned frame)
{ if(frame%5000u==0) aprstx_cmd=1; }
#endif
