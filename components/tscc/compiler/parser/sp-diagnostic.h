/**
 * @file sp-diagnostic.h
 * @brief Syntax diagnostics indexed by source offsets.
 */

#ifndef TSCC_PARSER_SP_DIAGNOSTIC_H
#define TSCC_PARSER_SP_DIAGNOSTIC_H

#include <cstddef>

namespace XOS::TSCC {

/**
 * @brief TypeScript error number with a half-open UTF-16 range and original byte offset.
 */
struct Diagnostic {
    /**
     * @brief Diagnostic code followed by generated positions and input location.
     */
    int         code_;
    std::size_t start_, end_, origin_;
};
}

#endif
