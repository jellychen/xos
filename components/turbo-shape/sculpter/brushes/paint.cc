/**
 * @file paint.cc
 * @brief Paints protection masks, face labels and linear vertex colors on a private snapshot.
 */

#include "operations.h"
#include "surface/mesh.h"

#include <algorithm>
#include <cmath>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Accumulates or removes protection independently of the previous mask attenuation.
 * @param target Private version receiving the scalar mask.
 * @param footprint Sample strength and mirror weights.
 * @return False on a missing change or an incompatible attribute type.
 */
bool PaintMask(auto& target, const Footprint& footprint) {
    auto mask = target.template EnsureVertexProperty<float>("v:sculpt:mask", 0.f);
    if (!mask) {
        return false;
    }
    const double strength = footprint.brush_.strength_;
    bool         changed  = false;
    for (const auto& hit : footprint.hits_) {
        const auto   old = mask[hit.vertex_];
        const double weight =
            strength * std::abs(strength) * footprint.sample_.pressure_ * hit.peak_;
        const auto value = static_cast<float>(
            std::clamp(old + weight * (weight > 0.0 ? 1.0 - old : old), 0.0, 1.0));
        if (!std::isfinite(value)) {
            return false;
        }
        if (value != old) {
            mask.Set(hit.vertex_, value);
            changed = true;
        }
    }
    return changed;
}

/**
 * @brief Labels incident faces whose centers lie within a reflected brush sphere.
 * @param target Candidate receiving the face property.
 * @param footprint Positive or inverted label stroke.
 * @return True when at least one face changed group.
 */
bool PaintSets(auto& target, const Footprint& footprint) {
    auto groups = target.template EnsureFaceProperty<int>("f:sculpt:set", 0);
    if (!groups) {
        return false;
    }
    const auto label   = footprint.brush_.strength_ > 0 ? footprint.brush_.face_set_ : 0;
    bool       changed = false;
    for (const auto& hit : footprint.hits_) {
        for (auto face : target.Faces(hit.vertex_)) {
            if (groups[face] == label) {
                continue;
            }
            glm::dvec3 center(0.0);
            double     count = 0.0;
            for (auto vertex : target.Vertices(face)) {
                center += Position(target, vertex);
                ++count;
            }
            center /= count;
            for (size_t j = 0; j < footprint.count_; ++j) {
                const double strength  = footprint.brush_.strength_;
                const double influence = footprint.Weight(center, j) * strength * strength *
                                         footprint.sample_.pressure_ * hit.freedom_;
                if (hit.weights_[j] > 0 && influence > 0.05) {
                    groups.Set(face, label);
                    changed = true;
                    break;
                }
            }
        }
    }
    return changed;
}

/**
 * @brief Pull a surface color from two rings upstream to avoid a grid-aligned smear.
 * @param mesh Unmodified source for all vertices in this step.
 * @param colors Original linear RGB samples.
 * @param hit Current vertex and fitted normal.
 * @param direction Tangent transport direction before projection.
 * @param reach Characteristic length used by the smear profile.
 * @return Normalized sample color. A stationary tip preserves the existing color.
 */
glm::dvec3 Transport(
    const auto& mesh,
    const auto& colors,
    const Hit&  hit,
    glm::dvec3  direction,
    double      reach) {
    const auto tangent = [&](const glm::dvec3& v) {
        return BrushUnit(v - hit.normal_ * glm::dot(v, hit.normal_));
    };
    direction = tangent(direction);
    glm::dvec3 total(0.);
    double     weight = 0.;
    for (auto neighbor : mesh.Vertices(hit.vertex_)) {
        const auto via = Position(mesh, neighbor);
        for (auto vertex : mesh.Vertices(neighbor)) {
            if (vertex == hit.vertex_) {
                continue;
            }
            const auto   point = Position(mesh, vertex);
            const auto   path  = hit.point_ - point;
            const double dot   = glm::dot(tangent(path), direction);
            const double edge  = glm::length(point - via);
            if (dot > 0. && edge > 0.) {
                const double w = dot * dot * (reach + std::abs(glm::length(path) - reach)) / edge;
                total += glm::dvec3(colors[vertex]) * w;
                weight += w;
            }
        }
    }
    return weight > 0. ? total / weight : glm::dvec3(colors[hit.vertex_]);
}

/**
 * @brief Sample the wet pigment across the central half of each reflected stamp.
 * @param source Color channel before the current paint pass.
 * @param patch Filtered neighborhood.
 * @return Sampled color or the brush pigment on empty support.
 */
glm::dvec3 WetColor(const auto& source, const Footprint& patch) {
    glm::dvec3 sum(0.);
    double     weight = 0.;
    const auto radius = patch.brush_.radius_ * .5;
    for (const auto& hit : patch.hits_) {
        for (size_t j = 0; j < patch.count_; ++j) {
            const auto offset = hit.point_ - patch.centers_[j];
            if (hit.weights_[j] && glm::dot(offset, offset) < radius * radius) {
                sum += glm::dvec3(source[hit.vertex_]) * hit.freedom_;
                weight += hit.freedom_;
                break;
            }
        }
    }
    return weight > 0. ? sum / weight : glm::dvec3(patch.brush_.color_);
}

/**
 * @brief Evaluate transfer, blur or pigment flow in linear color space.
 * @param mesh Input surface.
 * @param source Color samples before the dab.
 * @param base Stroke-start color at this vertex.
 * @param pigment Dry or wet choice for the entire stamp.
 * @param hit Single affected vertex.
 * @param footprint Current pressure, mask and brush settings.
 * @return Clamped output color.
 */
glm::vec3 Color(
    const auto&       mesh,
    const auto&       source,
    const glm::dvec3& base,
    const glm::dvec3& pigment,
    const Hit&        hit,
    const Footprint&  footprint) {
    const auto tool     = footprint.brush_.tool_;
    const auto original = source ? glm::dvec3(source[hit.vertex_]) : glm::dvec3(1.);
    const auto alpha    = footprint.brush_.strength_;
    const auto pressure = footprint.sample_.pressure_;
    const auto coverage = hit.peak_ * hit.freedom_;
    glm::dvec3 goal     = original;
    double     factor   = coverage;
    if (tool == Tool::SMEAR || tool == Tool::SHARPEN || tool == Tool::BLUR) {
        if (!source) {
            return original;
        }
        const double strength = alpha * std::abs(alpha) * pressure;
        factor *= strength;
        if (tool == Tool::BLUR) {
            glm::dvec3 sum(0.);
            size_t     count = 0;
            for (auto neighbor : mesh.Vertices(hit.vertex_)) {
                sum += glm::dvec3(source[neighbor]);
                ++count;
            }
            if (count) {
                goal = sum / double(count);
            }
        } else {
            auto direction = footprint.Reflect(hit, footprint.sample_.drag_);
            if (tool == Tool::SHARPEN) {
                direction = glm::dvec3(0.);
                for (size_t j = 0; j < footprint.count_; ++j) {
                    direction += (footprint.centers_[j] - hit.point_) * hit.weights_[j];
                }
            }
            goal = Transport(mesh, source, hit, direction, std::abs(strength));
        }
    } else {
        // Blend toward the stroke-start target so overlapping dabs cannot
        // repeatedly multiply opacity and eventually saturate at full color.
        const double flow = tool == Tool::BLEND_SOFT ? .4 : tool == Tool::PAINT_BLEND ? .3 : 1.;
        factor *= flow * pressure * pressure;
        goal = base + alpha * (pigment - base);
    }
    return glm::vec3(glm::clamp(original + (goal - original) * factor, 0., 1.));
}

}

/**
 * @brief Separates topology-neutral attribute brushes from displacement kernels.
 * @param tool Active preset.
 * @return True if the brush writes attributes only.
 */
bool IsAttribute(Tool tool) noexcept {
    switch (tool) {
    case Tool::MASK:
    case Tool::FACE_SET_PAINT:
    case Tool::AIRBRUSH:
    case Tool::PAINT_BLEND:
    case Tool::PAINT_HARD:
    case Tool::PAINT_SOFT:
    case Tool::PAINT_HARD_PRESSURE:
    case Tool::PAINT_SOFT_PRESSURE:
    case Tool::PAINT_SQUARE:
    case Tool::BLEND_HARD:
    case Tool::BLEND_SOFT:
    case Tool::BLEND_SQUARE:
    case Tool::SHARPEN:
    case Tool::SMEAR:
    case Tool::BLUR:                return true;
    default:                        return false;
    }
}

/**
 * @brief Writes to the established topology color channel or an explicit sculpt attribute.
 * @param target Private COW version.
 * @param source Immutable mesh supplying all original samples.
 * @param start Stroke-start mesh, retained for pigment opacity.
 * @param footprint One weight per vertex after symmetry feathering.
 * @return True if the requested channel changed.
 */
bool PaintImpl(auto& target, const auto& source, const auto& start, const Footprint& footprint) {
    if (footprint.brush_.tool_ == Tool::MASK) {
        return PaintMask(target, footprint);
    }
    if (footprint.brush_.tool_ == Tool::FACE_SET_PAINT) {
        return PaintSets(target, footprint);
    }

    const auto colors = source.template GetVertexProperty<glm::vec3>("v:topo:color");
    if (!colors && source.HasVertexProperty("v:topo:color")) {
        return false;
    }
    const auto initial = start.template GetVertexProperty<glm::vec3>("v:topo:color");
    const auto tool    = footprint.brush_.tool_;
    auto       pigment = glm::dvec3(footprint.brush_.color_);
    if (tool == Tool::BLEND_SOFT || tool == Tool::BLEND_SQUARE || tool == Tool::BLEND_HARD ||
        tool == Tool::PAINT_BLEND) {
        const auto wet = colors ? WetColor(colors, footprint) : glm::dvec3(1.);
        // The factory paint-blend preset uses inverse pressure for wetness.
        const double dry = 1. - .6 * (1. - footprint.sample_.pressure_);
        pigment          = tool == Tool::PAINT_BLEND ? glm::mix(wet, pigment, dry * dry) : wet;
    }
    auto output  = target.template EnsureVertexProperty<glm::vec3>("v:topo:color", glm::vec3(1.0f));
    bool changed = false;
    for (const auto& hit : footprint.hits_) {
        const auto base  = initial && start.IsValid(hit.vertex_) ? glm::dvec3(initial[hit.vertex_])
                                                                 : glm::dvec3(1.);
        const auto value = Color(source, colors, base, pigment, hit, footprint);
        if (!IsFinite(glm::dvec3(value))) {
            return false;
        }
        if (value != output[hit.vertex_]) {
            output.Set(hit.vertex_, value);
            changed = true;
        }
    }
    return changed;
}

bool Paint(
    Surface::Mesh&       target,
    const Surface::Mesh& source,
    const Surface::Mesh& start,
    const Footprint&     footprint) {
    return PaintImpl(target, source, start, footprint);
}

bool Paint(
    SculptMesh&       target,
    const SculptMesh& source,
    const SculptMesh& start,
    const Footprint&  footprint) {
    return PaintImpl(target, source, start, footprint);
}
}
