/**
 * @file v.h
 * @brief Material families and preset thumbnails.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_MATERIAL_KIND_V_H
#define APP_SR3D_COMPONENTS_MODULE_MATERIAL_KIND_V_H
#include "../base/base.h"
#include "app/sr3d/model/finish.h"

namespace XOS::Sr3d::Detail {
/** @brief Show the six distinct PBR families. */
[[nodiscard]] Node MaterialKinds(FinishKind family, const Dispatch& send);
/** @brief Generate the packaged family sphere with the chosen surface tint. */
[[nodiscard]] Node FinishBall(const Finish& finish, float size);
/** @brief Resolve a localized material family. */
[[nodiscard]] Key FamilyName(FinishKind kind);
}
#endif
