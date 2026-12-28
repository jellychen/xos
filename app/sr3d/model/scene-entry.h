/**
 * @file scene-entry.h
 * @brief A document-local outline independent of GPU instance order.
 */
#ifndef APP_SR3D_MODEL_SCENE_ENTRY_H
#define APP_SR3D_MODEL_SCENE_ENTRY_H

#include <cstdint>
#include <string>

namespace XOS::Sr3d::Detail {
using SceneId = std::uint64_t;
enum class SceneKind : std::uint8_t {
    OBJECT,
    LIGHT,
    FOLDER
};
enum class SceneDrop {
    BEFORE,
    INSIDE,
    AFTER
};

/** @brief Stable for the lifetime of a document, including undo and cross-window transfer. */
struct SceneEntry {
    SceneId     id_{};
    SceneKind   kind_{};
    int         index_ = -1;
    int         depth_{};
    std::string alias_;
    bool        expanded_                           = true;
    bool        operator==(const SceneEntry&) const = default;
};
}
#endif
