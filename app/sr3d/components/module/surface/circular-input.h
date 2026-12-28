/** @file circular-input.h
 * @brief Resolve typed dimensions and pointer picks identically for the overlay and commit.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_CIRCULAR_INPUT_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_CIRCULAR_INPUT_H
#include "spline-draft.h"
#include "app/sr3d/model/surface/circular.h"
#include <numbers>
#include <format>

namespace XOS::Sr3d::Detail {
struct CircularFields {
    const char* distance_;
    const char* angle_;

    int Next(int current) const {
        if (!distance_) {
            return 1;
        }
        return current == 0 && angle_ ? 1 : 0;
    }
};

inline CircularFields CircleFields(const SurfaceOperation& op) {
    using T = SurfaceTool;
    if (op.path_.size() == 2) {
        if (op.tool_ == T::CENTER_ARC) {
            return {nullptr, "@cadArcTurn"};
        }
        if (op.tool_ == T::THREE_CIRCLE) {
            return {"@cadDiameter", nullptr};
        }
        return {"@radius", "@cadArcTurn"};
    }
    if (CanTiltCircle(op.tool_)) {
        return {"@cadDiameter", "@cadAngle"};
    }
    if (op.tool_ == T::CENTER_ARC) {
        return {"@radius", "@cadAngle"};
    }
    if (op.tool_ == T::TANGENT_ARC) {
        return {"@radius", "@cadArcTurn"};
    }
    return {"@cadStrokeLength", "@cadAngle"};
}

inline const char* CirclePrompt(SurfaceTool tool, size_t count) {
    using T = SurfaceTool;
    if (tool == T::TANGENT_ARC) {
        return count ? "@cadArcEnd" : "@cadArcTangentPick";
    }
    if (!count) {
        return (tool == T::CENTER_ARC || tool == T::CENTER_CIRCLE) ? "@cadPickCenter"
                                                                   : "@cadPickFirst";
    }
    if (tool == T::CENTER_ARC) {
        return count == 1 ? "@cadArcStart" : "@cadArcEnd";
    }
    if (tool == T::THREE_ARC) {
        return count == 1 ? "@cadArcEnd" : "@cadArcThrough";
    }
    if (tool == T::THREE_CIRCLE) {
        return count == 1 ? "@cadPickSecond" : "@cadPickThird";
    }
    return tool == T::CENTER_CIRCLE ? "@cadCircleRim" : "@cadDiameterEnd";
}

struct CircularPick {
    glm::dvec3                  point_;
    bool                        flip_{};
    std::optional<CircularPath> arc_;
};

// Remember the direction across the negative axis, so a slow drag through
// 180 degrees continues to 181 rather than jumping to the complementary arc.
struct ArcTurn {
    double previous_{};
    bool   major_{};

    void Follow(glm::dvec3 ray, glm::dvec3 target) {
        if (glm::length(target) < 1.e-8) {
            return;
        }
        auto current = std::atan2(glm::cross(ray, target).z, glm::dot(ray, target));
        if (std::abs(current - previous_) > std::numbers::pi) {
            major_ = !major_;
        } else if (current * previous_ <= 0.) {
            major_ = false;
        }
        previous_ = current;
    }
};

inline std::optional<CircularPick> CircularTarget(
    const SurfaceOperation& op,
    const StrokeInput&      input,
    const SketchPlane&      plane,
    glm::dvec3              cursor,
    bool                    major = false) {
    using T   = SurfaceTool;
    using P   = glm::dvec3;
    auto t    = op.tool_;
    auto path = op.StrokePath();
    if (!CircularTool(t) || path.size() >= CircularClicks(t) || !input.Valid()) {
        return {};
    }
    CircularPick result{cursor, op.flip_arc_};
    if (path.empty()) {
        return result;
    }
    const auto a     = path.front();
    auto       value = [&](int i) -> std::optional<double> {
        if (input.values_[i].empty()) {
            return {};
        }
        return std::strtod(input.values_[i].c_str(), nullptr);
    };
    auto distance = value(0);
    auto degrees  = value(1);
    auto point    = input.Target(plane, path.back(), cursor);
    if (t == T::CENTER_ARC && path.size() == 2) {
        auto ray = path[1] - a;
        if (degrees) {
            if (!(std::abs(*degrees) > 0. && std::abs(*degrees) < 360.)) {
                return {};
            }
            auto angle = glm::radians(*degrees);
            point      = a + ray * std::cos(angle) + P(-ray.y, ray.x, 0) * std::sin(angle);
            major      = std::abs(*degrees) > 180.;
        } else {
            const auto delta = point - a;
            if (!(glm::length(delta) >= 1.e-8)) {
                return {};
            }
            point = a + glm::normalize(delta) * glm::length(ray);
        }
        result.flip_ = major != op.flip_arc_;
    } else if (t == T::TANGENT_ARC && (distance || degrees)) {
        // A tangent arc starts along local U. Radius and signed turn determine
        // the end point. With a single lock preserve the pointer's other dimension.
        auto   seed   = SolveCircular(t, std::array{a, cursor});
        double radius = distance.value_or(seed ? glm::length(seed->radial_) : 0.);
        double angle =
            degrees ? glm::radians(*degrees) : (seed ? seed->sweep_ : .5 * std::numbers::pi);
        if (!(radius > 0. && std::abs(angle) > 0. && std::abs(angle) < 2. * std::numbers::pi)) {
            return {};
        }
        point = a + P(radius * std::sin(std::abs(angle)),
                      std::copysign(radius * (1. - std::cos(angle)), angle),
                      0.);
        if (degrees) {
            result.flip_ = (std::abs(*degrees) > 180.) != op.flip_arc_;
        }
    } else if (path.size() == 2 && (distance || degrees)) {
        if (t == T::THREE_CIRCLE && distance) {
            *distance *= .5;
        }
        if (degrees) {
            *degrees = glm::radians(*degrees);
        }
        auto through = ConstrainCircular(a, path[1], cursor, distance, degrees);
        if (!through) {
            return {};
        }
        point = *through;
    } else if (t == T::CENTER_CIRCLE && distance) {
        // The center tool displays a diameter while the cursor sets a radius.
        point = .5 * (point + a);
    }
    if (!(glm::length(point) <= 1.e6 && glm::distance(path.back(), point) >= 1.e-5)) {
        return {};
    }
    result.point_ = point;
    path.push_back(point);
    if (path.size() == CircularClicks(t)) {
        result.arc_ = SolveCircular(t, path, result.flip_, op.tilt_circle_);
        if (!result.arc_) {
            return {};
        }
    }
    return result;
}

inline std::array<std::string, 2> CircularDimensions(
    const SurfaceOperation&   op,
    const StrokeInput&        input,
    const SketchPlane&        plane,
    std::optional<glm::dvec3> cursor,
    bool                      major) {
    std::array<std::string, 2> text;
    if (op.path_.empty()) {
        return text;
    }
    const auto a    = op.StrokePoint(op.path_.size() - 1);
    auto       pick = CircularTarget(op, input, plane, cursor.value_or(a), major);
    if (!cursor && input.values_[0].empty() && input.values_[1].empty()) {
        pick.reset();
    }
    if (input.field_ != 0 && input.values_[0].empty()) {
        double length = 0.;
        if (pick) {
            length = pick->arc_
                         ? glm::length(pick->arc_->radial_) * (FullCircle(op.tool_) ? 2. : 1.)
                         : glm::length(pick->point_ - a);
        }
        text[0] = pick ? std::format("{:.3f} mm", length) : "— mm";
    }
    if (input.field_ != 1 && input.values_[1].empty()) {
        text[1] = "— °";
        if (pick) {
            auto d = pick->point_ - a;
            if (pick->arc_ && !FullCircle(op.tool_)) {
                double angle = glm::degrees(pick->arc_->sweep_);
                if (op.tool_ == SurfaceTool::THREE_ARC) {
                    angle = std::abs(angle);
                }
                text[1] = std::format("{:.2f} °", angle);
            } else if (std::hypot(d.x, d.y) > 1.e-8) {
                text[1] = std::format("{:.2f} °", glm::degrees(std::atan2(d.y, d.x)));
            }
        }
    }
    return text;
}
}
#endif
