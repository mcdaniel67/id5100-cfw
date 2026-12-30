#ifndef ID5100_HOME_KEY_H
#define ID5100_HOME_KEY_H
#include <stdint.h>

/* Preference 0 keeps F-3's last key. 1..14 run left to right from F-1.
 * Positions exclude the F header. See notes/APRS-UI.md for the display
 * layout and modules/link0/link0.c softkey_allowed for touch codes. */
static inline unsigned home_key_page(unsigned key)
{
    return key > 14u ? 0u : key ? 1u + (key - 1u) / 5u : 3u;
}

static inline unsigned home_key_column(unsigned key)
{
    return key ? (key - 1u) % 5u : 4u;
}

static inline unsigned home_key_addr(unsigned key)
{
    return key > 14u ? 0u : 0xe2du + 5u * home_key_column(key);
}

static inline unsigned home_key_code(unsigned key)
{
    /* Only F-3 position 5 is qualified for blank-key APRS operation. */
#ifndef APRS_HOME_KEY_TRIAL
    if (key) return 0;
#endif
    return key > 14u ? 0u : 0x13u + home_key_column(key);
}

static inline unsigned home_key_header(unsigned key, unsigned i)
{
    unsigned page = home_key_page(key);
    if (!page || i >= 5u) return 0;
    return i == 2u ? '0' + page : (unsigned)"F-   "[i];
}

/* Accept a blank stock key or our marker, including its status byte. */
static inline int home_key_label_ok(const uint8_t label[5])
{
    unsigned blank = 1, ours = 1;
    for (unsigned i = 0; i < 4; ++i) {
        if (label[i] != ' ') blank = 0;
        if (label[i] != (uint8_t)"APRS"[i]) ours = 0;
    }
    uint8_t c = label[4];
    return (blank && c == ' ') ||
           (ours && (c == ' ' || c == 'A' || c == 'B' || c == '!'));
}

void aprs_home_badge_at(char band, unsigned key);
void aprs_home_badge(char band);

#endif
