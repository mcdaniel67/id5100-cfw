/* Reuse the synthetic flash backend and power-cut controls. The base suite's
 * home_key() exercises the old blank-only profile, with a different default. */
#define main blank_only_settings_suite
#include "test_settings.c"
#undef main
#include "../ui/f_codec.h"

static void check_layout(const uint8_t expected[8])
{
    uint8_t packed[8];
    aprs_layout_get(packed);
    assert(!memcmp(expected, packed, sizeof packed));
}

static void layout_saves(void)
{
    static const uint8_t origin[APRS_ORIGIN_BYTES] = {1,2,3};
    struct aprs_settings *s = aprs_settings_state();
    uint8_t map[15], initial[8], saved[8], next[8], tmp[8];
    for (int cut = 0; cut <= 128; ++cut) {
        fresh();
        aprs_settings_init();
        aprs_layout_get(initial);
        assert(f_unpack(map, initial) && map[2] == 14 && map[14] == 2);
        assert(f_layout_swap(map, 1, 12) && f_pack(saved, map));
        assert(!aprs_layout_save(saved, 0));
        assert(aprs_layout_save(saved, 1));
        settle(s);
        check_layout(saved);
        assert(aprs_layout_save(saved, 1) && !aprs_settings_busy());

        /* Unrelated saves keep both the APRS position and the other pair. */
        assert(aprs_settings_remote_set(1, 1));
        settle(s);
        aprs_settings_init();
        check_layout(saved);
        assert(aprs_settings_remember(APRS_RESUME_WORD(1,5), origin, 1));
        settle(s);
        aprs_settings_init();
        check_layout(saved);
        s->draft.interval_s = 420;
        assert(aprs_settings_save(1));
        settle(s);
        aprs_settings_init();
        check_layout(saved);

        /* Same APRS key, different layout. Mutating the caller's draft must
         * neither change the queued write nor publish unverified bytes. */
        assert(f_layout_swap(map, 10, 1) && f_pack(next, map));
        memcpy(tmp, next, sizeof tmp);
        assert(aprs_layout_save(tmp, 1) && aprs_settings_busy());
        memset(tmp, 0, sizeof tmp);
        assert(!aprs_layout_save(saved, 1));
        check_layout(saved);
        remaining = cut;
        aprs_settings_step(0, 1);
        check_layout(saved);
        settle(s);
        check_layout(cut < 128 ? saved : next);
        failed = 0;
        aprs_settings_init();
        check_layout(cut < 128 ? saved : next);
        assert(!aprs_layout_save(tmp, 1));
    }

    fresh();
    aprs_settings_init();
    assert(aprs_layout_save(saved, 1));
    settle(s);
    assert(aprs_layout_save(next, 1));
    aprs_settings_step(1, 1);
    aprs_settings_abort();
    check_layout(saved);
    assert(aprs_settings_remote_set(1, 1));
    settle(s);
    aprs_settings_init();
    check_layout(saved);

    /* CRC-valid but contradictory record. Honor the single APRS pin. */
    flash[s->journal.slot][93] = 4;
    aprs_origin_encode(flash[s->journal.slot], origin);
    aprs_settings_init();
    aprs_layout_get(tmp);
    assert(f_unpack(map, tmp) && map[3] == 14 && map[14] == 3 && map[1] == 1);
}

static void layout_positions(void)
{
    uint8_t map[15], packed[8];
    fresh();
    aprs_settings_init();
    f_layout_reset(map);
    assert(f_layout_swap(map, 0, 1));
    for (unsigned i = 0; i < 15; ++i) {
        assert(f_layout_swap(map, f_layout_dest(map, 14), i));
        assert(f_pack(packed, map));
        assert(aprs_layout_save(packed, 1));
        settle(aprs_settings_state());
        aprs_settings_init();
        check_layout(packed);
        assert(aprs_settings_home_key() == (i + 1) % 15);
        assert(aprs_settings_state()->journal.record[93] == i + 1);
    }
}

int main(void)
{
    codec();
    resume();
    remote_failures();
    resume_channels();
    powercuts();
    runtime();
    layout_saves();
    layout_positions();
    puts("F-list settings: legacy pin, all positions, isolation, carry-forward, abort and power cuts passed");
    return 0;
}
