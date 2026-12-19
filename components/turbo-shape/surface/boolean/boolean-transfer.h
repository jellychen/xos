/**
 * @file boolean-transfer.h
 * @brief Transfers element properties between the owners of clipped face fragments.
 */

#ifndef TS_SURFACE_BOOLEAN_BOOLEAN_TRANSFER_H
#define TS_SURFACE_BOOLEAN_BOOLEAN_TRANSFER_H

#include "boolean/face-origin.h"
#include "surface/mesh.h"

#include <span>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Restricts access to the private property directories to a checked rebuild.
 */
class BooleanTransfer final {
public:

    /**
     * @brief Copies authored columns and evaluates UV charts in the source polygon.
     * @param left Inspected running solid.
     * @param right Inspected clipping solid.
     * @param points Output coordinates before conversion to the surface scalar.
     * @param origins Source side and physical face slot per output polygon.
     * @param output Checked private candidate.
     * @return False if property types conflict or a sample cannot be located.
     */
    [[nodiscard]] static bool Run(
        const Mesh&                    left,
        const Mesh&                    right,
        std::span<const glm::dvec3>    points,
        std::span<const BooleanOrigin> origins,
        Mesh&                          output);
};

}

#endif
