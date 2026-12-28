/**
 * @file path.h
 * @brief Replay camera rays as one cancellable sculpt transaction.
 */
#ifndef TS_SCULPTER_STROKE_PATH_H
#define TS_SCULPTER_STROKE_PATH_H

#include "ray.h"
#include "../brushes/brush.h"

#include <functional>
#include <stop_token>

namespace XOS::TS::Sculpter {

class Session;

/** @brief Fractions refer to the model-space radius computed at first contact. */
struct StrokeOptions {
    double spacing_           = .2;
    double detail_            = .25;
    bool   pressure_strength_ = true;
    bool   pressure_radius_   = false;
};

/** @brief Only CHANGED yields a new set of touched vertices. */
enum class StrokeEvent {
    CHANGED,
    START,
    STEP,
    INPUT,
    FINISH
};
enum class StrokeResult {
    COMMITTED,
    UNCHANGED,
    MISSED,
    INVALID,
    CANCELLED
};

using RaySource      = std::function<std::optional<StrokeRay>()>;
using StrokeObserver = std::function<void(StrokeEvent)>;

/**
 * @brief Project, resample and apply one ray stream. All callbacks execute on the calling thread.
 * @param session Idle session. A successful edit creates exactly one undo step.
 * @param brush Tool settings. The first ray supplies the radius via its offset.
 * @param next Supply rays in time order, returning nullopt on release.
 * @param options Pressure, spacing and default relative detail when brush.detail_ is zero.
 * @param observe Read-only progress hook. START follows initial contact, STEP occurs between
 * interpolated dabs, INPUT after each motion and FINISH before commit. Never edit the session here.
 * @param stop Cancellation drops the complete stroke. Callback exceptions do the same and
 * propagate.
 * @return Commit outcome. A miss or invalid first ray leaves geometry unchanged.
 */
[[nodiscard]] StrokeResult ApplyRayStroke(
    Session&              session,
    Brush                 brush,
    const RaySource&      next,
    const StrokeOptions&  options = {},
    const StrokeObserver& observe = {},
    std::stop_token       stop    = {});
}
#endif
