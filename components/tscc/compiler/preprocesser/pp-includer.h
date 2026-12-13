/**
 * @file pp-includer.h
 * @brief Resolves GLSL includes using ordered filesystem search directories.
 */

#ifndef TSCC_PP_INCLUDER_H
#define TSCC_PP_INCLUDER_H

#include <array>
#include <cstddef>
#include <string>

#include "pp-include-result.h"
#include "pp-preprocess-options.h"

namespace XOS::TSCC::PP {

/**
 * @brief Borrows request search paths; individual results own their loaded source bytes.
 */
class Includer {
public:

    using IncludeResult = XOS::TSCC::PP::IncludeResult;

    /**
     * @brief Borrows search paths and reads the depth limit for a single request.
     * @param options Settings that outlive the resolver, or null for default lookup and limits.
     */
    explicit Includer(const TSCCPreprocessOptions* options = nullptr);

    /**
     * @brief Resolves a quoted include relative to its including file before system search.
     * @param header_name Non-null requested relative or absolute path.
     * @param includer_name Non-null containing filename, or empty for cwd.
     * @param inclusion_depth Active include depth; the root include has depth one.
     * @return Owned include result, or null if local lookup finds no readable regular file.
     */
    IncludeResult*
    IncludeLocal(const char* header_name, const char* includer_name, size_t inclusion_depth);

    /**
     * @brief Resolves an angle include through configured directories in insertion order.
     * @param header_name Non-null requested relative or absolute path.
     * @param includer_name Containing filename; not used for system search.
     * @param inclusion_depth Active include depth, checked before reading files.
     * @return Owned include result, including an error result when a candidate is invalid.
     */
    IncludeResult*
    IncludeSystem(const char* header_name, const char* includer_name, size_t inclusion_depth);

    /**
     * @brief Releases an include result and its owned text after the scanner has consumed it.
     * @param result Owned resolver result, or null when a lookup failed.
     */
    void ReleaseInclude(IncludeResult* result);

private:

    /**
     * @brief Reads and normalizes one regular file without accepting embedded NUL bytes.
     * @param filename Candidate filesystem path.
     * @return Owned result, null for no readable file, or an owned error with an empty header name.
     */
    IncludeResult* Read(const std::string& filename);

    /**
     * @brief Builds a resolver error whose owned message survives until release.
     * @param message Diagnostic explanation returned to the preprocessing context.
     * @return Owned failure result with an empty header name.
     */
    IncludeResult* Error(const std::string& message);

    /**
     * @brief Ordered directories searched for system includes and local fallback.
     */
    const char* const* directories_ = nullptr;

    /**
     * @brief Number of search paths in the borrowed request array.
     */
    std::size_t directory_count_ = 0;

    /**
     * @brief Reusable filebuf storage; each synchronous Read completes before the next begins.
     */
    std::array<char, 8192> read_buffer_;

    /**
     * @brief Maximum active include depth; guarded reinclusion below this limit is valid.
     */
    size_t max_depth_ = 64;

    /**
     * @brief Resolves the reference's portable path separators and preserves its returned spelling.
     */
    bool glslang_compatibility_ = false;
};
}

#endif
