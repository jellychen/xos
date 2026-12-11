/**
 * @file path-subdivision.h
 * @brief Exact tolerance-keyed subdivisions for repeated boolean operands.
 */

#ifndef XOS_PICASSO_GEOMETRY_PATH_SUBDIVISION_H
#define XOS_PICASSO_GEOMETRY_PATH_SUBDIVISION_H

#include "flatten.h"
#include "monotone-intersection.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Retains at most one small subdivision per curved path while its commands are unchanged.
 */
struct PathSubdivision {
    /**
     * @brief Maximum path-unit control deviation used for all contours.
     */
    double tolerance_;

    /**
     * @brief Prepared polylines whose storage is immutable after publication.
     */
    std::vector<Contour> contours_;

    /**
     * @brief Validated extrema for a single y-monotone contour, when present.
     */
    std::optional<MonotoneRange> range_;

    /**
     * @brief Borrows matching polylines or constructs them using the normal adaptive evaluator.
     * @param path Valid input path, safe to read concurrently.
     * @param tolerance Maximum control deviation.
     * @param owner Pins published geometry for the lifetime of the returned view.
     * @param scratch Receives geometry exceeding the retention limits.
     * @return Polylines valid until either output parameter is replaced or destroyed.
     */
    static std::span<const Contour> Get(
        const Path&                             path,
        double                                  tolerance,
        std::shared_ptr<const PathSubdivision>& owner,
        std::vector<Contour>&                   scratch);
};

}

#endif
