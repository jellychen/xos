/**
 * @file lens-edit.h
 * @brief Keep a live optical preview separate from a single undoable lens change.
 */

#ifndef APP_SR3D_EVENT_LENS_EDIT_H
#define APP_SR3D_EVENT_LENS_EDIT_H

#include "../model/camera-lens.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Ask the document to commit a validated lens after an inspector gesture.
 */
struct LensEdit {
    /**
     * @brief Original lens for stale edit detection and the full precision replacement.
     */
    CameraLens before_;
    CameraLens after_;
};

/**
 * @brief Notify only the dashboard of a temporary lens or the baseline restored by Escape.
 */
class LensPreview final {
public:

    /**
     * @brief Preview the lens without changing the orbit or adding a history entry.
     * @param lens Validated camera settings for this window.
     */
    explicit LensPreview(CameraLens lens) : lens_(lens) {
    }

    /**
     * @brief Full precision values shared by the canvas and the conjugate readouts.
     */
    CameraLens lens_;
};

}

#endif
