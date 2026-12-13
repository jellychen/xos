/**
 * @file source-file.h
 * @brief Original and transformed representations of one input file.
 */

#ifndef TSCC_PROGRAM_SOURCE_FILE_H
#define TSCC_PROGRAM_SOURCE_FILE_H

#include "../preprocesser/pp-source.h"
#include "../parser/sp-diagnostic.h"
#include "../ast/ir-node.h"
#include "../lexical/lex-token.h"

namespace XOS::TSCC {

/**
 * @brief A program-owned compilation unit with immutable source buffers.
 */
struct SourceFile {
    /**
     * @brief File path and original UTF-8 source.
     */
    std::pmr::string name_, input_;

    /**
     * @brief Expanded source, significant tokens and recovery diagnostics.
     */
    Source                       source_;
    std::vector<Token>           tokens_;
    std::pmr::vector<Diagnostic> diagnostics_;

    /**
     * @brief Parsed and optimized roots, identical when optimization is skipped.
     */
    const Node* original_  = nullptr;
    const Node* optimized_ = nullptr;

    /**
     * @brief Copy caller-owned input into the program pool.
     * @param name Logical source path.
     * @param input UTF-8 source bytes.
     * @param pool Program resource that outlives this file.
     */
    SourceFile(std::string_view name, std::string_view input, std::pmr::memory_resource* pool)
        : name_(name, pool), input_(input, pool), source_(pool), diagnostics_(pool) {
    }

    /**
     * @brief Convert a source byte position to a zero-based debugging location.
     * @param offset Original byte boundary.
     * @return Original line and UTF-16 column.
     */
    [[nodiscard]] std::pair<size_t, size_t> Locate(size_t offset) const noexcept;
};
}

#endif
