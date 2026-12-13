/**
 * @file loopfilter-16.c
 * @brief Compile the dav1d loopfilter kernel for 16-bit sample storage.
 */

#define BITDEPTH 16
#include "../src/loopfilter_tmpl.c"
