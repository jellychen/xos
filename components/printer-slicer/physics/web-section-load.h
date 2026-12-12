/**
 * @file
 * @brief Describes a factored load case for a bonded rectangular support web.
 */

#ifndef PRINTER_SLICER_PHYSICS_WEB_SECTION_LOAD_H
#define PRINTER_SLICER_PHYSICS_WEB_SECTION_LOAD_H

#include "support-mechanics.h"

#include <cstddef>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Reuses a contact group's load demand across printable section dimensions.
 */
struct WebSectionLoad {
    /**
     * @brief Compressive force in N and moments about the two principal axes in N mm.
     */
    double force_ = 0, moment_x_ = 0, moment_y_ = 0;
    /**
     * @brief Factored allowable stress in MPa and minimum weaker-axis area moment in mm⁴.
     */
    double allowable_mpa_ = 0, required_inertia_ = 0;

    /**
     * @brief Computes axial, bending, Euler buckling and optional end-displacement demands.
     * @param material Measured material properties and load per tip.
     * @param contacts Number of carried contact loads.
     * @param length Longest unbraced load path, in mm.
     * @param alongOffset Maximum load eccentricity along the web, in mm.
     * @param crossOffset Maximum transverse eccentricity, in mm.
     * @return Factored demand independent of a candidate's dimensions.
     */
    [[nodiscard]] static WebSectionLoad FromContacts(
        const SupportMechanics& material,
        std::size_t             contacts,
        double                  length,
        double                  alongOffset,
        double                  crossOffset) noexcept;
    /**
     * @brief Evaluates combined stress and weaker-axis stiffness.
     * @param along Projected longitudinal section dimension, in mm.
     * @param across Projected transverse section dimension, in mm.
     * @return Smallest modeled capacity-to-demand ratio. At least one passes.
     */
    [[nodiscard]] double Margin(double along, double across) const noexcept;
    /**
     * @brief Inverts the stress and stiffness inequalities for a fixed transverse section.
     * @param across Projected transverse section dimension in mm.
     * @return Minimum required projected longitudinal dimension in mm.
     */
    [[nodiscard]] double MinimumLength(double across) const noexcept;
};

}

#endif
