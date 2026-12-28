/**
 * @file program.cc
 * @brief Execute portable scalar instructions without allocations on CPU rays.
 */

#include "program.h"
#include "ies-signals.h"
#include "nodes/curve-table.h"
#include "opcode.h"
#include "scalar-math.h"
#include "../scene/image-sampler.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Mirror an octahedral projection into or out of the lower hemisphere.
 * @param xy Signed coordinates before folding.
 * @return Projected coordinates with zero components treated as positive.
 */
glm::vec2 FoldOctahedron(glm::vec2 xy) noexcept {
    return {
        (1.f - std::abs(xy.y)) * (xy.x < 0 ? -1.f : 1.f),
        (1.f - std::abs(xy.x)) * (xy.y < 0 ? -1.f : 1.f)};
}

/**
 * @brief Store a world normal in one exactly representable integer-valued float.
 * @param axis Signed direction before normalization.
 * @return Two 12-bit coordinates or -2 for an explicitly zero direction.
 */
float PackQueryNormal(glm::vec3 axis) noexcept {
    /*
     * Rescale first to keep very small and very large procedural directions finite.
     * Quantize symmetrically around 2047 so axis directions remain exact.
     */
    const auto magnitude = glm::abs(axis);
    const auto scale     = std::max({magnitude.x, magnitude.y, magnitude.z});
    if (!(scale > 0.f) || !std::isfinite(scale)) {
        return -2.f;
    }
    axis /= scale;
    auto xy = glm::vec2{axis} / (std::abs(axis.x) + std::abs(axis.y) + std::abs(axis.z));
    if (axis.z < 0.f) {
        xy = FoldOctahedron(xy);
    }
    const auto encoded = glm::round(xy * 2047.f) + 2047.f;
    return encoded.x + encoded.y * 4096.f;
}

/**
 * @brief Decode an explicit hemisphere axis after register allocation.
 * @param code Exact pair of quantized octahedral coordinates.
 * @return Unit direction in world space.
 */
glm::vec3 UnpackQueryNormal(float code) noexcept {
    const auto pair = static_cast<unsigned>(code);
    auto       xy   = (glm::vec2{pair & 4095u, pair >> 12u} - 2047.f) / 2047.f;
    const auto z    = 1.f - std::abs(xy.x) - std::abs(xy.y);
    if (z < 0.f) {
        xy = FoldOctahedron(xy);
    }
    return glm::normalize(glm::vec3{xy, z});
}

}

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
 * @param masks Linear RGBA samples borrowed from the current hit, empty for untextured calls.
 * @param camera Hit position in camera coordinates with positive forward Z.
 * @param point Geometric frame before evaluating any leaf-specific normal map.
 * @param views Entire borrowed texture table for explicit UV lookups.
 * @return Three output lanes or the scalar result broadcast to RGB.
 */
glm::vec3 ShaderProgram::Evaluate(
    float                      distance,
    float                      cosine,
    bool                       front,
    const LightPathState&      path,
    std::span<const glm::vec4> masks,
    glm::vec3                  camera,
    const ShadingPoint&        point,
    ImageViews                 views) const noexcept {
    Registers lanes;
    return Execute(rows_, lanes, distance, cosine, front, path, masks, camera, point, views);
}

/**
 * @brief Interpret a validated schedule once, preserving its live output lanes.
 * @param rows Scalar instructions in dependency order.
 * @param lanes Per-hit register file, written only after consuming all source operands.
 * @param distance Length of the current path segment.
 * @param cosine Absolute cosine in the incoming shading frame.
 * @param front Whether the ray hit the front of the primitive.
 * @param path Incoming ray state and depth counters.
 * @param masks Pre-sampled RGBA values for implicit coordinates.
 * @param camera Shading position in the camera basis.
 * @param point Original geometric frame and mesh fields.
 * @param views Bound explicit image samplers.
 * @return Standalone RGB result. Multi-output callers read the registers instead.
 */
glm::vec3 ShaderProgram::Execute(
    std::span<const glm::vec4> rows,
    Registers&                 lanes,
    float                      distance,
    float                      cosine,
    bool                       front,
    const LightPathState&      path,
    std::span<const glm::vec4> masks,
    glm::vec3                  camera,
    const ShadingPoint&        point,
    ImageViews                 views) noexcept {
    /*
     * Consecutive channel reads share a single filtered texel. Keep the
     * cache local to this invocation so a new hit or emitter starts cold.
     * A texture may occur at several computed coordinates in one graph.
     */
    const Texture* sampledView = nullptr;
    glm::vec2      sampledUv{};
    glm::vec4      sampledRgba{};

    /*
     * Each query supplies its two vectors immediately before reading them.
     * Scratch is per invocation, including when one query feeds another.
     */
    glm::vec3 ray[2]{};

    /*
     * The compiler proves that every source is initialized before its first use.
     */
    float result = 0;
    for (const auto row : rows) {
        const auto  control   = static_cast<unsigned>(row.x);
        const auto  operation = static_cast<SvmOp>(control & kSvmOpMask);
        const float a         = control & kSvmFirst ? lanes[static_cast<unsigned>(row.y)] : row.y;
        const float b         = control & kSvmSecond ? lanes[static_cast<unsigned>(row.z)] : row.z;
        if (operation == SvmOp::RAYCAST) {
            if (control & kSvmSaturate) {
                const float c = control & kSvmThird ? lanes[static_cast<unsigned>(row.w)] : row.w;
                ray[control >> kSvmDestinationShift] = {a, b, c};
                continue;
            }
            result =
                point.raycast_
                    ? point.raycast_(
                          point.occlusion_context_, ray[0], ray[1], a, unsigned(b), row.w != 0.f)
                    : (b == 2.f ? a : 0.f);
        } else if (operation == SvmOp::PACK_NORMAL || operation == SvmOp::AMBIENT_OCCLUSION) {
            const float c = control & kSvmThird ? lanes[static_cast<unsigned>(row.w)] : row.w;
            if (operation == SvmOp::PACK_NORMAL) {
                result = PackQueryNormal({a, b, c});
            } else if (!(control & kSvmSaturate) && (unsigned(b) & kSvmBevel)) {
                const auto normal = point.bevel_ && a > 0.f ? point.bevel_(
                                                                  point.occlusion_context_,
                                                                  point.normal_,
                                                                  point.geometric_,
                                                                  a,
                                                                  unsigned(b) & 255u,
                                                                  front)
                                                            : point.normal_;
                result            = normal[unsigned(c)];
            } else if (!point.occlusion_ || !(a > 0.f) || c == -2.f) {
                result = 1.f;
            } else {
                const auto axis = c == -1.f ? point.normal_ : UnpackQueryNormal(c);
                result          = point.occlusion_(point.occlusion_context_, axis, a, unsigned(b));
            }
        } else if (operation <= SvmOp::CONSTANT) {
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
            /*
             * The first immediate selects the view. The second selects
             * RGBA, with zero retaining the original red-only mask read.
             * Check both bounds before conversion for an unbound preview.
             */
            result = a >= 0.f && a < float(masks.size()) && b >= 0.f && b < 4.f
                         ? masks[static_cast<std::size_t>(a)][static_cast<unsigned>(b)]
                         : 0.f;
        } else {
            const float c = control & kSvmThird ? lanes[static_cast<unsigned>(row.w)] : row.w;
            if (operation == SvmOp::RGB) {
                return {a, b, c};
            }
            if ((control & (kSvmOpMask | kSvmSaturate)) == unsigned(SvmOp::PHOTOMETRY)) {
                const auto* table =
                    a >= 0.f && a < float(views.size()) ? views[unsigned(a)].get() : nullptr;
                result = table ? ReadPhotometry(*table, b, c) : 0.f;
            } else if ((control & (kSvmOpMask | kSvmSaturate)) == unsigned(SvmOp::CURVE)) {
                const auto* table =
                    a >= 0.f && a < float(views.size()) ? views[unsigned(a)].get() : nullptr;
                result = table ? ReadCurve(*table, unsigned(c), b) : 0.f;
                lanes[control >> kSvmDestinationShift] = result;
                continue;
            } else if (operation >= SvmOp::IMAGE_RED && operation <= SvmOp::IMAGE_RGBA) {
                /*
                 * Only the view index is immediate. Both coordinates may
                 * have been written by earlier image or geometry nodes.
                 */
                const auto*     view = a >= 0.f && a < float(views.size())
                                           ? views[static_cast<std::size_t>(a)].get()
                                           : nullptr;
                const glm::vec2 uv{b, c};
                if (view && (view != sampledView || uv != sampledUv)) {
                    sampledRgba = SampleMaterialTexture(*view, uv, point.path_sampling_);
                    sampledView = view;
                    sampledUv   = uv;
                }
                if (operation == SvmOp::IMAGE_RGBA) {
                    /*
                     * The compiler may reuse either coordinate's dying register
                     * as part of the result. The complete UV was read above.
                     */
                    const auto first = control >> kSvmDestinationShift;
                    for (unsigned i = 0; i < 4; ++i) {
                        lanes[first + i] = view ? sampledRgba[i] : 0.f;
                    }
                    continue;
                }
                const auto channel =
                    static_cast<unsigned>(operation) - static_cast<unsigned>(SvmOp::IMAGE_RED);
                result = view ? sampledRgba[channel] : 0.f;
            } else {
                result = EvaluateScalarMath(operation, a, b, c);
            }
        }
        if (control & kSvmSaturate) {
            result = std::clamp(result, 0.f, 1.f);
        }
        lanes[control >> kSvmDestinationShift] = result;
    }
    return glm::vec3{result};
}

}
