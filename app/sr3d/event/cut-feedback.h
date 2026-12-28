/**
 * @file cut-feedback.h
 * @brief Announce changes to the loop-cut preview without rebuilding the viewport.
 */

#ifndef APP_SR3D_EVENT_CUT_FEEDBACK_H
#define APP_SR3D_EVENT_CUT_FEEDBACK_H

namespace XOS::Sr3d::Detail {

/**
 * @brief Report transitions between aiming and a valid single or multiple cut.
 */
struct CutFeedback {
    /**
     * @brief Preview count, zero when no strip is highlighted.
     */
    int count_;
};

}

#endif
