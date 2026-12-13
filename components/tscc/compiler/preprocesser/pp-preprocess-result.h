/**
 * @file pp-preprocess-result.h
 * @brief Owns preprocessed source and diagnostics returned by one request.
 */

#ifndef TSCC_PP_PREPROCESS_RESULT_H
#define TSCC_PP_PREPROCESS_RESULT_H

#include <stdbool.h>
#include <stddef.h>

#include "pp-preprocess-extension.h"

/**
 * @brief Owns preprocessed source and diagnostics returned by one request.
 */
typedef struct TSCCPreprocessResult {
    /**
     * @brief Owned malloc-allocated preprocessed source; release with
     * tscc_preprocess_result_destroy. May contain partial output after preprocessing errors.
     */
    char* source_;

    /**
     * @brief Owned malloc-allocated diagnostic text; release with tscc_preprocess_result_destroy.
     * May be null after an invalid request or allocation failure.
     */
    char* diagnostics_;

    /**
     * @brief Owned active #extension records in processing order, including repeated names.
     */
    TSCCPreprocessExtension* extensions_;

    /**
     * @brief Number of initialized records in extensions_; zero when none occurred.
     */
    size_t extension_count_;
} TSCCPreprocessResult;

#endif
