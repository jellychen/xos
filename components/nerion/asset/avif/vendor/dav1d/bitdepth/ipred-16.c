/**
 * @file ipred-16.c
 * @brief Compile the dav1d ipred kernel for 16-bit sample storage.
 */

#define BITDEPTH 16
#include "../src/ipred_tmpl.c"
