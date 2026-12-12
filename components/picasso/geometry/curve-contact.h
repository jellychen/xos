/**
 * @file curve-contact.h
 * @brief Contacts of Bézier spans with lines and coincident subarcs.
 */

#ifndef XOS_PICASSO_GEOMETRY_CURVE_CONTACT_H
#define XOS_PICASSO_GEOMETRY_CURVE_CONTACT_H

#include "curve-segment.h"

#include <utility>
#include <vector>

namespace XOS::Picasso::Detail::Bezier {

/**
 * @brief Split at all intersections with a finite segment, including even-multiplicity roots.
 * @param curve Nonlinear cubic.
 * @param line Straight segment of nonzero length.
 * @param cubicCuts Parameters on the curve.
 * @param lineCuts Parameters on the line.
 * @throws std::bad_alloc On parameter storage growth.
 */
void CutLine(
    const Segment&       curve,
    const Segment&       line,
    std::vector<double>& cubicCuts,
    std::vector<double>& lineCuts);

/**
 * @brief Reduce two curves with identical monotone projection to a scalar cubic.
 * @param a Original polynomial of the first span.
 * @param b Original polynomial of the second span.
 * @param first First source parameter range.
 * @param second Second source parameter range.
 * @param left Output cut parameters on the first span.
 * @param right Output cut parameters on the second span.
 * @return True when the common projection resolves all contacts.
 * @throws std::bad_alloc On parameter storage growth.
 */
[[nodiscard]] bool CutAligned(
    const Segment&            a,
    const Segment&            b,
    std::pair<double, double> first,
    std::pair<double, double> second,
    std::vector<double>&      left,
    std::vector<double>&      right);

/**
 * @brief Intersect two elevated quadratic spans by eliminating the first parameter.
 * @param a First quadratic in cubic form.
 * @param b Second quadratic in cubic form.
 * @param left Output parameters on the first span.
 * @param right Output parameters on the second span.
 * @param epsilon Coordinate error bound.
 * @return False for ill-conditioned or coincident polynomials requiring subdivision.
 * @throws std::bad_alloc On parameter storage growth.
 */
[[nodiscard]] bool CutQuadratics(
    const Segment&       a,
    const Segment&       b,
    std::vector<double>& left,
    std::vector<double>& right,
    double               epsilon);

/**
 * @brief Identify a common subarc by comparing its complete control polygons.
 * @param first First axis-monotone curve.
 * @param second Second axis-monotone curve.
 * @param left Parameters on the first curve.
 * @param right Parameters on the second curve.
 * @param epsilon Maximum coordinate error in path units.
 * @return True when the full overlap was processed.
 * @throws std::bad_alloc On parameter storage growth.
 */
[[nodiscard]] bool CutSharedArc(
    const Segment&       first,
    const Segment&       second,
    std::vector<double>& left,
    std::vector<double>& right,
    double               epsilon);

}

#endif
