/**
 * @file topology.h
 * @brief Exchange immutable mesh candidates and component picks on a window channel.
 */
#ifndef APP_SR3D_EVENT_TOPOLOGY_H
#define APP_SR3D_EVENT_TOPOLOGY_H

#include "app/sr3d/model/topology.h"
#include <functional>

#include "part-pick.h"
#include "cut-preview.h"
#include "part-drag.h"
#include "part-preview.h"

#include "read-cage.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Deliver a complete result to the requesting window only.
 */
struct MeshReady {
    std::uint64_t                      ticket_;
    std::shared_ptr<const MeshVersion> version_;
    std::shared_ptr<const PartIds>     selection_;
    /** @brief Give the inspector a recovery action only for a rejected subdivision. */
    bool subdivision_failed_ = false;
};

}

#endif
