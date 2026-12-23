/* Private service reservations inside the existing platform/beacon pool. */
#ifndef ID5100_SERVICE_LAYOUT_H
#define ID5100_SERVICE_LAYOUT_H
#include "runner.h"
#include "service.h"
#include "clock.h"
#include "../ui/aprs_target.h"
#include "../settings/runtime.h"
#include "../ui/aprs_editor.h"
#include "packet_slot.h"
#include "../link_msg.h"
#define APRS_SERVICE_ADDR 0x0001c360u
typedef char service_after_runner[
    BEACON_STATUS_ADDR + sizeof(struct beacon_status_timed) <= APRS_SERVICE_ADDR ? 1 : -1];
typedef char service_before_clock[
    APRS_SERVICE_ADDR + sizeof(struct aprs_service) <= APRS_CLOCK_ADDR ? 1 : -1];
typedef char clock_before_modulator[
    APRS_CLOCK_ADDR + sizeof(struct aprs_clock_state) <= 0x1c400u ? 1 : -1];
typedef char ui_after_clock[
    APRS_CLOCK_ADDR + sizeof(struct aprs_clock_state) <= APRS_UI_ADDR ? 1 : -1];
typedef char ui_before_cookie[
    APRS_UI_ADDR + sizeof(struct aprs_ui_state) <= 0x1c3f0u ? 1 : -1];
typedef char settings_after_packet[0x1c680u+sizeof(struct aprs_packet)<=APRS_SETTINGS_ADDR?1:-1];
typedef char editor_after_settings[APRS_SETTINGS_ADDR+sizeof(struct aprs_settings)<=APRS_EDITOR_ADDR?1:-1];
typedef char editor_before_module[APRS_EDITOR_ADDR+sizeof(struct aprs_editor)<=APRS_HEARD_ADDR?1:-1];
typedef char heard_before_module[APRS_HEARD_ADDR+sizeof(struct aprs_heard)<=0x1d000u?1:-1];
/* Phone TNC state sits between the staged slot metadata and its packed symbols. */
typedef char msg_state_after_slot[
    APRS_SLOT_ADDR + sizeof(struct aprs_packet_slot) <= LINK_MSG_STATE_ADDR ? 1 : -1];
typedef char msg_state_before_packed[
    LINK_MSG_STATE_ADDR + sizeof(struct link_msg_state) <= APRS_SLOT_PACKED ? 1 : -1];
#endif
