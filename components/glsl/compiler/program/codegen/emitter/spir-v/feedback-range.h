/**
 * @file feedback-range.h
 * @brief Records one transform feedback interval before the buffer stride is known.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_FEEDBACK_RANGE_H
#define XOS_GLSL_EMITTER_SPIR_V_FEEDBACK_RANGE_H

#include "encoding.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Half-open byte range of one captured variable or block member.
 */
struct FeedbackRange {
    /** @brief Output variable ID. */
    Word variable_;
    /** @brief Index of the transform feedback buffer. */
    Word buffer_;
    /** @brief First occupied byte. */
    Word begin_;
    /** @brief First byte following the value. */
    Word end_;
    /** @brief Explicit stride or the qualifier sentinel. */
    Word stride_;
};

}

#endif
