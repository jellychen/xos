/**
 * @file identity.cc
 * @brief Native system identity and bounded host name retrieval.
 */

#include "user/include/sys/utsname.h"

#include "user/include/errno.h"
#include "user/include/unistd.h"
#if defined(MINIOS_FOREGROUND_USER)
#include "user/foreground-call.h"
#else
#include "arch/arm64/user-call.h"
#endif

namespace {

using XOS::MiniOS::Abi::Syscall;

/**
 * @brief Validates the complete destination in the kernel before any write.
 * @param call Requested system identification operation.
 * @param output User buffer, possibly crossing a page boundary.
 * @param capacity Maximum number of bytes for a node name.
 * @return Zero on success or -1 with the translated syscall error.
 */
[[nodiscard]] int Query(Syscall call, void* output, size_t capacity) noexcept {
    const auto address = reinterpret_cast<uintptr_t>(output);
#if defined(MINIOS_FOREGROUND_USER)
    const auto result = XOS::MiniOS::User::InvokeForeground(call, address, capacity, 0);
#else
    const auto result = XOS::MiniOS::User::Invoke(call, address, capacity);
#endif
    if (result < 0) {
        errno = static_cast<int>(-result);
        return -1;
    }
    return 0;
}

}  // namespace

/**
 * @brief Requests all five fields from the running kernel.
 * @param name Writable caller-owned record.
 * @return Zero on success or -1 with errno on failure.
 */
extern "C" int uname(utsname* name) noexcept {
    return Query(Syscall::UNAME, name, sizeof(*name));
}

/**
 * @brief Copies the kernel node name, including its terminator when space permits.
 * @param name Destination for the host name, ignored when namelen is zero.
 * @param namelen Available bytes in the destination.
 * @return Zero even on truncation or -1 with errno on failure.
 */
extern "C" int gethostname(char* name, size_t namelen) noexcept {
    return Query(Syscall::GET_HOST_NAME, name, namelen);
}
