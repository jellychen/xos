/** @file boolean-frame.h
 * @brief The colored tool handles share one projected frame for drawing and hit testing.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_BOOLEAN_FRAME_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_BOOLEAN_FRAME_H
#include "app/sr3d/model/surface/model.h"
#include <algorithm>

namespace XOS::Sr3d::Detail {
struct BooleanFrame {
    glm::vec3                center_{};
    glm::vec2                screen_{};
    std::array<glm::vec2, 3> gradient_{}, handles_{};
    float                    length_{};

    static std::optional<BooleanFrame> Project(
        const SurfaceModel&     model,
        const SurfaceOperation& op,
        const glm::mat4&        clip,
        glm::vec2               extent) {
        const auto pivot = ToolPivot(model, op);
        if (!pivot) {
            return {};
        }
        BooleanFrame result;
        result.center_ = *pivot - model.origin_;
        const auto h   = clip * glm::vec4(result.center_, 1);
        if (!(h.w > 0.f)) {
            return {};
        }
        const auto ndc   = glm::vec2(h) / h.w;
        const auto scale = extent * glm::vec2(.5f, -.5f);
        result.screen_   = extent * .5f + scale * ndc;
        float maxScale   = 0;
        for (int i = 0; i < 3; ++i) {
            result.gradient_[i] = (glm::vec2(clip[i]) - ndc * clip[i].w) * scale / h.w;
            maxScale            = std::max(maxScale, glm::length(result.gradient_[i]));
        }
        if (!(maxScale > 1.e-7f)) {
            return {};
        }
        result.length_ = 68.f / maxScale;
        for (int i = 0; i < 3; ++i) {
            const float w = h.w + clip[i].w * result.length_;
            if (w > 0) {
                result.handles_[i] = result.gradient_[i] * (result.length_ * h.w / w);
            }
        }
        return result;
    }

    int Hit(glm::vec2 cursor) const {
        const auto delta = cursor - screen_;
        float      best  = 9.f;
        int        axis  = -1;
        for (int i = 0; i < 3; ++i) {
            const auto d = handles_[i];
            if (glm::length(d) < 14.f) {
                continue;
            }
            const auto t   = std::clamp(glm::dot(delta, d) / glm::dot(d, d), .23f, 1.f);
            const auto gap = glm::length(delta - d * t);
            if (gap < best) {
                axis = i;
                best = gap;
            }
        }
        return axis;
    }

    glm::vec2 Drag(int axis, SurfaceTool kind, glm::vec2 cursor) const {
        const auto delta = cursor - screen_;
        if (kind == SurfaceTool::ROTATE) {
            const auto tangent = glm::vec2(-delta.y, delta.x);
            if (glm::length(tangent) < 8) {
                return {1, 0};
            }
            const auto  a = gradient_[(axis + 1) % 3], b = gradient_[(axis + 2) % 3];
            const float sign = a.x * b.y - a.y * b.x < 0 ? -1.f : 1.f;
            return tangent * (sign * glm::degrees(1.f) / glm::dot(tangent, tangent));
        }
        if (kind == SurfaceTool::SCALE) {
            return glm::length(delta) < 8 ? glm::vec2(.01f, 0) : glm::normalize(delta) * .01f;
        }
        const auto d = gradient_[axis];
        if (glm::length(d) * length_ < 10.f) {
            return {0, -length_ / 68.f};
        }
        return d / glm::dot(d, d);
    }
};
}
#endif
