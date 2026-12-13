/**
 * @file cdef-16.c
 * @brief Compile the dav1d cdef kernel for 16-bit sample storage.
 */

#define BITDEPTH 16
#include "../src/cdef_tmpl.c"
