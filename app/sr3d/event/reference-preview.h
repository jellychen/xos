/**
 * @file reference-preview.h
 * @brief Preview one guide's opacity without rebuilding the inspector.
 */
#ifndef APP_SR3D_EVENT_REFERENCE_PREVIEW_H
#define APP_SR3D_EVENT_REFERENCE_PREVIEW_H

namespace XOS::Sr3d::Detail {

/** @brief Window-local draft. Only the final command enters history. */
struct ReferencePreview {
    int object_;
    int opacity_;
};

}
#endif
