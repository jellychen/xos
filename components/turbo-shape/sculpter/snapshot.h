/**
 * @file snapshot.h
 * @brief Opaque, persistent mesh snapshot for sculpt history.
 */

#ifndef TS_SCULPTER_SNAPSHOT_H
#define TS_SCULPTER_SNAPSHOT_H

#include "mask-mode.h"

#include <memory>

namespace XOS::TS::Surface {
class Mesh;
}

namespace XOS::TS::Sculpter {

namespace Detail {
class VertexTree;
}

/**
 * @brief Pins COW pages independently of the session's bounded stroke history.
 */
class Snapshot final {
    friend class Session;

public:

    /**
     * @brief Reports whether a successful capture populated this handle.
     * @return True for a populated handle. Rollback also verifies session ownership.
     */
    [[nodiscard]] bool IsValid() const noexcept {
        return static_cast<bool>(state_);
    }

private:

    /**
     * @brief Mesh and all attributes retained until the last snapshot owner releases them.
     */
    std::shared_ptr<const Surface::Mesh> state_;

    /**
     * @brief Session identity and source of the initial displacement reference.
     */
    std::shared_ptr<const Surface::Mesh> origin_;

    /**
     * @brief Matching point hierarchy, shared until an affected branch is refitted.
     */
    std::shared_ptr<Detail::VertexTree> tree_;

    /**
     * @brief Selection behavior belonging to these exact mask values.
     */
    MaskMode mask_mode_ = MaskMode::PROTECT;
};

}

#endif
