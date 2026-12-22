/**
 * @file edge-edited.h
 * @brief Reports shared boundary treatment and angular measurements.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_EDGE_EDITED_H
#define TS_SOLID_NET_EDGE_EDITED_H

#include <cstddef>
#include <optional>

namespace XOS::TS::Solid {

/**
 * @brief Treatment of one edge in the new snapshot.
 */
enum class EdgeEdit {
    /**
     * @brief A sheet boundary without a neighbour.
     */
    FREE,

    /**
     * @brief Two uses of one closed support.
     */
    SEAM,

    /**
     * @brief Both adjacent faces were rebuilt with a shared row.
     */
    INNER,

    /**
     * @brief A neighbour receives the rebuilt boundary as a new trim.
     */
    FOLLOWED,

    /**
     * @brief The original spatial curve was retained.
     */
    HELD
};

/**
 * @brief Edge result in ascending boundary record order.
 */
struct EdgeEdited {
    /**
     * @brief Edge index preserved by the edit.
     */
    std::size_t edge_ = 0;

    /**
     * @brief Boundary treatment used by the transaction.
     */
    EdgeEdit kind_ = EdgeEdit::HELD;

    /**
     * @brief Larger incident displacement bound or zero for a fixed edge.
     */
    double moved_at_most_ = 0.;

    /**
     * @brief Maximum measured angle between outward normals in degrees.
     */
    std::optional<double> angle_after_deg_;
};

}

#endif
