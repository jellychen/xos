/**
 * @file world-geometry.h
 * @brief Shared world-space polygon bridge for off-thread operations.
 */
#ifndef APP_SR3D_MODEL_WORLD_GEOMETRY_H
#define APP_SR3D_MODEL_WORLD_GEOMETRY_H
#include "project-part.h"

namespace XOS::Sr3d::Detail {
/** @brief Append indexed world geometry, correcting negative determinants. */
[[nodiscard]] bool AppendWorld(Cage& out, const ProjectPart& part);
/** @brief Convert validated polygon rings to Turbo Shape buffers. */
[[nodiscard]] TS::Soup SoupFrom(const Cage& data);
}
#endif
