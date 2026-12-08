/**
 * @file native-failure-shim.h
 * @brief Controls synchronous macOS fault injection within the test executable.
 */

#ifndef COMMON_TESTS_APPLE_NATIVE_FAILURE_SHIM_H
#define COMMON_TESTS_APPLE_NATIVE_FAILURE_SHIM_H

#ifdef __cplusplus
#define COMMON_TEST_NOEXCEPT noexcept
namespace XOS::Common::Tests {
extern "C" {
#else
#define COMMON_TEST_NOEXCEPT
#include <stdbool.h>
#endif

/**
 * @brief Native entry points that can fail once on the calling test thread.
 */
typedef enum NativeCall {
    /**
     * @brief No pending failure.
     */
    NONE,
    /**
     * @brief Open a directory stream.
     */
    FDOPENDIR,
    /**
     * @brief Retrieve the next directory entry.
     */
    READDIR,
    /**
     * @brief Retrieve metadata for a descriptor.
     */
    FSTAT,
    /**
     * @brief Set descriptor timestamps.
     */
    FUTIMENS,
    /**
     * @brief Synchronize a file to disk.
     */
    FSYNC,
    /**
     * @brief Change descriptor permissions.
     */
    FCHMOD,
    /**
     * @brief Read at an explicit file offset.
     */
    PREAD,
    /**
     * @brief Write at an explicit file offset.
     */
    PWRITE,
    /**
     * @brief Create a native mapping.
     */
    MMAP,
    /**
     * @brief Change page access.
     */
    MPROTECT,
    /**
     * @brief Modify or wait for a kqueue.
     */
    KEVENT64,
    /**
     * @brief Wait for readiness through poll.
     */
    POLL,
    /**
     * @brief Allocate a run-loop source.
     */
    CF_SOURCE_CREATE,
    /**
     * @brief Acquire platform entropy.
     */
    SECURE_RANDOM,
} NativeCall;

/**
 * @brief Make one matching native call fail on the current test thread.
 * @param call Native operation to match.
 * @param error Native errno to report.
 * @param skip Number of calls to pass through before failing one.
 * @pre Only one test thread may arm a failure at a time.
 */
void ArmNativeFailure(NativeCall call, int error, unsigned skip) COMMON_TEST_NOEXCEPT;

/**
 * @brief Check whether the test exercised its scheduled failure.
 * @return True after the fault has been consumed.
 */
bool NativeFailureConsumed(void) COMMON_TEST_NOEXCEPT;

/**
 * @brief Read the descriptor supplied to the failed call.
 * @return Descriptor or -1 for operations with no descriptor.
 */
int FailedNativeDescriptor(void) COMMON_TEST_NOEXCEPT;

#ifdef __cplusplus
}  // extern "C"
}  // namespace XOS::Common::Tests
#endif
#undef COMMON_TEST_NOEXCEPT

#endif  // COMMON_TESTS_APPLE_NATIVE_FAILURE_SHIM_H
