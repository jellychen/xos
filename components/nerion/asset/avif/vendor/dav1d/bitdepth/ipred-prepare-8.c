/**
 * @file ipred-prepare-8.c
 * @brief Compile the dav1d ipred prepare kernel for 8-bit sample storage.
 */

#define BITDEPTH 8
#include "../src/ipred_prepare_tmpl.c"
