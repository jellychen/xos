/**
 * @file system.cc
 * @brief Expose the compiled mapping backend and cooperative yield.
 */

#include "wait.h"
#include "target.h"

#if defined(XOS_SME_WINDOWS) || defined(XOS_SME_POSIX)
#include <thread>
#endif

namespace XOS::Sme {

/**
 * @brief Query the compiled native shared memory backend.
 * @return Support for interprocess mappings on this target.
 */
SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_SME_POSIX) || defined(XOS_SME_WINDOWS)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

namespace Detail {

/**
 * @brief Let another runnable participant enter a short critical section.
 */
void Yield() noexcept {
#if defined(XOS_SME_POSIX) || defined(XOS_SME_WINDOWS)
    std::this_thread::yield();
#endif
}

}  // namespace Detail

}  // namespace XOS::Sme
