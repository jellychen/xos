/**
 * @file access-accelerator.h
 * @brief Access accelerator for halfedge mesh.
 */

#ifndef TS_SURFACE_ACCESS_ACCELERATOR_H
#define TS_SURFACE_ACCESS_ACCELERATOR_H

#include "base/require.h"
#include "base/containers/noncopyable-nonheap.h"
#include "base/math/vector.h"
#include "constants.h"
#include "mesh.h"

namespace XOS::TS::Surface {

class Mesh;

/**
 * @brief Access accelerator for halfedge connectivity.
 */
class AccessAccelerator final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the access accelerator from the supplied parameters.
     * @param mesh Surface mesh borrowed for the operation.
     */
    AccessAccelerator(Mesh* mesh);

    /**
     * @brief Builds the access accelerator from the current inputs.
     */
    void Build();

    /**
     * @brief Releases the currently held resources.
     */
    void Release();

    /**
     * @brief Builds the access accelerator from the current inputs.
     * @param mesh Surface mesh borrowed for the operation.
     */
    static void Build(Mesh* mesh);

    /**
     * @brief Releases the currently held resources.
     * @param mesh Surface mesh borrowed for the operation.
     */
    static void Release(Mesh* mesh);

private:

    /**
     * @brief Surface mesh used by the current operation.
     */
    Mesh* mesh_ = nullptr;
};

}

#endif
