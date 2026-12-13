/**
 * @file cdef-8.c
 * @brief Compile the dav1d cdef kernel for 8-bit sample storage.
 */

#define BITDEPTH 8
#include "../src/cdef_tmpl.c"
