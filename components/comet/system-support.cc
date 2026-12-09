/**
 * @file system-support.cc
 * @brief Implements the public compile-time platform support query.
 */

#include "system-support.h"

namespace XOS::Comet {

/**
 * @brief Report compiled capabilities.
 * @return Support classification.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#ifdef XOS_COMET_NATIVE
    return XOS::SystemSupport::SUPPORTED;
#else
    return XOS::SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Comet
