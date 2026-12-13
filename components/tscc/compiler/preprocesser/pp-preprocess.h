/**
 * @file pp-preprocess.h
 * @brief Public C interface for standalone GLSL and GLSL ES preprocessing.
 */

#ifndef TSCC_PREPROCESS_H
#define TSCC_PREPROCESS_H

#include "pp-preprocess-options.h"
#include "pp-preprocess-result.h"
#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Preprocesses a NUL-terminated GLSL or GLSL ES source string.
 *
 * The source and options are borrowed only during this call. Result strings are independently
 * allocated even when preprocessing returns 1. On -1 they may be null. Destroy the result after
 * either success or failure. Requests use isolated thread-local pools and may run concurrently.
 *
 * @param source Non-null NUL-terminated shader source, borrowed for the duration of the call.
 * @param options Optional borrowed options; null selects desktop GLSL 110 defaults. An explicit
 * version directive overrides the fallback mode.
 * External macros may be supplied through options->defines_ and options->define_count_. Use
 * TSCC_PREPROCESS_DEFINE_INIT for an overridable definition; setting allow_override_ to false
 * rejects source #define and #undef operations on that name with a preprocessing error.
 * @param result Non-null output record. Destroy any earlier contents before reuse; returned strings
 * belong to the caller and must be released with tscc_preprocess_result_destroy.
 * @return 0 on success, 1 on a preprocessing error, or -1 for invalid arguments or allocation
 * failure.
 */
int tscc_preprocess(
    const char*                  source,
    const TSCCPreprocessOptions* options,
    TSCCPreprocessResult*        result);

/**
 * @brief Preprocesses concatenated source strings while retaining physical source indices.
 * @param count Number of source strings; zero represents empty source.
 * @param sources Borrowed array of count non-null source pointers, or null when count is zero.
 * @param lengths Optional byte lengths; null uses NUL termination. Explicit buffers must not
 * contain NUL bytes.
 * @param options Optional borrowed language and extension settings.
 * Its defines_ array installs external macros before all source fragments; protected definitions
 * cannot be changed or undefined by any fragment. Arrays and strings are borrowed for this call.
 * @param result Non-null output record; destroy previous contents before reuse.
 * @return 0 on success, 1 on preprocessing errors, or -1 for invalid arguments or allocation
 * failure.
 */
int tscc_preprocess_sources(
    size_t                       count,
    const char* const*           sources,
    const size_t*                lengths,
    const TSCCPreprocessOptions* options,
    TSCCPreprocessResult*        result);

/**
 * @brief Releases result-owned strings and extension records and resets the complete record.
 *
 * Only pass records returned by preprocessing or initialized entirely to zero using {0} / {}.
 * Borrowed source and option buffers are never freed.
 *
 * @param result Result whose owned strings and array are freed and reset; null is accepted and
 * already-reset records are safe to destroy again.
 */
void tscc_preprocess_result_destroy(TSCCPreprocessResult* result);
#ifdef __cplusplus
}

#endif
#endif
