/**
 * @file channels.h
 * @brief Independent non-destructive sculpt mask, face group and vertex paint commands.
 */
#ifndef TS_SCULPTER_SESSION_CHANNELS_H
#define TS_SCULPTER_SESSION_CHANNELS_H
#include "mask.h"
#include <memory>
#include <functional>
#include <stop_token>
#include <glm/vec3.hpp>

namespace XOS::TS::Surface {
class Mesh;
}

namespace XOS::TS::Sculpter {
/** @brief One command creates at most one undoable document version. */
enum class ChannelEdit {
    CLEAR_MASK,
    INVERT_MASK,
    SOFTEN,
    SHARPEN,
    GROW,
    SHRINK,
    GROUP_MASK,
    CLEAR_GROUPS,
    FILL_COLOR,
    CLEAR_COLOR,
    /** @brief Add all open rims to the current mask. */
    BOUNDARY_MASK,
    /** @brief Label faces with at least half of their corner weights masked. */
    MASK_TO_GROUP,
    MASK_REGION,
    UNMASK_REGION
};

/** @brief Pure local-space selector. The engine does not retain the predicate. */
using MaskRegion = std::function<bool(glm::dvec3)>;

/** @brief Distinguish no-op commands from invalid input and interruption. */
enum class ChannelStatus {
    EDITED,
    UNCHANGED,
    INVALID,
    CANCELLED
};

/**
 * @brief Evaluate an attribute-only edit without modifying the source or changing incidence.
 * @param source Immutable indexed input.
 * @param result Receives a new surface only on EDITED.
 * @param edit Requested mask, label or paint update.
 * @param mode Mask rule for whole-surface color fills.
 * @param color Linear RGB paint in the unit cube.
 * @param group Positive face group to read or write.
 * @param stop Optional interruption request.
 * @param region Required for projected add and subtract operations.
 * @return Status of this isolated transaction.
 */
[[nodiscard]] ChannelStatus EditChannel(
    const Surface::Mesh&            source,
    std::shared_ptr<Surface::Mesh>& result,
    ChannelEdit                     edit,
    MaskMode                        mode   = MaskMode::PROTECT,
    glm::vec3                       color  = glm::vec3(1),
    int                             group  = 1,
    std::stop_token                 stop   = {},
    const MaskRegion&               region = {});
}
#endif
