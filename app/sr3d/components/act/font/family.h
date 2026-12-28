/**
 * @file family.h
 * @brief Group catalog members without duplicating font files or metadata.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_FONT_FAMILY_H
#define APP_SR3D_COMPONENTS_ACT_FONT_FAMILY_H

#include "components/system-fonts/system-fonts.h"

namespace XOS::Sr3d::Detail {

using Face = const SystemFonts::Font*;

/** @brief One family in the immutable source order, with normalized search keys. */
struct FontFamily {
    std::string              name_;
    std::string              key_;
    std::vector<Face>        faces_;
    std::vector<std::string> keys_;
    std::size_t              match_ = 0;
};

}

#endif
