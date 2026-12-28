/**
 * @file sculpt-cache.h
 * @brief Keep a warm validated spatial index for repeated strokes within a single window.
 */
#ifndef APP_SR3D_MODEL_SCULPT_CACHE_H
#define APP_SR3D_MODEL_SCULPT_CACHE_H
#include "mesh-version.h"

namespace XOS::TS::Sculpter {
class Session;
}

namespace XOS::Sr3d::Detail {
/** @brief Access only from the serial sculpt worker. A history move invalidates the identity. */
struct SculptCache {
    std::shared_ptr<TS::Surface::Mesh>     mesh_;
    std::shared_ptr<TS::Sculpter::Session> session_;
    std::weak_ptr<const MeshVersion>       last_;
    std::weak_ptr<const Cage>              source_;
    /** @brief Optional baseline display created before the first edit of a dense surface. */
    std::shared_ptr<const MeshVersion> baseline_;
    bool                               unedited_ = false;

    /** @brief Never equate an expired history entry with the imported source. */
    bool Matches(
        const std::shared_ptr<const Cage>&        cage,
        const std::shared_ptr<const MeshVersion>& original) const {
        return session_ && source_.lock() == cage &&
               (original ? last_.lock() == original : unedited_);
    }
};
}
#endif
