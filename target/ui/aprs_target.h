#ifndef ID5100_APRS_UI_TARGET_H
#define ID5100_APRS_UI_TARGET_H
#include <stdint.h>
#ifdef APRS_F_SWAP
#if !defined(APRS_HOME_KEY_TRIAL) || !defined(APRS_STORAGE_ENABLE)
#error F swaps require the Home key picker and persistent settings
#endif
void aprs_home_boot(void);
#endif
#include "aprs_controls.h"
#define APRS_UI_ADDR 0x1c3a0u
#define APRS_UI_MAGIC 0x55495631u /* UIV1 */
struct aprs_ui_state {
    uint32_t magic;
    struct aprs_controls controls;
    uint8_t pending_open, owned;
    uint8_t displayed_command, module_press_claimed, reserved[1], pending_key;
    uint32_t opens, commands, suppressed;
    /* Appended fields keep the published offsets above stable.
     * open_depth is the screen-stack depth at our push; a stock screen pushed
     * over ours raises it, Back lowers it. suspends/resumes and last_screen/
     * last_depth are the evidence that distinguishes a stock overlay from an
     * operator leave. They are diagnostics: the owner reported flicker around
     * a TX, no MAIN screen push has been proven or observed. All u16 are
     * big-endian like the rest of RAM. */
    uint8_t open_depth, suspended;
    uint16_t suspends, resumes;
    uint16_t last_screen, last_depth;
};
typedef char aprs_ui_fits[(sizeof(struct aprs_ui_state) <= 0x50u) ? 1 : -1];
void aprs_ui_tick(void);
uint32_t aprs_ui_action(uint32_t event);
void aprs_ui_page(uint8_t *buf);
uint32_t aprs_menu_page(uint32_t, uint32_t, uint32_t, uint32_t);
#endif
