#ifndef ID5100_MODULE_UI_H
#define ID5100_MODULE_UI_H

#include "plat.h"

#define MODULE_UI_MAGIC 0x524d5531u /* RMU1 */
#define MODULE_UI_ABI 1u
#define MODULE_UI_HEADER_BYTES 20u
#define MODULE_UI_MARKER "Module UI"

enum module_ui_event {
    MODULE_UI_PREVIOUS = 1,
    MODULE_UI_NEXT,
    MODULE_UI_SELECT,
    MODULE_UI_BACK,
    MODULE_UI_STATUS
};

enum module_ui_result {
    MODULE_UI_PASS,
    MODULE_UI_CONSUMED,
    MODULE_UI_READ_STATUS
};

struct ram_ui_module {
    struct ram_module base;
    uint32_t input;
};

/* Only call with an aligned, readable header inside the module reservation. */
static inline int module_ui_header_ok(const struct ram_ui_module *module,
                                     uint32_t base, uint32_t end)
{
    return (base & 3u) == 0 && end >= base && end - base > MODULE_UI_HEADER_BYTES &&
        module->base.magic == MODULE_UI_MAGIC && module->base.version == MODULE_UI_ABI &&
        module->base.page >= base + MODULE_UI_HEADER_BYTES && module->base.page < end &&
        !module->base.tick &&
        module->input >= base + MODULE_UI_HEADER_BYTES && module->input < end;
}

#ifdef INTEGRATED_BUILD
static inline const struct ram_ui_module *active_ui_module(void)
{
    const volatile struct plat_pool *pool = (const volatile struct plat_pool *)PLAT_POOL;
    uint32_t base = pool->spare[1];
    const struct ram_ui_module *module;
    if (base < MOD_LO || base > MOD_HI - MODULE_UI_HEADER_BYTES || (base & 3u)) return 0;
    module = (const struct ram_ui_module *)base;
    return module_ui_header_ok(module, base, MOD_HI) ? module : 0;
}
#endif

#endif
