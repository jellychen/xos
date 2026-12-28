/**
 * @file typeface.h
 * @brief Open one physical font on a background thread.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_FONT_TYPEFACE_H
#define APP_SR3D_COMPONENTS_ACT_FONT_TYPEFACE_H

#include "family.h"
#include "include/core/SkTypeface.h"

namespace XOS::Sr3d::Detail {

/** @brief Resolve a catalog member, returning null if the file is no longer available. */
[[nodiscard]] sk_sp<SkTypeface> LoadTypeface(Face face);

}

#endif
