/**
 * @file paint.cc
 * @brief Paints protection masks, face labels and linear vertex colors on a private snapshot.
 */

#include "operations.h"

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
bool PaintMask(Surface::Mesh& target, const Footprint& footprint) {
    auto mask = target.GetVertexProperty<float>("v:sculpt:mask");
    if (!mask) {
        if (target.HasVertexProperty("v:sculpt:mask")) {
            return false;
        }
        mask = target.AddVertexProperty<float>("v:sculpt:mask", 0.0f);
    }
    const double strength = footprint.brush_.strength_;
    bool         changed  = false;
    for (const auto& hit : footprint.hits_) {
        const auto   old = mask[hit.vertex_];
        const double weight =
            strength * std::abs(strength) * footprint.sample_.pressure_ * hit.peak_;
        const auto value = static_cast<float>(std::clamp(old + weight, 0.0, 1.0));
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
bool PaintSets(Surface::Mesh& target, const Footprint& footprint) {
    auto groups = target.GetFaceProperty<int>("f:sculpt:set");
    if (!groups) {
        if (target.HasFaceProperty("f:sculpt:set")) {
            return false;
        }
        groups = target.AddFaceProperty<int>("f:sculpt:set", 0);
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
                if (hit.weights_[j] > 0 && footprint.Weight(center, j) > 0.0) {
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
 * @brief Samples neighboring colors from the original version to avoid traversal-order bias.
 * @param mesh Source surface.
 * @param colors Immutable source colors.
 * @param hit Affected vertex.
 * @param drag Directional transport vector, zero for isotropic averaging.
 * @return Weighted mean or the unchanged current color with no contributing neighbor.
 */
glm::dvec3 MeanColor(
    const Surface::Mesh&                      mesh,
    const Surface::VertexProperty<glm::vec3>& colors,
    const Hit&                                hit,
    const glm::dvec3&                         drag) {
    glm::dvec3 total(0.0);
    double     weight = 0.0;
    for (auto neighbor : mesh.Vertices(hit.vertex_)) {
        const auto direction = glm::normalize(hit.point_ - Position(mesh, neighbor));
        const auto amount =
            drag == glm::dvec3(0.0) ? 1.0 : std::max(0.0, glm::dot(direction, drag));
        total += glm::dvec3(colors[neighbor]) * amount;
        weight += amount;
    }
    return weight > 0.0 ? total / weight : glm::dvec3(colors[hit.vertex_]);
}

/**
 * @brief Applies the distinct mix, blend, smear and contrast rules in linear color space.
 * @param mesh Unchanged input geometry.
 * @param source Optional original color column.
 * @param hit Vertex influence.
 * @param footprint Brush settings and drag.
 * @return Clamped linear RGB.
 */
glm::vec3 Color(
    const Surface::Mesh&                      mesh,
    const Surface::VertexProperty<glm::vec3>& source,
    const Hit&                                hit,
    const Footprint&                          footprint) {
    const auto tool     = footprint.brush_.tool_;
    const auto original = source ? glm::dvec3(source[hit.vertex_]) : glm::dvec3(1.0);
    auto       goal     = glm::dvec3(footprint.brush_.color_);
    double     factor   = footprint.brush_.strength_ * hit.peak_ * hit.freedom_;
    if (tool != Tool::PAINT_HARD && tool != Tool::PAINT_SOFT) {
        factor *= footprint.sample_.pressure_;
    }
    switch (tool) {
    case Tool::AIRBRUSH: factor *= 0.1; break;
    case Tool::SMEAR:    {
        const auto drag = footprint.Reflect(hit, footprint.sample_.drag_);
        goal = source && glm::length(drag) > 0.0 ? MeanColor(mesh, source, hit, drag) : original;
        break;
    }
    case Tool::SHARPEN:
    case Tool::BLUR:
    case Tool::BLEND_HARD:
    case Tool::BLEND_SOFT:
    case Tool::BLEND_SQUARE:
    case Tool::PAINT_BLEND:  {
        const auto mean = source ? MeanColor(mesh, source, hit, glm::dvec3(0.0)) : original;
        if (tool == Tool::PAINT_BLEND) {
            goal = (goal + mean) * 0.5;
        } else if (tool == Tool::SHARPEN) {
            goal = original + (original - mean);
        } else {
            goal = mean;
            if (tool != Tool::BLUR) {
                factor *= 0.5;
            }
        }
        break;
    }
    default: break;
    }
    return glm::vec3(glm::clamp(original + (goal - original) * factor, 0.0, 1.0));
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
 * @param footprint One weight per vertex after symmetry feathering.
 * @return True if the requested channel changed.
 */
bool Paint(Surface::Mesh& target, const Surface::Mesh& source, const Footprint& footprint) {
    if (footprint.brush_.tool_ == Tool::MASK) {
        return PaintMask(target, footprint);
    }
    if (footprint.brush_.tool_ == Tool::FACE_SET_PAINT) {
        return PaintSets(target, footprint);
    }

    const auto colors = source.GetVertexProperty<glm::vec3>("v:topo:color");
    if (!colors && source.HasVertexProperty("v:topo:color")) {
        return false;
    }
    auto output  = target.EnsureVertexProperty<glm::vec3>("v:topo:color", glm::vec3(1.0f));
    bool changed = false;
    for (const auto& hit : footprint.hits_) {
        const auto value = Color(source, colors, hit, footprint);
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

}
