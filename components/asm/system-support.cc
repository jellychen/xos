/**
 * @file system-support.cc
 * @brief Checks executable page permissions in the current process.
 */

#include "system-support.h"

#include "arch/function.h"
#include "arch/select.h"
#include "platform.h"

namespace XOS::ASM {

/**
 * @brief Tests publication without entering the temporary mapping.
 * @return The current availability of native memory and arithmetic encoding.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    /*
     * A raw-only target still supports callers supplying their own instructions.
     * The probe byte is never called.
     */
#if defined(XOS_ASM_NO_ENCODER)
    constexpr std::uint8_t kProbe[]   = {0};
    const auto             probe      = Platform::Allocate(kProbe);
    constexpr auto         kAvailable = SystemSupport::PARTIALLY_SUPPORTED;
#else
    const auto probe = Compile(Op::ADD);
#if defined(XOS_ASM_NATIVE_FUNCTION)
    constexpr auto kAvailable = SystemSupport::SUPPORTED;
#else
    constexpr auto kAvailable = SystemSupport::PARTIALLY_SUPPORTED;
#endif
#endif
    return probe.GetStatus() == Status::READY ? kAvailable : SystemSupport::UNSUPPORTED;
}

}
