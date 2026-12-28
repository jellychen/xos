/** @file gesture.h
 * @brief Transient viewport state kept outside the document and its undo history.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_SURFACE_GESTURE_H
#define APP_SR3D_COMPONENTS_MODULE_SURFACE_GESTURE_H
#include "app/sr3d/event/surface-pick.h"
#include "circular-input.h"
#include "extrude-input.h"
#include "axis-travel.h"
#include "contact-dial.h"
#include "app/sr3d/model/surface/boundary-snap.h"
#include <glm/vec2.hpp>
#include <optional>

namespace XOS::Sr3d::Detail {
struct SurfaceGesture {
    ArcTurn                       arc_turn_;
    SurfacePick                   hover_;
    std::optional<glm::vec2>      press_;
    std::optional<glm::dvec2>     anchor_, cursor_, rectangle_end_;
    std::optional<SurfaceProfile> outline_;
    bool                          second_{}, snapped_{};

    // Two clicks or a drag establish the base. Only the next release sets height.
    bool FinishProfile(SurfaceTool tool, RectangleMode mode, glm::vec2 cursor) {
        if (!press_) return false;
        const bool finish = second_ || glm::distance(*press_, cursor) >= 3;
        press_.reset();
        if (!finish || !outline_ || !(outline_->width_ >= .001)) return false;
        if (tool == SurfaceTool::RECTANGLE && mode == RectangleMode::THREE_POINT &&
            !rectangle_end_) {
            rectangle_end_ = cursor_;
            return false;
        }
        return outline_->height_ >= .001;
    }

    std::optional<glm::dvec3>     reference_;
    double                        height_{};
    std::optional<StrokeSnap>     object_snap_;
    ExtrudePointer                extrude_;
    FaceSnapIndex                 face_snap_;
    // Cache all axes so a key press updates the preview even without mouse motion.
    std::array<std::optional<glm::dvec3>, 3> axis_hits_{};

    std::optional<glm::dvec3> StrokeCursor(int axis) const {
        if (axis >= 0 && axis < 3) {
            return axis_hits_[axis];
        }
        if (cursor_) {
            return glm::dvec3(*cursor_, height_);
        }
        return {};
    }

    bool                      moving_tool_{};
    int                       boolean_hover_ = -1;
    std::optional<glm::vec3>  hit_point_, grip_;
    glm::vec2                 gradient_{};
    std::optional<AxisTravel> travel_;
    // A sign change must not teleport a captured knob by two handle lengths.
    double initial_span_{};
    [[nodiscard]] double HandleSpan(double span) const {
        return handle_capture_ ? initial_span_ : span;
    }
    // Reapply hover when a background preview replaces the handle mid-gesture.
    std::optional<glm::vec2>  handle_cursor_;
    bool                      handle_capture_{}, reverse_handle_{}, secondary_drag_{};
    bool                      ring_hot_{}, ring_capture_{};
    ContactTurn               turn_;
    float                     start_{};
    bool                      dragging_{};
    std::optional<size_t>     spline_point_;
    std::optional<uint32_t>   pole_index_;
    std::optional<glm::dvec3> pole_position_;
    std::vector<glm::vec3>    pole_preview_;
    // 0/1 slide A/B on their sources, 2/3 move the corresponding tangent grip.
    int      bridge_handle_ = -1;
    uint32_t triangle_{}, hit_triangle_{};
};
}
#endif
