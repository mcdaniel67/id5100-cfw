/* What this MAIN build is. The eight-byte version at FFF00480 is a fixed
 * family name (5100-E00); this record tells builds apart. tools/cfw_build.py
 * reads it from images and from the radio. */
#ifndef ID5100_BUILD_ID_H
#define ID5100_BUILD_ID_H
#define BUILD_ID_ADDR 0xfffcdd18u        /* integrated.ld, after the six API stubs */
#define BUILD_ID_MAGIC 0x43465731u       /* "CFW1" */
struct build_id {
    unsigned magic;
    char release[16];                    /* "2026.12 test", NUL padded */
    char commit[12];                     /* "255343f", with '+' if the tree was dirty */
};
typedef char build_id_size[sizeof(struct build_id) == 32 ? 1 : -1];
#endif
