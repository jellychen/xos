/**
 * @file trace-primitive.h
 * @brief Map the shared position stream directly to the acceleration structure input.
 */

#ifndef NXR_RENDER_TRACER_TRACE_PRIMITIVE_H
#define NXR_RENDER_TRACER_TRACE_PRIMITIVE_H

#include "../scene/capture/captured-triangle.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Traversal consumes aligned triangle positions without an intermediate copy.
 */
using TracePrimitive = CapturedTriangle;

}  // namespace XOS::Nerion::Detail

#endif
