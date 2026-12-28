/**
 * @file scene-outline.h
 * @brief Preorder hierarchy with contiguous subtrees and stable row identities.
 */
#ifndef APP_SR3D_MODEL_SCENE_OUTLINE_H
#define APP_SR3D_MODEL_SCENE_OUTLINE_H

#include "scene-entry.h"
#include "scene-pages.h"
#include <set>
#include <vector>

namespace XOS::Sr3d::Detail {
class SceneOutline {
public:

    static constexpr int   kMaxDepth   = 32;
    static constexpr int   kMaxFolders = 4096;
    ScenePages<SceneEntry> rows_;
    bool                   operator==(const SceneOutline&) const = default;

    /** @brief Allocate a fresh identity independent of array offsets and undo branches. */
    static SceneId NewId();
    /** @brief Reconstruct the original flat ordering of legacy documents. */
    static SceneOutline Flat(int objects, int lights);
    /** @brief Check depth, identity and one-to-one correspondence with the document arrays. */
    [[nodiscard]] bool Valid(int objects, int lights) const;
    /** @brief Locate a row by permanent identity, returning -1 on a stale request. */
    [[nodiscard]] int Find(SceneId id) const;
    /** @brief Resolve a renderer index to a tree identity. */
    [[nodiscard]] SceneId Id(SceneKind kind, int index) const;
    /** @brief Find the first row following a complete subtree. */
    [[nodiscard]] int End(int first) const;
    /** @brief Expand every ancestor of an existing row. */
    bool Reveal(SceneId id);
    /** @brief Insert a named group or a renderer leaf at the start of its parent. */
    SceneId Insert(SceneKind kind, int index, SceneId parent = 0, std::string name = {});
    /** @brief Transfer whole subtrees in preorder, rejecting cycles and excessive nesting. */
    bool Move(const std::set<SceneId>& ids, SceneId target, SceneDrop where);
    /** @brief Resolve overlapping subtree selections exactly once. */
    [[nodiscard]] std::set<SceneId> Descendants(const std::set<SceneId>& ids) const;
    /** @brief Erase a complete selection and compact only the associated renderer indices. */
    void Erase(const std::set<SceneId>& ids);
    /** @brief Compare persisted structure independently of disclosure state. */
    [[nodiscard]] bool SameContent(const SceneOutline& other) const;
};
}
#endif
