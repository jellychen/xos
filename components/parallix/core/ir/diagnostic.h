/**
 * @file diagnostic.h
 * @brief Store checked formatting instructions for a device message.
 */

#ifndef PARALLIX_CORE_IR_DIAGNOSTIC_H
#define PARALLIX_CORE_IR_DIAGNOSTIC_H

#include "diagnostic-field.h"

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::Parallix::Detail {

/**
 * @brief Shared capacity per diagnostic submission, including two header words.
 */
inline constexpr std::uint32_t kDiagnosticWords = 16384;

/**
 * @brief Host-only metadata for one instruction emitting typed words.
 */
struct Diagnostic {
    /**
     * @brief Process-local identifier shared by copies of a recorded program.
     */
    std::uint32_t id_ = 0;

    /**
     * @brief Literal text before, between and after conversions.
     */
    std::vector<std::string> text_{1};

    /**
     * @brief Ordered conversions, excluding literal string operands.
     */
    std::vector<DiagnosticField> fields_;

    /**
     * @brief Total payload size in words, excluding the leading site identifier.
     */
    std::uint32_t words_ = 0;

    /**
     * @brief Upper bound on participating lanes for one non-looping tape site.
     */
    std::uint32_t max_lanes_ = UINT32_MAX;
};

}  // namespace XOS::Parallix::Detail

#endif
