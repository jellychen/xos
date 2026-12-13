/**
 * @file pp-process.h
 * @brief Connects the preprocessor facade to its request engine.
 */

#ifndef TSCC_PP_PROCESS_H
#define TSCC_PP_PROCESS_H

#include <string>

#include "pp-preprocess.h"

namespace XOS::TSCC::PP {

class TPoolAllocator;

/**
 * @brief Processes one request with pages owned by the supplied allocator.
 * @param pool Instance or thread pool retained for later requests.
 * @param count Number of borrowed source buffers.
 * @param sources Source buffer addresses or null for an empty array.
 * @param lengths Corresponding byte lengths, or null for NUL-terminated input.
 * @param options Optional language and preprocessor settings.
 * @param result Destination for result ownership.
 * @param output Optional empty, reusable destination. When supplied, result owns only metadata.
 * @return tscc_preprocess_sources status code.
 */
int PpProcessSources(
    TPoolAllocator&              pool,
    size_t                       count,
    const char* const*           sources,
    const size_t*                lengths,
    const TSCCPreprocessOptions* options,
    TSCCPreprocessResult*        result,
    std::string*                 output = nullptr);

}

#endif
