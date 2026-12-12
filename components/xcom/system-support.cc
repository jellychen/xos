/**
 * @file system-support.cc
 * @brief Reports the plugin registration modes available in this build.
 */

#include "system-support.h"

#include "../dll/system-support.h"

namespace XOS::Xcom {

/**
 * @brief Classify the registry independently of the loader's export enumeration features.
 * @return Full support with a named entry lookup, partial support with linked factories alone.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
    return Dll::SupportsDynamicLoading() ? SystemSupport::SUPPORTED
                                         : SystemSupport::PARTIALLY_SUPPORTED;
}

}  // namespace XOS::Xcom
