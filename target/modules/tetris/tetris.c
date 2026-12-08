/* RAM module: sideways self-playing Tetris on the version page, full time.
 * Same code as the chaos reel, built with ONLY_TETRIS.
 * Upload: tools/dbg.py load target/modules/build/tetris.bin */
#define ONLY_TETRIS
#define STEP 24          /* 20% slower descent than the reel: ~12.8 moves/s */
#include "../chaos/chaos.c"
