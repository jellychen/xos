/** @file timeline.h
 *  @brief Synchronous document-local transport and key editing messages.
 */
#ifndef APP_SR3D_EVENT_TIMELINE_H
#define APP_SR3D_EVENT_TIMELINE_H
#include "app/sr3d/model/simulation.h"
#include "app/sr3d/model/motion.h"
#include "app/sr3d/model/drop-curve.h"
#include <functional>

namespace XOS::Sr3d::Detail {
enum class PreviewStatus {
    IDLE,
    PLAYING,
    PAUSED,
    DROPPING,
    MEASURED,
    BAKING,
    FAILED
};

struct BakeSlice {
    int         index_;
    MotionKeys& samples_;
};

struct SeekTimeline {
    int        frame_;
    int        fps_;
    bool       reset_ = false;
    Simulation simulation_;
    int        trial_        = -1;       // An isolated drop never advances the document playhead.
    bool*      failed_       = nullptr;  // Synchronous renderer feedback only.
    DropCurve* curve_        = nullptr;
    float      subframe_     = 0;  // Signed offset from the transport's integer frame.
    float      trial_weight_ = 1;  // Presentation only, never fed back into the solver.
    BakeSlice* bake_         = nullptr;
    // The interactive transport retries unfinished requests on the next display tick.
    float* prepared_ = nullptr;
};

struct ReadMotionPose {
    int                             index_;
    std::function<void(MotionPose)> receive_;
};

struct EditMotion {
    std::map<int, MotionKeys>                          tracks_;
    std::map<int, Easing>                              easing_;
    std::map<int, std::shared_ptr<const MotionCurves>> curves_;
    // A null take releases the captured motion and restores the original keys.
    std::map<int, std::shared_ptr<const MotionKeys>> bakes_;
    std::optional<PlayRange>                         range_;
};
}
#endif
