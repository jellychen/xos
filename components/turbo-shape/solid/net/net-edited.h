/**
 * @file net-edited.h
 * @brief Returns a validated new snapshot or an edit refusal.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NET_NET_EDITED_H
#define TS_SOLID_NET_NET_EDITED_H

#include "edge-edited.h"
#include "face-edited.h"
#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Outcome of one atomic control net edit.
 */
enum class NetEditStatus {
    /**
     * @brief All faces and edges were verified.
     */
    SUCCESS,

    /**
     * @brief Invalid selection, degree, span count or tolerance.
     */
    ARGUMENT,

    /**
     * @brief A requested net could not be read for editing.
     */
    NET,

    /**
     * @brief A rational net cannot use a polynomial certificate.
     */
    RATIONAL,

    /**
     * @brief The sample or certificate budget was exceeded.
     */
    TOO_MANY_SAMPLES,

    /**
     * @brief Shared knot layouts cannot be made identical.
     */
    SPANS_DIFFER,

    /**
     * @brief A neighbour could not accept the new trim.
     */
    HELD_EDGE,

    /**
     * @brief Incident held rows require different corners.
     */
    CORNER_HELD,

    /**
     * @brief One side is divided into incompatible edges.
     */
    SIDE_SPLIT,

    /**
     * @brief The certified displacement exceeds the requested tolerance.
     */
    PAST_TOLERANCE,

    /**
     * @brief The measured continuity order would decrease.
     */
    CONTINUITY_LOST,

    /**
     * @brief The fit, certificate or final shell validation failed.
     */
    FAILED
};

/**
 * @brief Transactional result, retaining no partial geometry on refusal.
 */
struct NetEdited {
    /**
     * @brief Outcome and additional input-net diagnostic.
     */
    NetEditStatus status_ = NetEditStatus::FAILED;
    NetStatus     reason_ = NetStatus::SUCCESS;

    /**
     * @brief Affected face and edge, when a refusal identifies one.
     */
    std::optional<std::size_t> face_, edge_;

    /**
     * @brief Observed movement bound or required sample count on refusal.
     */
    double      bound_   = 0.;
    std::size_t samples_ = 0;

    /**
     * @brief Measured orders and maximum normal angles for a continuity refusal.
     */
    std::array<int, 2>    orders_{};
    std::array<double, 2> angles_{};

    /**
     * @brief New immutable body and successful edit reports.
     */
    Body                    body_;
    std::vector<FaceEdited> faces_;
    std::vector<EdgeEdited> edges_;

    /**
     * @brief Tests whether the complete transaction succeeded.
     * @return True only for a published snapshot.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return status_ == NetEditStatus::SUCCESS && bool(body_);
    }
};

}

#endif
