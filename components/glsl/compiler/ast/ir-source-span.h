/**
 * @file ir-source-span.h
 * @brief Identifies the physical byte range of a source production.
 */

#ifndef GLSL_IR_SOURCE_SPAN_H
#define GLSL_IR_SOURCE_SPAN_H

#include <cstdint>

namespace GLSL {

/**
 * @brief Zero-based range in the preprocessed bytes supplied to the parser.
 */
struct IrSourceSpan {
    /**
     * @brief First byte of the range.
     */
    std::uint32_t offset_ = 0;

    /**
     * @brief Number of bytes in the range. Synthetic nodes may have an empty span.
     */
    std::uint32_t length_ = 0;
};

}

#endif
