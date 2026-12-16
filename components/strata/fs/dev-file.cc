/**
 * @file dev-file.cc
 * @brief Bind a scoped file to its workspace without taking ownership of the volume.
 */

#include "dev-file.h"

#include "dev-cxx.h"

namespace XOS::Strata::Dev {

/**
 * @brief Create a closed descriptor bound to one workspace.
 * @param workspace Owner that must outlive this object.
 */
File::File(Workspace& workspace) noexcept : volume_(workspace.Native()) {
}

/**
 * @brief Attempt cleanup while preserving the caller's last native error.
 */
File::~File() {
    const int saved = errno;
    static_cast<void>(Close());
    errno = saved;
}

}
