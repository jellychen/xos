/**
 * @file v.h
 * @brief Draw the projected source feature independently of model selection.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FINDING_MARKER_V_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_FINDING_MARKER_V_H

#include "app/sr3d/event/inspection-focus.h"
#include "components/ui/view/base/element.h"
#include <optional>
#include <span>
#include <vector>

namespace XOS::Sr3d::Detail {

/**
 * @brief Passive dashboard overlay holding at most two projected rings.
 */
class FindingMarker final : public UI::Element {
public:

    /**
     * @brief Fill the retained canvas without affecting layout.
     */
    FindingMarker();

    /**
     * @brief Replace the world-space marker when the user chooses another result.
     * @param focus Window-local inspection selection.
     */
    void Select(const InspectionFocus& focus);

    /**
     * @brief Borrow the world coordinates used for projection.
     * @return Active site or null when the inspection view has closed.
     */
    [[nodiscard]] const InspectionSite* Site() const noexcept {
        return focus_.row_ < 0 ? nullptr : &focus_.site_;
    }

    /**
     * @brief Reuse screen-space storage for the current guide across camera changes.
     * @param points Active world-space positions borrowed during this call.
     * @param project Synchronous projector returning an empty point outside the clip range.
     */
    template <class Projector>
    void Project(std::span<const InspectionSite::Point> points, Projector project) {
        bool changed = points_.size() != points.size();
        points_.resize(points.size());
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto position = project(points[i]);
            if (points_[i] != position) {
                points_[i] = position;
                changed    = true;
            }
        }
        if (changed) {
            Invalidate();
        }
    }

private:

    /**
     * @brief Outline source vertices, boundaries and intersecting polygons.
     * @param canvas Native display canvas.
     * @param bounds Local coordinates of the viewport.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Last selection and current viewport coordinates.
     */
    InspectionFocus                     focus_;
    std::vector<std::optional<SkPoint>> points_;
};

}
#endif
