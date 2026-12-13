/**
 * @file ipred-prepare-16.c
 * @brief Compile the dav1d ipred prepare kernel for 16-bit sample storage.
 */

#define BITDEPTH 16
#include "../src/ipred_prepare_tmpl.c"
