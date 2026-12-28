/**
 * @file sample.h
 * @brief Prepared font data shared by the name row and editable preview.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_FONT_SAMPLE_H
#define APP_SR3D_COMPONENTS_ACT_FONT_SAMPLE_H

#include "typeface.h"
#include "include/core/SkPicture.h"

namespace XOS::Sr3d::Detail {

/** @brief Immutable after handoff. Replaying the name requires no text layout. */
struct FontSample {
    sk_sp<SkTypeface> face_;
    sk_sp<SkPicture>  name_;
    float             width_ = 0;
};

/** @brief Open the face and shape the localized label on the worker. */
[[nodiscard]] FontSample PrepareSample(Face face, const std::string& name);

}

#endif
