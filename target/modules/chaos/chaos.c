/* RAM module: a demo reel that takes over the whole version page.
 * Matrix rain, Game of Life, a bouncing NI7O, plasma and sideways
 * self-playing Tetris, about 5 s each (Tetris gets three scenes).
 * Page geometry (fff335d5): 9-byte header, then 7 rows x 26 characters.
 * Upload: tools/dbg.py load target/modules/build/chaos.bin */
#include "../../platform/plat.h"

void page(uint8_t *buf, struct overlay *o);

MODULE_HEADER(2, page);

#define W 26
#define H 7
#ifndef STEP
#define STEP 20          /* builder calls per animation step (~307/s -> ~15 fps) */
#endif
#define SCENE 75         /* steps per effect (~5 s) */

static uint8_t fb[H][W];
static uint8_t life[H][W], next[H][W];
static uint8_t drop[W], speed[W];
static uint32_t calls, steps, rng = 0x4E49374Fu;
static int bx = 3, by = 2, dx = 1, dy = 1;

static uint32_t rnd(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}

static void clear(uint8_t c)
{
    unsigned r, x;
    for (r = 0; r < H; r++) for (x = 0; x < W; x++) fb[r][x] = c;
}

static void put_text(int r, int x, const char *s)
{
    for (; *s; s++, x++)
        if (r >= 0 && r < H && x >= 0 && x < W) fb[r][x] = (uint8_t)*s;
}

static void matrix(int first)
{
    static const char glyphs[] = "NI7O0123456789ABCDEF<>*+=#@$%";
    unsigned x, r;
    if (first) {
        clear(' ');
        for (x = 0; x < W; x++) { drop[x] = (uint8_t)(rnd() % H); speed[x] = (uint8_t)(1 + rnd() % 3); }
    }
    for (r = H - 1; r > 0; r--)                     /* fade: shift trails down */
        for (x = 0; x < W; x++)
            fb[r][x] = fb[r - 1][x] == ' ' ? (fb[r][x] == ' ' ? ' ' : (rnd() & 3 ? fb[r][x] : ' ')) : fb[r][x];
    for (x = 0; x < W; x++) {
        if (steps % speed[x]) continue;
        drop[x] = (uint8_t)((drop[x] + 1) % (H + 4));
        for (r = 0; r < H; r++)
            if (fb[r][x] != ' ' && (rnd() & 1)) fb[r][x] = (uint8_t)glyphs[rnd() % (sizeof glyphs - 1)];
        if (drop[x] < H) fb[drop[x]][x] = (uint8_t)glyphs[rnd() % (sizeof glyphs - 1)];
        if (drop[x] >= 2 && drop[x] - 2 < H) fb[drop[x] - 2][x] = ' ';
    }
}

static void life_seed(void)
{
    unsigned r, x;
    for (r = 0; r < H; r++) for (x = 0; x < W; x++) life[r][x] = (uint8_t)((rnd() % 100) < 35);
}

static void game_of_life(int first)
{
    unsigned r, x, alive = 0;
    int dr, dc;
    if (first) life_seed();
    for (r = 0; r < H; r++)
        for (x = 0; x < W; x++) {
            unsigned n = 0;
            for (dr = -1; dr <= 1; dr++)
                for (dc = -1; dc <= 1; dc++)
                    if (dr || dc) n += life[(r + H + dr) % H][(x + W + dc) % W];
            next[r][x] = (uint8_t)(n == 3 || (n == 2 && life[r][x]));
            alive += next[r][x];
        }
    for (r = 0; r < H; r++)
        for (x = 0; x < W; x++) { life[r][x] = next[r][x]; fb[r][x] = life[r][x] ? '#' : ' '; }
    if (alive < 4) life_seed();                     /* extinct: reseed */
}

static void bounce(int first)
{
    unsigned r, x;
    if (first) clear(' ');
    for (r = 0; r < H; r++)                         /* trail decays */
        for (x = 0; x < W; x++)
            fb[r][x] = fb[r][x] == '*' ? '.' : (fb[r][x] == '.' ? ' ' : (fb[r][x] == ' ' ? ' ' : '*'));
    bx += dx; by += dy;
    if (bx <= 0 || bx >= W - 4) dx = -dx;
    if (by <= 0 || by >= H - 1) dy = -dy;
    if (bx < 0) bx = 0;
    if (bx > W - 4) bx = W - 4;
    if (by < 0) by = 0;
    if (by > H - 1) by = H - 1;
    put_text(by, bx, "NI7O");
}

static void plasma(int first)
{
    static const char shade[] = " .:-=+*#%@%#*+=-:. ";
    static const int8_t sinus[16] = { 0, 3, 5, 7, 8, 7, 5, 3, 0, -3, -5, -7, -8, -7, -5, -3 };
    unsigned r, x;
    (void)first;
    for (r = 0; r < H; r++)
        for (x = 0; x < W; x++) {
            int v = sinus[(x + steps) & 15] + sinus[(r * 3 + steps / 2) & 15]
                  + sinus[((x + r) * 2 + steps / 3) & 15];
            fb[r][x] = (uint8_t)shade[(unsigned)(v + 24) * (sizeof shade - 2) / 48];
        }
}


/* ---- sideways Tetris, self-playing: gravity pulls toward column 0 ---- */
static const uint16_t pieces[7] = {             /* 4x4 masks, row-major, bit 15 = r0c0 */
    0x0F00, 0x4E00, 0x6C00, 0xC600, 0x8E00, 0x2E00, 0x6600 };
static uint8_t board[H][W];
static uint16_t cur;                            /* current mask */
static int pr, px;                              /* piece top-left: row, column */
static int t_score, t_live;

static uint16_t rot(uint16_t m)                 /* rotate 4x4 mask 90 degrees */
{
    uint16_t out = 0;
    int r, c;
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            if (m & (0x8000 >> (r * 4 + c))) out |= (uint16_t)(0x8000 >> (c * 4 + (3 - r)));
    return out;
}

static int fits(uint16_t m, int r0, int x0)
{
    int r, c;
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            if (m & (0x8000 >> (r * 4 + c))) {
                int rr = r0 + r, xx = x0 + c;
                if (rr < 0 || rr >= H || xx < 0 || xx >= W || board[rr][xx]) return 0;
            }
    return 1;
}

static void stamp(uint16_t m, int r0, int x0, uint8_t v)
{
    int r, c;
    for (r = 0; r < 4; r++)
        for (c = 0; c < 4; c++)
            if (m & (0x8000 >> (r * 4 + c))) board[r0 + r][x0 + c] = v;
}

static int clear_columns(void)                  /* a full column is a "line" */
{
    int x, r, n = 0, y;
    for (x = 0; x < W; x++) {
        for (r = 0; r < H && board[r][x]; r++) {}
        if (r < H) continue;
        for (y = x; y < W - 1; y++)
            for (r = 0; r < H; r++) board[r][y] = board[r][y + 1];
        for (r = 0; r < H; r++) board[r][W - 1] = 0;
        x--; n++;
    }
    return n;
}

static int evaluate(void)                       /* higher is better */
{
    int r, x, holes = 0, maxh = 0, bump = 0, prev = -1;
    for (r = 0; r < H; r++) {
        int h = 0;
        for (x = W - 1; x >= 0; x--) if (board[r][x]) { h = x + 1; break; }
        for (x = 0; x < h; x++) if (!board[r][x]) holes++;
        if (h > maxh) maxh = h;
        if (prev >= 0) bump += h > prev ? h - prev : prev - h;
        prev = h;
    }
    return -holes * 40 - maxh * 6 - bump * 3;
}

static void spawn(void)
{
    uint16_t m = pieces[rnd() % 7], best_m = m;
    int k, r, best = -1000000, best_r = -1;
    for (k = 0; k < 4; k++, m = rot(m))
        for (r = -3; r < H; r++) {
            int x = W - 4, cleared, s;
            if (!fits(m, r, x)) continue;
            while (fits(m, r, x - 1)) x--;
            stamp(m, r, x, 1);
            { /* score with cleared columns, on a copy (static: UI task stacks are small) */
                static uint8_t save[H][W];
                int rr, xx;
                for (rr = 0; rr < H; rr++) for (xx = 0; xx < W; xx++) save[rr][xx] = board[rr][xx];
                cleared = clear_columns();
                s = evaluate() + cleared * 120;
                for (rr = 0; rr < H; rr++) for (xx = 0; xx < W; xx++) board[rr][xx] = save[rr][xx];
            }
            stamp(m, r, x, 0);
            if (s > best) { best = s; best_m = m; best_r = r; }
        }
    cur = best_m; pr = best_r; px = W - 4;
    if (best_r < -3 || !fits(cur, pr, px)) {    /* topped out: new game */
        int rr, xx;
        for (rr = 0; rr < H; rr++) for (xx = 0; xx < W; xx++) board[rr][xx] = 0;
        t_score = 0;
        cur = pieces[rnd() % 7]; pr = 1; px = W - 4;
    }
    t_live = 1;
}

static void tetris(int first)
{
    int r, x, c;
    if (first) {
        for (r = 0; r < H; r++) for (x = 0; x < W; x++) board[r][x] = 0;
        t_score = 0; t_live = 0;
    }
    if (!t_live) spawn();
    else if (fits(cur, pr, px - 1)) px--;
    else {
        stamp(cur, pr, px, 1);
        t_score += clear_columns();
        t_live = 0;
    }
    for (r = 0; r < H; r++)
        for (x = 0; x < W; x++) fb[r][x] = board[r][x] ? '#' : ' ';
    if (t_live)
        for (r = 0; r < 4; r++)
            for (c = 0; c < 4; c++)
                if ((cur & (0x8000 >> (r * 4 + c))) && pr + r >= 0 && pr + r < H && px + c < W)
                    fb[pr + r][px + c] = '@';
    {   /* score in the top-right corner */
        int v = t_score, i;
        for (i = 0; i < 3; i++) { fb[0][W - 1 - i] = (uint8_t)('0' + v % 10); v /= 10; }
    }
}

static int is_version_page(const uint8_t *buf)
{
    const uint8_t *l1 = buf + PAGE_HDR + PAGE_COLS + 7;    /* "CPU M" */
    return l1[0] == 'C' && l1[1] == 'P' && l1[2] == 'U' && l1[3] == ' ' && l1[4] == 'M';
}

void page(uint8_t *buf, struct overlay *o)
{
    unsigned r, x, scene;
    (void)o;
    if (!is_version_page(buf)) return;
    if (calls++ % STEP == 0) {
#ifdef ONLY_TETRIS
        unsigned slot = 4;                              /* Tetris, full time */
        int first = steps == 0;
        int title = steps < 12;
#else
        unsigned slot = (steps / SCENE) % 7;            /* 0-3 effects, 4-6 Tetris */
        int first = steps % SCENE == 0 && slot <= 4;
        int title = slot <= 4 && steps % SCENE < 12;
#endif
        static const char *const names[5] = { " MATRIX ", " LIFE ", " NI7O ", " PLASMA ", " TETRIS " };
        scene = slot < 4 ? slot : 4;
        switch (scene) {
        case 0: matrix(first); break;
        case 1: game_of_life(first); break;
        case 2: bounce(first); break;
        case 3: plasma(first); break;
        default: tetris(first); break;
        }
        if (title) put_text(0, 0, names[scene]);     /* title card */
        steps++;
    }
    for (r = 0; r < H; r++)
        for (x = 0; x < W; x++) buf[PAGE_HDR + r * W + x] = fb[r][x];
}
