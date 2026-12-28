/**
 * @file print-site.h
 * @brief Keep the position and operands of a print during reverse recording.
 */

#ifndef PARALLIX_CORE_IR_PRINT_SITE_H
#define PARALLIX_CORE_IR_PRINT_SITE_H

#include "value.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Identify a primal message and the cotangent visible at its program point.
 */
struct PrintSite {
    /**
     * @brief First node after the message, before any later use of the operand.
     */
    std::size_t position_;

    /**
     * @brief Optional outer predicate controlling the message.
     */
    Value guard_;

    /**
     * @brief Floating instruction index, or SIZE_MAX for text, discrete values and temporary
     * triples.
     */
    std::size_t operand_;
};

}  // namespace XOS::Parallix::Detail

#endif
