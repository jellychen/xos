/**
 * @file picker-thumbnail.h
 * @brief Keep a decoded file preview with its original dimensions.
 */

#ifndef XOS_UI_VIEW_X_PICKER_THUMBNAIL_H
#define XOS_UI_VIEW_X_PICKER_THUMBNAIL_H

#include "include/core/SkImage.h"
#include "include/core/SkSize.h"

namespace XOS::UI::Detail {

/**
 * @brief The modal thumbnail and original image dimensions.
 */
struct PickerThumbnail {
    /**
     * @brief Decoded, immutable image ready for either renderer.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Native image width and height after applying orientation.
     */
    SkISize dimensions_ = SkISize::MakeEmpty();
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_VIEW_X_PICKER_THUMBNAIL_H
