/* RX610 manual R01UH0032EJ0120 chapters 26/27. DATA MAT ONLY.
 * DB2/DB3 (8 KiB each), BGO from code flash. No code/boot/EEPROM write API.
 * Enabled only in the separate persistent-storage candidate. */
#include "runtime.h"
#include "../ui/aprs_editor.h"
#define CTX_ADDR 0x1cbc0u
#define DF0 0x00104000u
#define DF1 0x00106000u
#define FENTRY 0x007fffb2u
#define STATUS0 0x007fffb0u
#define STATUS1 0x007fffb1u
#define DFLRE 0x007fc440u
#define DFLWE 0x007fc450u
#define FCURAME 0x007fc454u
#define FWEPROR 0x0008c289u
#define FMODR 0x007fc402u
#define FASTAT 0x007fc410u
#define FRDYIE 0x007fc412u
struct flash_context {
    uint8_t diagnostic[8]; /* DFL1, failure stage, FSTATR0, FSTATR1, FASTAT */
    uint32_t address;
    uint16_t saved_read,saved_ram,saved_blank,saved_clock;
    uint8_t saved_mode,saved_we,saved_errorirq,owned,phase,recognized,failed;
};
#ifdef DATAFLASH_HOST_TEST
extern uint8_t dataflash_rd8(uint32_t);
extern uint16_t dataflash_rd16(uint32_t);
extern void dataflash_wr8(uint32_t,uint8_t);
extern void dataflash_wr16(uint32_t,uint16_t);
extern struct flash_context dataflash_test_context;
#define C (&dataflash_test_context)
#define rd8 dataflash_rd8
#define rd16 dataflash_rd16
#define wr8 dataflash_wr8
#define wr16 dataflash_wr16
static uint32_t irq_save(void){return 0;}
static void irq_restore(uint32_t p){(void)p;}
static void reset_delay(void){}
#else
#define C ((struct flash_context *)CTX_ADDR)
static uint8_t rd8(uint32_t a) __attribute__((noipa));
static uint8_t rd8(uint32_t a){return *(volatile uint8_t *)a;}
static uint16_t rd16(uint32_t a) __attribute__((noipa));
static uint16_t rd16(uint32_t a){return *(volatile uint16_t *)a;}
static void wr8(uint32_t a,uint8_t v){*(volatile uint8_t *)a=v;}
static void wr16(uint32_t a,uint16_t v){*(volatile uint16_t *)a=v;}
static uint32_t irq_save(void){uint32_t p;__asm__ volatile("mvfc psw, %0\n\tclrpsw i":"=r"(p)::"memory");return p;}
static void irq_restore(uint32_t p){__asm__ volatile("mvtc %0, psw"::"r"(p):"memory","cc");}
static void reset_delay(void){volatile unsigned i;for(i=0;i<20000u;++i)__asm__ volatile("nop");} /* >35 us at 49.152 MHz */
#endif
static uint32_t addr(unsigned slot){return slot?DF1:DF0;}
static int ready(void){return (rd8(STATUS0)&0xf0u)==0x80u && !(rd8(STATUS1)&0x80u) && !rd8(FASTAT);}
enum {
    FLASH_OK, FLASH_PRECHECK, FLASH_READ_ENABLE, FLASH_READ_STATUS,
    FLASH_RAM_ENABLE, FLASH_WRITE_ENABLE, FLASH_ENTRY, FLASH_CLOCK,
    FLASH_BLANK, FLASH_OCCUPIED, FLASH_ERASE, FLASH_PROGRAM, FLASH_CLEANUP
};

static int failed_at(struct flash_context *c, uint8_t stage)
{
    c->diagnostic[4]=stage;
    c->diagnostic[5]=rd8(STATUS0);
    c->diagnostic[6]=rd8(STATUS1);
    c->diagnostic[7]=rd8(FASTAT);
    return 0;
}
static int read_record(void *ctx,unsigned slot,uint8_t *out)
{
    uint16_t saved, mask;unsigned i;
    struct flash_context *c=ctx;
    if(slot>1 || rd16(FENTRY) || !ready()) return failed_at(c,FLASH_PRECHECK);
    mask=(uint16_t)(slot?8u:4u);
    saved=rd16(DFLRE)&15u;
    wr16(DFLRE,(uint16_t)(0x2d00u|saved|mask));
    if(!(rd16(DFLRE)&mask)){
        wr16(DFLRE,(uint16_t)(0x2d00u|saved));
        return failed_at(c,FLASH_READ_ENABLE);
    }
    for(i=0;i<APRS_RECORD_BYTES;++i)out[i]=rd8(addr(slot)+i);
    wr16(DFLRE,(uint16_t)(0x2d00u|saved));
    return ready() || failed_at(c,FLASH_READ_STATUS);
}
static void finish(void *ctx)
{
    struct flash_context *c=ctx;
    if(!c->owned)return;
    /* Never reset or clear someone else's ROM P/E mode. */
    if(rd16(FENTRY)!=0x80u && rd16(FENTRY)!=0u){c->failed=1;failed_at(c,FLASH_CLEANUP);return;}
    if(!ready()) {
        wr16(0x007fffb6u,0xcc01u);reset_delay();wr16(0x007fffb6u,0xcc00u);
    }
    wr16(FENTRY,0xaa00u);
    if(rd16(FENTRY)){c->failed=1;failed_at(c,FLASH_CLEANUP);return;}
    wr16(DFLWE,0x1e00u);wr8(FWEPROR,c->saved_we);
    wr8(FMODR,c->saved_mode);wr16(0x007fffcau,c->saved_blank);
    wr16(0x007fffe8u,c->saved_clock);wr8(0x007fc411u,c->saved_errorirq);
    wr16(DFLRE,(uint16_t)(0x2d00u|c->saved_read));
    wr16(FCURAME,(uint16_t)(0xc400u|c->saved_ram));
    c->owned=0;c->phase=0;
}
static int erase_start(void *ctx,unsigned slot)
{
    struct flash_context *c=ctx;uint8_t record[128];unsigned i;uint32_t psw;
    c->diagnostic[4]=FLASH_OK;
    if(slot>1 || c->owned || c->failed || rd16(FENTRY) || !ready() ||
       (rd16(DFLWE)&15u) || rd8(FRDYIE) || rd8(FWEPROR)!=2u) return failed_at(c,FLASH_PRECHECK);
    if(!read_record(c,slot,record))return 0;
    c->recognized=record[0]=='A'&&record[1]=='P'&&record[2]=='S'&&record[3]=='1'&&
        record[4]==0&&record[5]==1&&record[6]==0&&record[7]==128;
    c->saved_read=rd16(DFLRE)&15u;c->saved_ram=rd16(FCURAME)&1u;
    c->saved_we=rd8(FWEPROR);c->saved_mode=rd8(FMODR);c->saved_blank=rd16(0x007fffcau);
    c->saved_clock=rd16(0x007fffe8u);c->saved_errorirq=rd8(0x007fc411u);
    c->address=addr(slot);c->owned=1;
    wr8(0x007fc411u,0); /* poll owned FCU errors; do not dispatch a stock error ISR */
    wr16(FCURAME,0xc401u);
    if(!(rd16(FCURAME)&1u)){
        failed_at(c,FLASH_RAM_ENABLE);finish(c);return 0;
    }
    for(i=0;i<8192u;i+=2u)wr16(0x007f8000u+i,rd16(0xfeffe000u+i));
    wr16(DFLWE,(uint16_t)(0x1e00u|(slot?8u:4u)));wr8(FWEPROR,1u);
    if((rd16(DFLWE)&15u)!=(slot?8u:4u) || rd8(FWEPROR)!=1u){
        failed_at(c,FLASH_WRITE_ENABLE);finish(c);return 0;
    }
    wr16(FENTRY,0xaa80u);
    if(rd16(FENTRY)!=0x80u){failed_at(c,FLASH_ENTRY);finish(c);return 0;}
    wr16(0x007fffe8u,50u); /* ceil(PCLK MHz), manual ch26.2.14 */
    psw=irq_save();wr8(c->address,0xe9);wr8(c->address,3);
    for(i=0;i<3;++i)wr16(c->address,0x0f0f);
    wr8(c->address,0xd0);irq_restore(psw);c->phase=1;return 1;
}
static int program8(void *ctx,unsigned slot,unsigned offset,const uint8_t *bytes)
{
    struct flash_context *c=ctx;unsigned i;uint32_t psw;
    if(slot>1 || offset>120u || offset%8u || !c->owned || c->phase ||
       c->address!=addr(slot) || rd16(FENTRY)!=0x80u || !ready())return 0;
    psw=irq_save();wr8(c->address+offset,0xe8);wr8(c->address+offset,4);
    for(i=0;i<8;i+=2u) {
        uint16_t word;
        /* A native word write to big-endian data memory must retain byte order. */
        word=(uint16_t)((unsigned)bytes[i]<<8|bytes[i+1]);
        wr16(c->address+offset+i,word);
    }
    wr8(c->address+offset,0xd0);irq_restore(psw);c->phase=4;return 1;
}
static int poll(void *ctx)
{
    struct flash_context *c=ctx;uint32_t psw;
    if(!c->owned || rd16(FENTRY)!=0x80u)return -1;
    if(!(rd8(STATUS0)&0x80u))return 0;
    if(!ready()){
        static const uint8_t stages[]={FLASH_ENTRY,FLASH_CLOCK,FLASH_BLANK,FLASH_ERASE,FLASH_PROGRAM};
        failed_at(c,stages[c->phase]);
        return -1;
    }
    if(c->phase==1){
        wr8(FMODR,(uint8_t)(c->saved_mode|0x10u));wr16(0x007fffcau,1u);
        psw=irq_save();wr8(c->address,0x71);wr8(c->address,0xd0);irq_restore(psw);
        c->phase=2;return 0;
    }
    if(c->phase==2){
        unsigned occupied=rd16(0x007fffceu)&1u;
        wr8(FMODR,c->saved_mode);
        if(!occupied){c->phase=0;return 1;} /* An erased block is ready to program. */
        if(!c->recognized){failed_at(c,FLASH_OCCUPIED);return -1;}
        psw=irq_save();wr8(c->address,0x20);wr8(c->address,0xd0);irq_restore(psw);
        c->phase=3;return 0;
    }
    c->phase=0;return 1;
}
const struct aprs_store_io *aprs_dataflash_io(void)
{
    static const struct aprs_store_io io={read_record,erase_start,program8,poll,finish};return &io;
}
void *aprs_dataflash_context(void)
{
    unsigned i;for(i=0;i<sizeof *C;++i)((uint8_t *)C)[i]=0;
    C->diagnostic[0]='D';C->diagnostic[1]='F';
    C->diagnostic[2]='L';C->diagnostic[3]='1';
    return C;
}
int aprs_dataflash_safe(void){return !C->failed;}
typedef char flash_context_fits[(CTX_ADDR+sizeof(struct flash_context)<=APRS_EDITOR_ADDR)?1:-1];
