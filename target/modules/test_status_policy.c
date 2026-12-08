#include <assert.h>
#include <string.h>
#include "status/status.c"
static void wr32(uint32_t addr, uint32_t value)
{
    status_test_ram[addr] = (uint8_t)(value >> 24);
    status_test_ram[addr+1] = (uint8_t)(value >> 16);
    status_test_ram[addr+2] = (uint8_t)(value >> 8);
    status_test_ram[addr+3] = (uint8_t)value;
}
int main(void)
{
    uint8_t buf[PAGE_BYTES]; struct overlay o={0};
    const uint8_t record[12]={47,0x41,0xdc,'N',122,0x4f,0xba,'W',0,0,0x0f,0x32};
    memset(buf,' ',sizeof buf);
    memcpy(buf+PAGE_HDR+PAGE_COLS+7,"CPU M",5);
    memcpy(status_test_ram+FIX_LAT,record,12);
    status_test_ram[FIX_STATE]=3;
    status_test_ram[FIX_MODE]=0;
    status_test_ram[0x13b7f]=status_test_ram[0x13b80]=status_test_ram[0x13b81]=255;
    page(buf,&o);
    assert(memcmp(row(buf,2),"NO FIX",6)==0);
    status_test_ram[FIX_MODE]=2; status_test_ram[0x13b7f]=1;
    status_test_ram[0x13b80]=0; status_test_ram[0x13b81]=48;
    page(buf,&o);
    assert(memcmp(row(buf,2),"GPS POLICY OK",13)==0);
    status_test_ram[FIX_LAT+8]=0x7f;
    memset(status_test_ram+FIX_LAT+9,255,3);
    page(buf,&o);
    assert(memcmp(row(buf,2),"NO FIX",6)==0);
    wr32(RUN_POOL + R_MAGIC, BEACON_STATUS_MAGIC);
    status_test_ram[RUN_POOL+R_REV+1] = BEACON_STATUS_TIMED_REV;
    wr32(RUN_POOL+R_ARMED, 1);
    wr32(RUN_POOL+R_NOW_MS, UINT32_MAX-999u);
    wr32(RUN_POOL+R_PASSES, 123456u); /* deliberately unrelated to wall time */
    wr32(RUN_POOL+R_NEXT, 179000u);
    page(buf,&o);
    assert(memcmp(row(buf,0),"APRS ARMED  next ~3:00",21)==0);
    wr32(RUN_POOL+R_ARMED, 0);
    status_test_ram[RUN_POOL+R_PHASE] = BEACON_PHASE_STREAM;
    page(buf,&o);
    assert(memcmp(row(buf,0),"APRS TX SENDING",15)==0);
    status_test_ram[RUN_POOL+R_REV+1] = 99;
    page(buf,&o);
    assert(memcmp(row(buf,0),"APRS RUNNER NOT LOADED",22)==0);
    return 0;
}
