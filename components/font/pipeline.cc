/**
 * @file pipeline.cc
 * @brief Keeps completed text geometry alive across edits to downstream settings.
 */

#include "pipeline.h"
#include "profile.h"

#include <algorithm>
#include <utility>

namespace XOS::Font {

/**
 * @brief Retain the face and copy the initial UTF-8 run.
 * @param font Shared face, possibly empty until selected.
 * @param text UTF-8 bytes borrowed for construction.
 * @param size Size in model units per em.
 * @throws std::bad_alloc If the run cannot be allocated.
 * @throws std::length_error If the run exceeds string capacity.
 */
Pipeline::Pipeline(FontHandle font, std::string_view text, double size)
    : font_(std::move(font)), text_(text), size_(size) {
}

/**
 * @brief Drop derived geometry while retaining the original Béziers.
 */
void Pipeline::ResetProfile() noexcept {
    profile_.reset();
    mesh_.reset();
}

/**
 * @brief Invalidate all glyph data only when switching faces.
 * @param font Shared face or nullptr to deselect.
 * @return This builder.
 */
Pipeline& Pipeline::SetFont(FontHandle font) noexcept {
    if (font != font_) {
        font_ = std::move(font);
        outline_.reset();
        ResetProfile();
    }
    return *this;
}

/**
 * @brief Copy new text before releasing the previous path.
 * @param text UTF-8 bytes borrowed for this call.
 * @return This builder.
 * @throws std::bad_alloc If text allocation fails.
 * @throws std::length_error If the input exceeds string capacity.
 */
Pipeline& Pipeline::SetText(std::string_view text) {
    if (text_ != text) {
        text_ = text;
        outline_.reset();
        ResetProfile();
    }
    return *this;
}

/**
 * @brief Update the scale used for all path coordinates.
 * @param size Model units per em.
 * @return This builder.
 */
Pipeline& Pipeline::SetSize(double size) noexcept {
    if (size_ != size) {
        size_ = size;
        outline_.reset();
        ResetProfile();
    }
    return *this;
}

/**
 * @brief Restore error-based sampling and keep the existing chord limit.
 * @param error Preferred chord deviation in model units, zero for automatic scale.
 * @return This builder.
 */
Pipeline& Pipeline::SetTolerance(double error) noexcept {
    if (options_.tolerance_ != error || options_.curve_segments_ != 0 ||
        options_.curvature_threshold_ != 0) {
        options_.tolerance_           = error;
        options_.curve_segments_      = 0;
        options_.curvature_threshold_ = 0;
        ResetProfile();
    }
    return *this;
}

/**
 * @brief Change sampling without reading the font again.
 * @param segments Fixed chord count or zero for automatic subdivision.
 * @return This builder.
 */
Pipeline& Pipeline::SetCurveSegments(unsigned segments) noexcept {
    segments = std::min(segments, kMaxCurveSegments);
    if (options_.curve_segments_ != segments || options_.curvature_threshold_ != 0) {
        options_.curvature_threshold_ = 0;
        options_.curve_segments_      = segments;
        ResetProfile();
    }
    return *this;
}

/**
 * @brief Invalidate only the sampled stages when the per-curve limit changes.
 * @param maximum Upper bound on the number of chords for one Bézier span.
 * @return This builder.
 */
Pipeline& Pipeline::SetMaxCurveSegments(unsigned maximum) noexcept {
    maximum = std::min(maximum, kMaxCurveSegments);
    if (options_.max_curve_segments_ != maximum) {
        options_.max_curve_segments_ = maximum;
        ResetProfile();
    }
    return *this;
}

/**
 * @brief Replace a fixed count with adaptive subdivision while retaining the hard limit.
 * @param radians Nonnegative turning threshold, zero to restore the chord error rule.
 * @return This builder.
 */
Pipeline& Pipeline::SetCurvatureThreshold(double radians) noexcept {
    if (options_.curvature_threshold_ != radians || options_.curve_segments_ != 0) {
        options_.curve_segments_      = 0;
        options_.curvature_threshold_ = radians;
        ResetProfile();
    }
    return *this;
}

/**
 * @brief Request planar rounding on the next fill.
 * @param radius Opening radius in model units.
 * @return This builder.
 */
Pipeline& Pipeline::SetCornerRadius(double radius) noexcept {
    if (options_.corner_radius_ != radius) {
        options_.corner_radius_ = radius;
        ResetProfile();
    }
    return *this;
}

/**
 * @brief Switch surface modes with the most recently configured depth.
 * @param enabled True to restore the solid.
 * @return This builder.
 */
Pipeline& Pipeline::SetExtrusion(bool enabled) noexcept {
    return SetExtrusion(enabled, options_.depth_);
}

/**
 * @brief Reuse the planar domain across depth changes.
 * @param enabled Whether to sweep the domain along Z.
 * @param depth Total thickness in model units.
 * @return This builder.
 */
Pipeline& Pipeline::SetExtrusion(bool enabled, double depth) noexcept {
    if (options_.extrude_ != enabled || options_.depth_ != depth) {
        options_.extrude_ = enabled;
        options_.depth_   = depth;
        mesh_.reset();
    }
    return *this;
}

/**
 * @brief Select automatic width and sampling for a rim.
 * @param mode Requested transition, including NONE to remove both rims.
 * @return This builder.
 */
Pipeline& Pipeline::SetBevel(Bevel mode) noexcept {
    if (mode == Bevel::NONE) {
        return SetBevel(mode, 0.0);
    }

    /*
     * Preserve an existing snapshot on repeated edits with the same automatic mode.
     */
    const unsigned chords = mode == Bevel::ROUND ? 0 : 1;
    if (!automatic_radius_ || options_.bevel_segments_ != chords) {
        automatic_radius_        = true;
        options_.bevel_segments_ = chords;
        if (options_.extrude_) {
            mesh_.reset();
        }
    }
    return *this;
}

/**
 * @brief Express a straight chamfer as a single chord of the same rim.
 * @param mode Desired transition.
 * @param radius Inward distance in model units.
 * @param segments Round profile resolution.
 * @return This builder.
 */
Pipeline& Pipeline::SetBevel(Bevel mode, double radius, unsigned segments) noexcept {
    /*
     * Normalize inactive settings so redundant edits retain the cached mesh.
     */
    const double   inset  = mode == Bevel::NONE ? 0.0 : radius;
    const unsigned chords = mode == Bevel::ROUND ? segments : 1;
    if (automatic_radius_ || options_.radius_ != inset || options_.bevel_segments_ != chords) {
        automatic_radius_        = false;
        options_.radius_         = inset;
        options_.bevel_segments_ = chords;
        if (options_.extrude_) {
            mesh_.reset();
        }
    }
    return *this;
}

/**
 * @brief Extract curves once per face, text and size combination.
 * @return Immutable outline or nullptr if the run cannot be decoded.
 * @throws std::bad_alloc If curve allocation fails.
 * @throws std::length_error If the outline exceeds container capacity.
 */
std::shared_ptr<const Outline> Pipeline::GetOutline() {
    if (!outline_ && font_) {
        if (auto path = font_->GetOutline(text_, size_)) {
            outline_ = std::make_shared<Outline>(std::move(*path));
        }
    }
    return outline_;
}

/**
 * @brief Publish immutable snapshots of each successfully evaluated stage.
 * @return Cached surface or nullptr if the current settings produce no valid surface.
 * @throws std::bad_alloc If snapshot or geometry allocation fails.
 * @throws std::length_error If any stage exceeds container capacity.
 */
std::shared_ptr<const Mesh> Pipeline::GetMesh() {
    if (mesh_) {
        return mesh_;
    }
    if (!outline_ && !GetOutline()) {
        return nullptr;
    }

    /*
     * Reuse the verified cap and cycles for all depth and bevel edits.
     */
    if (!profile_) {
        auto profile = Detail::BuildProfile(*outline_, options_);
        if (!profile) {
            return nullptr;
        }
        profile_ = std::make_shared<Detail::Profile>(std::move(*profile));
    }
    /*
     * Resolve automatic width only after the final depth edit, independent of setter order.
     */
    auto effective = options_;
    if (automatic_radius_) {
        effective.radius_ = effective.depth_ / 6.0;
    }
    if (auto mesh = Detail::BuildMesh(*profile_, effective)) {
        mesh_ = std::make_shared<Mesh>(std::move(*mesh));
    }
    return mesh_;
}

}
