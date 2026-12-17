/**
 * @file snapshot.h
 * @brief Opaque, persistent mesh snapshot for sculpt history.
 */

#ifndef TS_SCULPTER_SNAPSHOT_H
#define TS_SCULPTER_SNAPSHOT_H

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
     * @return False for an empty handle or an externally modified session.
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
};

}

#endif
