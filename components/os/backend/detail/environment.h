/**
 * @file environment.h
 * @brief Declares environment operations supplied by the selected backend.
 */

#ifndef NXR_OS_BACKEND_DETAIL_ENVIRONMENT_H
#define NXR_OS_BACKEND_DETAIL_ENVIRONMENT_H

#include "../../environment.h"

#if defined(NXR_OS_HAS_NATIVE) ||            \
    (defined(NXR_OS_HAS_LIBC_ENVIRONMENT) && \
     (defined(__EMSCRIPTEN_PTHREADS__) || (defined(__wasi__) && defined(__STDCPP_THREADS__))))
#define NXR_OS_HAS_ENVIRONMENT_MUTEX
#include <mutex>
#endif

namespace XOS::OS::Detail {

#ifdef NXR_OS_HAS_ENVIRONMENT_MUTEX
/**
 * @brief Return the mutex shared by calls that access or replace the native environment.
 * @return Process-wide lock owned by this component.
 */
[[nodiscard]] std::mutex& EnvironmentMutex() noexcept;
#endif

/**
 * @brief Copy the native process environment.
 * @return Owned snapshot or an error.
 */
[[nodiscard]] Result<Environment> ReadEnvironment();

/**
 * @brief Copy a native process variable.
 * @param name Validated environment variable name.
 * @return Owned value, an empty optional for an absent variable, or an error.
 */
[[nodiscard]] Result<std::optional<std::string>> ReadEnv(std::string_view name);

/**
 * @brief Write or erase a native process variable.
 * @param name Validated environment variable name.
 * @param value Validated value, or null to erase the entry.
 * @return Success or an error.
 */
[[nodiscard]] Result<void> WriteEnv(std::string_view name, const std::string_view* value);

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_DETAIL_ENVIRONMENT_H
