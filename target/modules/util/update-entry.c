/* One-shot host entry to the stock MAIN update listener.
 * The stock loader already requests this boot by clearing 8C289 before
 * triggering a watchdog reset. See notes/PLATFORM-UPDATES.md. */
#include <stdint.h>
#include "../../platform/plat.h"
#include "../../service/runner.h"
#include "../../settings/runtime.h"

#define REG8(a) (*(volatile uint8_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))

static uint8_t stock_flags(uint32_t addr) __attribute__((noipa));
static uint8_t stock_flags(uint32_t addr) { return REG8(addr); }

__attribute__((section(".text.entry")))
uint32_t util_entry(void)
{
    const volatile struct beacon_status *runner = (const volatile struct beacon_status *)BEACON_STATUS_ADDR;
    const volatile struct aprs_settings *settings = (const volatile struct aprs_settings *)APRS_SETTINGS_ADDR;
    uint32_t psw;

    __asm__ volatile("mvfc psw,%0\n\tclrpsw i" : "=r"(psw) :: "memory");
    if (REG32(PLAT_POOL) != PLAT_MAGIC || REG32(0x1c3f0u) != 0x53564331u ||
        runner->magic != BEACON_STATUS_MAGIC || runner->rev != BEACON_STATUS_TIMED_REV ||
        settings->magic != APRS_SETTINGS_MAGIC || REG8(0x8c289u) != 2u ||
        REG8(0x12036u) != 0 || REG8(0x12037u) != 3u) {
        __asm__ volatile("mvtc %0,psw" :: "r"(psw) : "memory");
        return 1;
    }

    if (runner->phase != BEACON_PHASE_IDLE || runner->armed ||
        (runner->flags & (BEACON_MANUAL | BEACON_PENDING)) || settings->save_requested ||
        REG8(0x1c3f8u) || REG8(0x11d3bu) || (REG8(0x12422u) & 0x80u) ||
        REG8(0x11fddu) || (stock_flags(0x675u) & 0x80u) || (stock_flags(0x695u) & 0x80u)) {
        __asm__ volatile("mvtc %0,psw" :: "r"(psw) : "memory");
        return 2;
    }

    REG8(0x8c289u) = 0;
    REG16(0x88028u) = 0xa5ffu;
    REG16(0x88028u) = 0x5afeu;
    REG16(0x8802au) = 0x5a5fu;
    for (;;) { }
}
