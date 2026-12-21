/**
 * @file program.cc
 * @brief Execute portable scalar instructions without allocations on CPU rays.
 */

#include "program.h"
#include "opcode.h"
#include "scalar-math.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Write draw-specific immediate operands in an immutable program copy.
 * @param values Object inputs in field order.
 * @param attributes Named properties and geometry selectors for this draw.
 * @return Program with identical register allocation and pipeline key.
 */
std::shared_ptr<const ShaderProgram> ShaderProgram::BindObject(
    const ObjectValues&    values,
    std::span<const float> attributes) const {
    auto bound              = std::make_shared<ShaderProgram>();
    bound->rows_            = rows_;
    bound->layout_          = layout_;
    bound->layout_hash_     = layout_hash_;
    bound->geometry_fields_ = geometry_fields_;
    for (const auto& [offset, source] : object_inputs_) {
        auto& row = bound->rows_[offset / 4];
        if (source < values.size()) {
            row[offset % 4] = values[source];
            continue;
        }
        const auto value = attributes[source - values.size()];
        row[offset % 4]  = value;
        /*
         * A named geometry read selects its vertex stream only now. Selector
         * 15 with a zero slot denotes a missing attribute and needs no stream.
         */
        if ((static_cast<unsigned>(row.x) & kSvmOpMask) == static_cast<unsigned>(SvmOp::GEOMETRY) &&
            offset % 4 == 1 && value != 15.f) {
            bound->geometry_fields_ |= 1u << static_cast<unsigned>(value);
        }
    }
    return bound;
}

/**
 * @brief Resolve Fresnel or Layer Weight at a boundary.
 * @param code Positive external IOR or minus one minus the facing exponent.
 * @param cosine Absolute dot product of normal and incoming direction.
 * @param front True at an exterior hit.
 * @return Scalar node output before any graph arithmetic.
 */
float ShaderProgram::Incidence(float code, float cosine, bool front) noexcept {
    if (code < 0) {
        return code == -1.f ? 0.f : 1.f - std::pow(cosine, -code - 1.f);
    }
    const float eta       = front ? code : 1.f / code;
    const float projected = eta * eta - 1.f + cosine * cosine;
    if (projected <= 0) {
        return 1.f;
    }
    const float transmitted = std::sqrt(projected);
    const float parallel    = eta * eta * cosine;
    const float rp          = (parallel - transmitted) / (parallel + transmitted);
    const float rs          = (cosine - transmitted) / (cosine + transmitted);
    return 0.5f * (rp * rp + rs * rs);
}

/**
 * @brief Determine the return type used by a straight-line shader.
 * @return True for the dedicated terminal color instruction.
 */
bool ShaderProgram::ReturnsColor() const noexcept {
    return !rows_.empty() && (static_cast<unsigned>(rows_.back().x) & kSvmOpMask) ==
                                 static_cast<unsigned>(SvmOp::RGB);
}

/**
 * @brief Execute compiled arithmetic, honoring the graph's safe division and saturation rules.
 * @param distance Length of the current ray segment.
 * @param cosine Absolute dot product of the oriented normal and incoming direction.
 * @param front True when viewing the front of the primitive.
 * @param path Incoming ray flags and accumulated path depths.
 * @param masks Blend factors in the order of the parent closure set.
 * @param camera Hit position in camera coordinates with positive forward Z.
 * @param point Geometric frame before evaluating any leaf-specific normal map.
 * @return Three output lanes or the scalar result broadcast to RGB.
 */
glm::vec3 ShaderProgram::Evaluate(
    float                  distance,
    float                  cosine,
    bool                   front,
    const LightPathState&  path,
    std::span<const float> masks,
    glm::vec3              camera,
    const ShadingPoint&    point) const noexcept {
    /*
     * The compiler proves that every source is initialized before its first use.
     */
    std::array<float, kLanes> lanes;
    float                     result = 0;
    for (const auto row : rows_) {
        const auto  control   = static_cast<unsigned>(row.x);
        const auto  operation = static_cast<SvmOp>(control & kSvmOpMask);
        const float a         = control & kSvmFirst ? lanes[static_cast<unsigned>(row.y)] : row.y;
        const float b         = control & kSvmSecond ? lanes[static_cast<unsigned>(row.z)] : row.z;
        if (operation <= SvmOp::CONSTANT) {
            result = a;
            if (distance < std::numeric_limits<float>::max()) {
                const float squared = distance * distance;
                result *= operation == SvmOp::QUADRATIC ? 1.f
                          : operation == SvmOp::LINEAR  ? distance
                                                        : squared;
                if (b > 0) {
                    result *= squared / (squared + b);
                }
            }
        } else if (operation == SvmOp::INCIDENCE) {
            result = Incidence(a, cosine, front);
        } else if (operation == SvmOp::CUSTOM_INCIDENCE) {
            result = Incidence(a, b, front);
        } else if (operation == SvmOp::LIGHT_PATH) {
            result = path.Read(static_cast<unsigned>(a), distance);
        } else if (operation == SvmOp::GEOMETRY) {
            result = point.Read(static_cast<unsigned>(a), front, static_cast<unsigned>(b));
        } else if (operation == SvmOp::CAMERA) {
            /*
             * Axial depth is signed for secondary hits behind the camera.
             * The camera origin has no preferred direction.
             */
            const auto source = static_cast<unsigned>(a);
            if (source == 3) {
                result = camera.z;
            } else {
                const float radius = glm::length(camera);
                result = source == 4 ? radius : radius > 0 ? camera[source] / radius : 0.f;
            }
        } else if (operation == SvmOp::MASK) {
            result = masks[static_cast<unsigned>(a)];
        } else {
            const float c = control & kSvmThird ? lanes[static_cast<unsigned>(row.w)] : row.w;
            if (operation == SvmOp::RGB) {
                return {a, b, c};
            }
            result = EvaluateScalarMath(operation, a, b, c);
        }
        if (control & kSvmSaturate) {
            result = std::clamp(result, 0.f, 1.f);
        }
        lanes[control >> kSvmDestinationShift] = result;
    }
    return glm::vec3{result};
}

}
