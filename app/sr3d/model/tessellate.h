/**
 * @file tessellate.h
 * @brief Keep display and edit picking on the same polygon diagonal policy.
 */
#ifndef APP_SR3D_MODEL_TESSELLATE_H
#define APP_SR3D_MODEL_TESSELLATE_H

#include "cage.h"
#include "soup/tess/indices.h"

namespace XOS::Sr3d::Detail {
/** @brief Emit indexed triangles and a contiguous index range for each input polygon. */
[[nodiscard]] bool Tessellate(const Cage& data, TS::SoupTrianglesIndicesContainer& triangles);
}
#endif
