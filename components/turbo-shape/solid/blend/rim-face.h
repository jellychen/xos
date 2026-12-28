/**
 * @file rim-face.h
 * @brief Assembles oriented support boundaries for a chamfered cylinder.
 * @details Adapted from NVIDIA USD BRep SmFace and SmPrimitiveCreation. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_RIM_FACE_H
#define TS_SOLID_BLEND_RIM_FACE_H

#include "solid/surface/surface.h"

#include <optional>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief One outward-facing support with a counterclockwise native UV loop.
 * @details A construction record only. Topological sewing and certification precede publication.
 */
struct RimFace {
    /**
     * @brief Untrimmed support and oriented UV boundaries, including both parameter seams.
     */
    Surface            surface_;
    std::vector<Curve> loop_;

    /**
     * @brief Reconstructs the original unit-square cap with its outward parameter frame.
     * @param radius Stock radius.
     * @param height Axial length.
     * @param upper Selects the far end.
     * @param frame Base of the stock.
     * @return Untrimmed plane, invalid on unrepresentable data.
     */
    [[nodiscard]] static Surface
    Cap(double radius, double height, bool upper, const PlaneForm& frame);

    /**
     * @brief Assigns the native four sides of an untrimmed ruled bevel.
     * @param sheet Cubic by linear support from the intersection trace.
     * @return One complete rectangular UV loop or no result.
     */
    [[nodiscard]] static std::optional<RimFace> Bevel(Surface sheet);

    /**
     * @brief Builds the boundary of all faces after one or two circular cuts.
     * @param radius Stock radius.
     * @param height Axial length.
     * @param lower Setback at zero, or zero to keep the lower end.
     * @param upper Setback at height, or zero to keep the upper end.
     * @param frame Orthonormal stock frame.
     * @return Base, wall, top and each bevel in end order. With only a lower cut the
     * native face list starts with wall, top, base.
     */
    [[nodiscard]] static std::optional<std::vector<RimFace>>
    Build(double radius, double height, double lower, double upper, const PlaneForm& frame = {});
};

}

#endif
