#define DATAFLASH_HOST_TEST
#include "dataflash.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct flash_context dataflash_test_context;
static uint16_t entry,read_enable,write_enable,ram_enable,blank,blank_count,clock_setting;
static uint8_t status=0x80,we=2,mode,owned_header,error_irq=0x9b;
static unsigned writes,erase_commands,program_commands,data_words;
static uint16_t first_word;
uint8_t dataflash_rd8(uint32_t a)
{
    if(a==STATUS0)return status;
    if(a==STATUS1||a==FASTAT||a==FRDYIE)return 0;
    if(a==FWEPROR)return we;
    if(a==0x7fc411)return error_irq;
    if(a==FMODR)return mode;
    if(a>=DF0&&a<DF1+8192u){
        static const uint8_t header[]={'A','P','S','1',0,1,0,128};
        unsigned off=(a-DF0)%8192u;
        return owned_header&&off<8?header[off]:255;
    }
    assert(!"unexpected read");return 0;
}
uint16_t dataflash_rd16(uint32_t a)
{
    if(a==FENTRY)return entry;
    if(a==DFLRE)return read_enable;
    if(a==DFLWE)return write_enable;
    if(a==FCURAME)return ram_enable;
    if(a==0x7fffe8)return clock_setting;
    if(a==0x7fffce)return blank;
    if(a==0x7fffca)return blank_count;
    if(a>=0xfeffe000u)return 0x1234;
    assert(!"unexpected word read");return 0;
}
void dataflash_wr8(uint32_t a,uint8_t v)
{
    ++writes;
    if(a==0x7fc411){error_irq=v;return;}
    if(a==FWEPROR){we=v;return;}if(a==FMODR){mode=v;return;}
    assert(a>=DF0&&a<DF1+128u); /* no code/boot/EEPROM programming address */
    if(v==0x20)++erase_commands;
    if(v==0xe8)++program_commands;
}
void dataflash_wr16(uint32_t a,uint16_t v)
{
    ++writes;
    if(a==FENTRY){entry=v&0xffu;return;}
    if(a==DFLRE){read_enable=v&15u;return;}
    if(a==DFLWE){write_enable=v&15u;return;}
    if(a==FCURAME){ram_enable=v&1u;return;}
    if(a==0x7fffca){blank_count=v;return;}
    if(a==0x7fffe8){assert(v==50||v==0);clock_setting=v;return;}
    if(a==0x7fffb6){if(v==0xcc01){entry=0;status=0x80;}return;}
    if(a>=0x7f8000&&a<0x7fa000)return;
    assert(a>=DF0&&a<DF1+128u);
    if(v!=0x0f0f){if(!data_words)first_word=v;++data_words;}
}
static void fresh(void)
{
    memset(&dataflash_test_context,0,sizeof dataflash_test_context);
    entry=read_enable=write_enable=ram_enable=blank=blank_count=0;
    status=0x80;we=2;mode=owned_header=0;clock_setting=0;error_irq=0x9b;writes=erase_commands=program_commands=data_words=0;
}
int main(void)
{
    struct flash_context *c=&dataflash_test_context;uint8_t data[8]={'A','B','C','D','E','F','G','H'};unsigned before;
    fresh();entry=1;assert(!erase_start(c,0)&&!writes); /* never claim ROM P/E */
    fresh();we=1;assert(!erase_start(c,0)&&!writes); /* another writer */
    fresh();assert(!erase_start(c,2)&&!writes);
    fresh();blank=1;assert(erase_start(c,0));assert(poll(c)==0);assert(poll(c)==-1);
    assert(!erase_commands && c->diagnostic[4]==FLASH_OCCUPIED);finish(c);assert(!entry&&!write_enable&&we==2&&!c->owned);
    fresh();assert(erase_start(c,1));assert(poll(c)==0);assert(poll(c)==1);
    assert(!erase_commands&&write_enable==8&&!mode);
    before=writes;assert(!program8(c,0,0,data)&&!program8(c,1,1,data)&&!program8(c,1,128,data));assert(writes==before);
    assert(program8(c,1,0,data)&&program_commands==1&&data_words==4&&first_word==0x4142);
    assert(poll(c)==1);finish(c);assert(!entry&&!write_enable&&we==2&&!read_enable&&!ram_enable&&error_irq==0x9b&&!clock_setting);
    fresh();blank=1;owned_header=1;assert(erase_start(c,0));poll(c);poll(c);assert(erase_commands==1);finish(c);
    fresh();assert(erase_start(c,0));entry=1;before=writes;finish(c);assert(c->failed&&writes==before&&!aprs_dataflash_safe());
    puts("data flash: ownership/bounds, unknown-block refusal, DB2/3-only erase, byte order and restoration passed");return 0;
}
