/**
 * @file trace-primitive.h
 * @brief Portable triangle data shared by the query backends.
 */

#ifndef NXR_TRACER_TRACE_PRIMITIVE_H
#define NXR_TRACER_TRACE_PRIMITIVE_H

#include <glm/vec4.hpp>

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Three world-space positions in a 16-byte vertex layout.
 */
struct alignas(16) TracePrimitive {
    /**
     * @brief Positions in triangle winding order. W is padding.
     */
    std::array<glm::vec4, 3> positions_;
};

static_assert(sizeof(TracePrimitive) == 48);

}  // namespace XOS::Nerion::Detail

#endif  // NXR_TRACER_TRACE_PRIMITIVE_H
