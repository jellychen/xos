/**
 * @file diagnostic-field.h
 * @brief Keep the validated host conversion and its device payload width.
 */

#ifndef PARALLIX_CORE_IR_DIAGNOSTIC_FIELD_H
#define PARALLIX_CORE_IR_DIAGNOSTIC_FIELD_H

#include <string>

namespace XOS::Parallix::Detail {

/**
 * @brief One checked host conversion and the storage width of its operand.
 */
struct DiagnosticField {
    /**
     * @brief Single validated format or the boolean print marker.
     */
    std::string format_;

    /**
     * @brief Two low-word-first u32 slots carry an IEEE binary64 operand.
     */
    bool wide_ = false;
};

}  // namespace XOS::Parallix::Detail

#endif
