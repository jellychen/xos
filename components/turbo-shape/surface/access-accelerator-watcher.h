/**
 * @file access-accelerator-watcher.h
 * @brief Access accelerator watcher for halfedge mesh.
 */

#ifndef TS_SURFACE_ACCESS_ACCELERATOR_WATCHER_H
#define TS_SURFACE_ACCESS_ACCELERATOR_WATCHER_H

#include "base/require.h"
#include "base/containers/noncopyable-nonheap.h"
#include "access-accelerator.h"

namespace XOS::TS::Surface {

/**
 * @brief Access accelerator watcher for halfedge connectivity.
 */
class AccessAcceleratorWatcher final : public XOS::TS::Base::NoncopyableNonheap {
private:

    /**
     * @brief Ref.
     */
    AccessAccelerator& ref_;

public:

    /**
     * @brief Initializes the access accelerator watcher from the supplied parameters.
     * @param ref Referenced value.
     */
    AccessAcceleratorWatcher(AccessAccelerator& ref) : ref_(ref) {
        ref_.Build();
    }

    /**
     * @brief Releases the resources held by this access accelerator watcher.
     */
    ~AccessAcceleratorWatcher() {
        ref_.Release();
    }
};

}

#endif
