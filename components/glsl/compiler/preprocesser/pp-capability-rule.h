/**
 * @file pp-capability-rule.h
 * @brief Stores one immutable compatibility macro rule without owning its spelling.
 */

#ifndef GLSL_PP_CAPABILITY_RULE_H
#define GLSL_PP_CAPABILITY_RULE_H

#include <cstdint>

namespace GLSL {

/**
 * @brief One compact macro name and its two language-version masks.
 */
struct PpCapabilityRule {
    /**
     * @brief Borrowed static NUL-terminated macro spelling.
     */
    const char* name_;

    /**
     * @brief Supported desktop versions in the canonical 110-through-460 order.
     */
    std::uint16_t desktop_mask_;

    /**
     * @brief Supported ESSL versions in 100, 300, 310, 320 order.
     */
    std::uint8_t essl_mask_;
};
}
#endif
