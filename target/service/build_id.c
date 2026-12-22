#include "../build_id.h"
#ifndef CFW_RELEASE
#define CFW_RELEASE "dev"
#endif
#ifndef CFW_COMMIT
#define CFW_COMMIT "unknown"
#endif
typedef char release_fits[sizeof CFW_RELEASE <= 16 ? 1 : -1];
typedef char commit_fits[sizeof CFW_COMMIT <= 12 ? 1 : -1];
extern const struct build_id cfw_build_id;
const struct build_id cfw_build_id __attribute__((section(".build_id"), used)) = {
    BUILD_ID_MAGIC, CFW_RELEASE, CFW_COMMIT};
