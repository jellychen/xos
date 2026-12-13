/**
 * @file cdef-apply-8.c
 * @brief Compile the dav1d cdef apply kernel for 8-bit sample storage.
 */

#define BITDEPTH 8
#include "../src/cdef_apply_tmpl.c"
