/* Demo RAM module: a bouncing ball and a frame counter on the overlay line
 * of the version page. Upload: tools/dbg.py load target/modules/build/hello.bin */
#include "../../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);

MODULE_HEADER(1, page);

static uint32_t frame;

void page(uint8_t *buf, struct overlay *o)
{
    static const char tag[] = " NI7O   ";
    /* the version page is a 9-byte header + 7 rows x 26 chars (fff335d5);
     * row 6 is blank. o is unused: the flashed overlay's line/col math is
     * 32-column and only lines up by arithmetic. */
    uint8_t *line = buf + 9 + 26 * 6;
    unsigned w = 10, i, pos, period = 2 * (w - 1);
    (void)o;
    uint32_t n = ++frame, t = n / 30;               /* ~307 calls/s -> ~10 ball steps/s */

    pos = t % period;
    if (pos >= w) pos = period - pos;               /* bounce */
    line[0] = '[';
    for (i = 0; i < w; i++) line[1 + i] = (uint8_t)(i == pos ? 'o' : ' ');
    line[1 + w] = ']';                              /* cols 0-11 */
    for (i = 0; tag[i]; i++) line[12 + i] = (uint8_t)tag[i];   /* cols 12-19 */
    for (i = 0; i < 6; i++) {                       /* cols 20-25: frame counter */
        line[25 - i] = (uint8_t)('0' + n % 10);
        n /= 10;
    }
}
