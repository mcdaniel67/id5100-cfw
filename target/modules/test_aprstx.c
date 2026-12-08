#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "aprstx/aprstx.c"
static void reset_test(void)
{
    memset(ram,0,sizeof ram); passes=0; host_abi=1; host_dynamic=0; host_ready=0;
    host_route_disabled=0;
    host_asserts=host_releases=host_begins=host_aborts=host_dyn_begins=0;
    begin_fn=dyn_begin_fn=abort_fn=ready_fn=0; has_dynamic=mode=0;
    owned_tx=owned_route=outcome=band=0; entered=last_isr=stall=0;
    aprstx_phase=aprstx_fault=aprstx_cmd=aprstx_mode=0; ram[0x10319]=0x30;
}
static void start(void)
{ aprstx_cmd=1; tick(); tick(); tick(); assert(aprstx_phase==STREAM && host_begins==1); }
static void complete(void)
{ ram[CORE+17]=1; ram[CORE+16]=0; tick(); tick();
  assert(aprstx_phase==DONE && !aprstx_fault && !ram[0xe686] && host_releases); }
int main(void)
{
    unsigned i;
    reset_test(); host_abi=0; aprstx_cmd=1; tick();
    assert(aprstx_fault==ABI_BAD && !host_asserts && !host_releases);
    reset_test(); ram[0x12422]=0x80; aprstx_cmd=1; tick();
    assert(aprstx_fault==BUSY && !host_asserts && !host_releases);
    reset_test(); start();
    complete();
    i=host_asserts; aprstx_cmd=1; tick(); assert(host_asserts==i);
    reset_test(); start(); for(i=0;i<160;++i) tick(); tick();
    assert(aprstx_phase==FAULT && aprstx_fault==STALL && host_aborts==1 && !owned_tx);
    reset_test(); start(); aprstx_cmd=0xff; tick(); tick();
    assert(aprstx_phase==FAULT && aprstx_fault==STOPPED && !owned_tx && !owned_route);
    reset_test(); host_route_disabled=1; aprstx_cmd=1;
    for(i=0;i<260;++i) tick();
    assert(aprstx_phase==FAULT && aprstx_fault==ROUTE_TIMEOUT && !owned_tx);

    assert(in_cave(0xfffcdd00) && in_cave(0xfffce031) && in_cave(0xffffbeff));
    assert(!in_cave(0xfffc0000) && !in_cave(0xffffbf00) && !in_cave(0));
    /* Staged packet (command 2): refused without the dynamic firmware, and
     * refused before keying when the staged snapshot no longer matches. */
    reset_test(); aprstx_cmd=2; tick();
    assert(aprstx_fault==ABI_BAD && !host_asserts && !host_releases);
    reset_test(); host_dynamic=1; aprstx_cmd=2; tick();
    assert(aprstx_fault==STALE && !host_asserts && !host_releases);
    /* Staged packet: key, route, one staged frame, release. */
    reset_test(); host_dynamic=1; host_ready=1; aprstx_cmd=2;
    tick(); tick(); assert(aprstx_phase==ROUTE);
    tick(); assert(aprstx_phase==STREAM && aprstx_mode==2);
    assert(host_dyn_begins==1 && host_begins==0);   /* staged begin, not the fixed one */
    complete();
    /* A packet that goes stale between key and start must never start. */
    reset_test(); host_dynamic=1; host_ready=1; aprstx_cmd=2;
    tick(); tick(); host_ready=0; tick();
    assert(host_begins==0 && host_releases==1);
    tick(); tick();
    assert(aprstx_phase==FAULT && aprstx_fault==STALE && !owned_tx && !owned_route);
    /* The fixed bench frame still works on a dynamic build, with no slot. */
    reset_test(); host_dynamic=1; host_ready=0; start(); complete();
    puts("aprstx: ABI/busy refuse, owned route, completion, no retry, stall, abort,"
         " route timeout, staged arm/stale/refusal passed");
    return 0;
}
