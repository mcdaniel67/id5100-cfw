#ifndef ID5100_APRS_HEAD_DRAW_H
#define ID5100_APRS_HEAD_DRAW_H

void aprs_head_rect(void *, unsigned x, unsigned y, unsigned width, unsigned height, unsigned color);
void aprs_head_text(void *, unsigned x, unsigned y, unsigned color, const char *text);

#endif
