/**
 * @file face-exact.h
 * @brief Retains an analytic surface label and the original parameter chart.
 * @details C++20 adaptation of SolidCraft kernel-api FaceExact. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_FACE_EXACT_H
#define TS_SOLID_TOPO_FACE_EXACT_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Immutable surface handles separated only when an axial label has a spline chart.
 */
struct FaceExact {
    /**
     * @brief Original native support or the stored analytic description of a rational wall.
     */
    std::variant<Surface, AxialForm> surface_;

    /**
     * @brief Parameter chart for a separately labelled support, otherwise empty.
     */
    Surface form_;

    /**
     * @brief Compares the chart normal with its analytic label at the domain midpoint.
     * @return True on reversal, false without a separate form, absent on an undefined turn.
     */
    [[nodiscard]] std::optional<bool> FormTurns() const noexcept;

    /**
     * @brief Shares the support on which the trims were defined.
     * @return Original parameterization independent of the lifetime of the source body.
     */
    [[nodiscard]] Surface Parameters() const noexcept {
        if (const auto* surface = std::get_if<Surface>(&surface_)) {
            return *surface;
        }
        return form_;
    }
};

}

#endif
