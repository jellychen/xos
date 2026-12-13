/**
 * @file cdef-apply-16.c
 * @brief Compile the dav1d cdef apply kernel for 16-bit sample storage.
 */

#define BITDEPTH 16
#include "../src/cdef_apply_tmpl.c"
