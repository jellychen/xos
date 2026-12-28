/**
 * @file mirror-frame.h
 * @brief Exchange one immutable local bisect and reflection with its window.
 */
#ifndef APP_SR3D_EVENT_MIRROR_FRAME_H
#define APP_SR3D_EVENT_MIRROR_FRAME_H

#include "part-drag.h"
#include "topology.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief The editable source and the reflected result use separate index spaces.
 *        Only Apply installs result_ and its mapped selection in the document.
 */
struct MirrorFrame {
    std::uint64_t               sequence_{};
    std::shared_ptr<const Cage> source_;
    MeshRequest                 request_;
    std::optional<PartDrag>     drag_;
    MeshReady                   result_{};
};

}
#endif
