/**
 * @file viewport-preview.h
 * @brief Transfer completed dashboard frames within the document's UI sequence.
 */

#ifndef APP_SR3D_EVENT_VIEWPORT_PREVIEW_H
#define APP_SR3D_EVENT_VIEWPORT_PREVIEW_H

#include "include/core/SkImage.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Retire the active viewport before another document takes its place.
 */
struct ViewportHidden {};

/** @brief Resume interactive rendering only after the tab has been mounted again. */
struct ViewportVisible {};

/**
 * @brief Small, immutable images owned by the original window's graphics device.
 */
struct ViewportPreview {
    sk_sp<SkImage> primary_;
    sk_sp<SkImage> comparison_;

    bool operator==(const ViewportPreview&) const = default;
};

}

#endif
