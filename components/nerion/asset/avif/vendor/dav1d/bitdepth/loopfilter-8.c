/**
 * @file loopfilter-8.c
 * @brief Compile the dav1d loopfilter kernel for 8-bit sample storage.
 */

#define BITDEPTH 8
#include "../src/loopfilter_tmpl.c"
