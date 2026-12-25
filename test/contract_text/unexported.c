#include "weivel/description.h"

const weivel_standard_description *compare_unexported(const char *id);

/** Every description of the library is one it exports. */
const weivel_standard_description *compare_unexported(const char *id) {
    (void)id;
    return 0;
}
