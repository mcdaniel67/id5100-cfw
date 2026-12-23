/* The simplest SCI4 DTC for host tests: a frame leaves the moment it is
 * started. Include after link0.c. test_fast.c has the realistic model. */
#pragma once
void host_tdr(uint8_t b) { host_tx(b); }
static void host_dtc_kick(void) {
    for (; txrec.cra; txrec.cra--) host_tx(registers[txrec.sar++]);
}
