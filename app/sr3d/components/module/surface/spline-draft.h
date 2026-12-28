/** @file spline-draft.h
 * @brief A stroke owns its own point history until the whole curve is accepted.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_SPLINE_DRAFT_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_SPLINE_DRAFT_H
#include "app/sr3d/model/surface/operation.h"
#include <algorithm>
#include <cstdlib>
#include <string>
#include "app/sr3d/model/surface/sketch-plane.h"

namespace XOS::Sr3d::Detail {
// Transient locks belong to one segment, never to the committed operation.
struct StrokeInput {
    int         field_ = -1, axis_ = -1;
    std::string values_[2];
    bool        replace_{};
    bool        operator==(const StrokeInput&) const = default;

    bool Locked() const {
        return axis_ >= 0 || !values_[0].empty() || !values_[1].empty();
    }

    void Focus(int field) {
        field_   = field;
        replace_ = true;
    }

    void Type(int key) {
        if (field_ < 0) {
            Focus(0);
        }
        auto& s = values_[field_];
        if (replace_) {
            s.clear();
        }
        replace_ = false;
        if (!key) {
            if (!s.empty()) {
                s.pop_back();
            }
            return;
        }
        if (s.size() >= 13 || (key == '.' && s.find('.') != std::string::npos) ||
            (key == '-' && (field_ != 1 || !s.empty()))) {
            return;
        }
        if (field_ == 1) {
            axis_ = -1;
        }
        s += char(key);
    }

    bool Valid() const {
        for (int i : {0, 1}) {
            if (values_[i].empty()) {
                continue;
            }
            char*  end = nullptr;
            double x   = std::strtod(values_[i].c_str(), &end);
            if (*end || !(std::abs(x) <= 1.e6) || (i == 0 && x < 1.e-5)) {
                return false;
            }
        }
        return true;
    }

    bool Axis(int axis, const SketchPlane& plane, bool planar = false) {
        if (axis < 0 || axis > 2 || (planar && std::abs(plane.normal_[axis]) > 1.e-6)) {
            return false;
        }
        axis_ = axis_ == axis ? -1 : axis;
        values_[1].clear();
        field_ = -1;
        return true;
    }

    glm::dvec3 Target(const SketchPlane& plane, glm::dvec3 origin, glm::dvec3 cursor) const {
        if (!Locked()) {
            return cursor;
        }
        auto delta = cursor - origin;
        if (axis_ >= 0) {
            auto dir = plane.Axis(axis_);
            delta    = dir * glm::dot(dir, delta);
        }
        auto length = glm::length(delta);
        auto dir    = length > 1.e-10 ? delta / length
                      : axis_ >= 0    ? plane.Axis(axis_)
                                      : glm::dvec3(1., 0., 0.);
        if (!values_[1].empty()) {
            double a = glm::radians(std::strtod(values_[1].c_str(), nullptr));
            dir      = {std::cos(a), std::sin(a), 0.};
        }
        if (!values_[0].empty()) {
            length = std::strtod(values_[0].c_str(), nullptr);
        }
        return origin + dir * length;
    }
};

struct SplineDraft {
    struct Change {
        size_t                    index_;
        std::optional<glm::dvec3> before_;
        glm::dvec3                after_;
        double                    level_before_, level_after_;
        bool                      operator==(const Change&) const = default;
    };

    std::vector<Change> changes_;
    size_t              cursor_{}, selected_{};

    static void Write(SurfaceOperation& op, size_t index, glm::dvec3 p) {
        if (index == op.path_.size()) {
            op.path_.emplace_back(p);
        } else {
            op.path_[index] = glm::dvec2(p);
        }
        if (!op.depths_.empty() || p.z != 0.) {
            op.depths_.resize(op.path_.size());
            op.depths_[index] = p.z;
            Trim(op);
        }
    }

    static void Trim(SurfaceOperation& op) {
        if (std::ranges::all_of(op.depths_, [](double z) { return z == 0.; })) {
            op.depths_.clear();
        }
    }

    // A spatial object snap affects only that point. An intentional elevation
    // (axis constraint or W edit) moves the continuation plane as well.
    double level_{};

    bool Set(SurfaceOperation& op, size_t index, glm::dvec3 value, bool snap = false) {
        auto& path = op.path_;
        if (index > path.size() || index >= 4096 || !(glm::length(value) <= 1.e6)) {
            return false;
        }
        selected_         = index;
        const bool append = index == path.size();
        if ((!append && glm::distance(value, op.StrokePoint(index)) < 1.e-8) ||
            (index && glm::distance(value, op.StrokePoint(index - 1)) < 1.e-5) ||
            (index + 1 < path.size() && glm::distance(value, op.StrokePoint(index + 1)) < 1.e-5)) {
            if (append) {
                --selected_;
            }
            return false;
        }
        changes_.resize(cursor_);
        if (cursor_ >= 8192) {
            changes_.erase(changes_.begin(), changes_.begin() + 4096);
            cursor_ -= 4096;
        }
        auto         before = append ? std::nullopt : std::optional{op.StrokePoint(index)};
        const double next = !snap && (append || (index + 1 == path.size() && before->z != value.z))
                                ? value.z
                                : level_;
        changes_.push_back({index, before, value, level_, next});
        level_ = next;
        ++cursor_;
        Write(op, index, value);
        return true;
    }

    [[nodiscard]] bool CanUndo(const SurfaceOperation& op) const {
        if (!cursor_) return false;
        const auto& previous = changes_[cursor_ - 1].before_;
        return !op.knife_ || !previous || previous->z == 0.;
    }

    [[nodiscard]] bool CanRedo(const SurfaceOperation& op, bool continuing = false) const {
        if (cursor_ >= changes_.size()) return false;
        // A finished seam cannot accept another point. Existing knots remain editable.
        const auto& next = changes_[cursor_];
        return !op.knife_ || ((next.before_ || continuing || next.index_ < 2) && next.after_.z == 0.);
    }

    bool Step(SurfaceOperation& op, bool redo, bool continuing = false) {
        auto& path = op.path_;
        if (redo ? !CanRedo(op, continuing) : !CanUndo(op)) {
            return false;
        }
        const auto& change = changes_[redo ? cursor_++ : --cursor_];
        level_             = redo ? change.level_after_ : change.level_before_;
        if (redo || change.before_) {
            Write(op, change.index_, redo ? change.after_ : *change.before_);
        } else {
            path.pop_back();
            if (!op.depths_.empty()) {
                op.depths_.pop_back();
                Trim(op);
            }
        }
        selected_ = path.empty() ? 0 : std::min(change.index_, path.size() - 1);
        return true;
    }

    bool operator==(const SplineDraft&) const = default;
};
}
#endif
