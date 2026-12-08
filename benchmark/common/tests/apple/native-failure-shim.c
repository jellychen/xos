/**
 * @file native-failure-shim.c
 * @brief Interposes native entry points for one-shot fault tests on macOS.
 */

#include "native-failure-shim.h"

#include <CommonCrypto/CommonRandom.h>
#include <CoreFoundation/CoreFoundation.h>
#include <errno.h>
#include <stddef.h>
#include <stdatomic.h>
#include <stdint.h>
#include <dirent.h>
#include <poll.h>
#include <sys/event.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

/**
 * @brief Holds the next fault and records which descriptor received it.
 */
struct PendingFailure {
    /**
     * @brief Operation that consumes this fault, or NONE after consumption.
     */
    NativeCall operation_;

    /**
     * @brief Native errno reported when the selected call fails.
     */
    int error_;

    /**
     * @brief Number of matching successful calls allowed before injection.
     */
    unsigned skip_;

    /**
     * @brief Descriptor captured at the point of failure, or -1 when inapplicable.
     */
    int descriptor_;
};

/**
 * @brief A fault applies only on the thread that arranged it.
 */
static _Thread_local struct PendingFailure pending = {.descriptor_ = -1};

/**
 * @brief Avoid touching lazy thread-local storage in unarmed calls during process startup.
 */
static _Atomic bool failureArmed;

/**
 * @brief Consume one matching fault before the real system call can run.
 * @param call Native function about to execute.
 * @param descriptor Associated descriptor, if any.
 * @return True when the wrapper should report a failure.
 */
static bool TakeFailure(NativeCall call, int descriptor) {
    if (!atomic_load_explicit(&failureArmed, memory_order_relaxed) || pending.operation_ != call) {
        return false;
    }
    if (pending.skip_ != 0) {
        --pending.skip_;
        return false;
    }
    pending.operation_  = NONE;
    pending.descriptor_ = descriptor;
    atomic_store_explicit(&failureArmed, false, memory_order_relaxed);
    errno = pending.error_;
    return true;
}

/**
 * @brief Allow testing cleanup after the native directory stream could not be opened.
 * @param descriptor Descriptor whose ownership would pass to the stream on success.
 * @return Directory stream or null on failure.
 */
static DIR* OpenDirectory(int descriptor) {
    return TakeFailure(FDOPENDIR, descriptor) ? NULL : fdopendir(descriptor);
}

/**
 * @brief Fail a directory read before advancing the cursor.
 * @param stream Borrowed directory stream.
 * @return Next record or null on error or exhaustion.
 */
static struct dirent* ReadDirectory(DIR* stream) {
    return TakeFailure(READDIR, -1) ? NULL : readdir(stream);
}

/**
 * @brief Fail metadata retrieval before writing any output.
 * @param descriptor Open file descriptor.
 * @param status Caller-owned native stat output.
 * @return Zero on success or minus one on failure.
 */
static int StatDescriptor(int descriptor, struct stat* status) {
    return TakeFailure(FSTAT, descriptor) ? -1 : fstat(descriptor, status);
}

/**
 * @brief Fail a timestamp update before changing the file.
 * @param descriptor Open file descriptor.
 * @param times Access and modification timestamps.
 * @return Zero on success or minus one on failure.
 */
static int SetTimes(int descriptor, const struct timespec* times) {
    return TakeFailure(FUTIMENS, descriptor) ? -1 : futimens(descriptor, times);
}

/**
 * @brief Fail a durability request before invoking the real sync.
 * @param descriptor Open file descriptor.
 * @return Zero on success or minus one on failure.
 */
static int SyncFile(int descriptor) {
    return TakeFailure(FSYNC, descriptor) ? -1 : fsync(descriptor);
}

/**
 * @brief Fail a permission change before touching native file metadata.
 * @param descriptor Open file descriptor.
 * @param mode Requested permission bits.
 * @return Zero on success or minus one on failure.
 */
static int SetMode(int descriptor, mode_t mode) {
    return TakeFailure(FCHMOD, descriptor) ? -1 : fchmod(descriptor, mode);
}

/**
 * @brief Fail a positioned read before filling any output bytes.
 * @param descriptor Open file descriptor.
 * @param data Borrowed output buffer.
 * @param bytes Buffer size.
 * @param offset Logical byte offset.
 * @return Transferred byte count or minus one on failure.
 */
static ssize_t ReadAt(int descriptor, void* data, size_t bytes, off_t offset) {
    return TakeFailure(PREAD, descriptor) ? -1 : pread(descriptor, data, bytes, offset);
}

/**
 * @brief Fail a positioned write before transferring any bytes.
 * @param descriptor Open file descriptor.
 * @param data Borrowed input buffer.
 * @param bytes Length of the input.
 * @param offset Logical byte offset.
 * @return Transferred byte count or minus one on failure.
 */
static ssize_t WriteAt(int descriptor, const void* data, size_t bytes, off_t offset) {
    return TakeFailure(PWRITE, descriptor) ? -1 : pwrite(descriptor, data, bytes, offset);
}

/**
 * @brief Reject an allocation before the kernel creates any mapped pages.
 * @param address Optional mapping address hint.
 * @param length Requested mapping length in bytes.
 * @param protection Native access flags.
 * @param flags Native mapping options.
 * @param descriptor Backing descriptor or -1 for anonymous storage.
 * @param offset Byte offset into the backing.
 * @return Base address or MAP_FAILED.
 */
static void*
Map(void* address, size_t length, int protection, int flags, int descriptor, off_t offset) {
    return TakeFailure(MMAP, descriptor)
               ? MAP_FAILED
               : mmap(address, length, protection, flags, descriptor, offset);
}

/**
 * @brief Reject a protection change while retaining the original access rights.
 * @param address Existing mapping base.
 * @param length Native range in bytes.
 * @param protection Requested access flags.
 * @return Zero on success or minus one on failure.
 */
static int Protect(void* address, size_t length, int protection) {
    return TakeFailure(MPROTECT, -1) ? -1 : mprotect(address, length, protection);
}

/**
 * @brief Fail one kqueue control or wait operation before the OS observes it.
 * @param queue Owned native kqueue descriptor.
 * @param changes Input control records.
 * @param changeCount Number of input records.
 * @param events Output readiness buffer.
 * @param eventCount Capacity of the output buffer.
 * @param flags Native wait flags.
 * @param timeout Native timeout or null for an indefinite wait.
 * @return Number of delivered events or minus one on failure.
 */
static int QueueEvent(
    int                      queue,
    const struct kevent64_s* changes,
    int                      changeCount,
    struct kevent64_s*       events,
    int                      eventCount,
    unsigned                 flags,
    const struct timespec*   timeout) {
    const int descriptor =
        changeCount == 1 && changes &&
                (changes->filter == EVFILT_READ || changes->filter == EVFILT_WRITE)
            ? (int)changes->ident
            : queue;
    return TakeFailure(KEVENT64, descriptor)
               ? -1
               : kevent64(queue, changes, changeCount, events, eventCount, flags, timeout);
}

/**
 * @brief Interrupt a poll-based wait without changing readiness state.
 * @param descriptors Borrowed input and output request array.
 * @param count Number of descriptors in the array.
 * @param timeout Timeout in milliseconds or -1.
 * @return Number of ready descriptors or minus one on failure.
 */
static int Poll(struct pollfd* descriptors, nfds_t count, int timeout) {
    return TakeFailure(POLL, -1) ? -1 : poll(descriptors, count, timeout);
}

/**
 * @brief Fail source allocation before the adapter publishes any host callbacks.
 * @param allocator Native allocator or null for the default.
 * @param order Dispatch ordering within the run loop.
 * @param context Borrowed source registration settings.
 * @return Retained source or null on failure.
 */
static CFRunLoopSourceRef
CreateSource(CFAllocatorRef allocator, CFIndex order, CFRunLoopSourceContext* context) {
    return TakeFailure(CF_SOURCE_CREATE, -1) ? NULL
                                             : CFRunLoopSourceCreate(allocator, order, context);
}

/**
 * @brief Return an entropy error without modifying the caller's buffer.
 * @param output Destination for platform entropy.
 * @param length Number of requested bytes.
 * @return Native random generator status.
 */
static CCRNGStatus GetEntropy(void* output, size_t length) {
    return TakeFailure(SECURE_RANDOM, -1) ? kCCRNGFailure : CCRandomGenerateBytes(output, length);
}

// Each entry pairs a replacement with the real function passed to dyld.
#define COMMON_TEST_INTERPOSE(replacement, original) \
    {(const void*)&replacement, (const void*)&original}

/**
 * @brief Dyld replacement pairs for the test executable linked to this library.
 * @details Calls originating inside this library continue to use the real entry points.
 */
__attribute__((used, section("__DATA,__interpose")))
const void* const kNativeInterpositions[][2] = {
    COMMON_TEST_INTERPOSE(OpenDirectory, fdopendir),
    COMMON_TEST_INTERPOSE(ReadDirectory, readdir),
    COMMON_TEST_INTERPOSE(StatDescriptor, fstat),
    COMMON_TEST_INTERPOSE(SetTimes, futimens),
    COMMON_TEST_INTERPOSE(SyncFile, fsync),
    COMMON_TEST_INTERPOSE(SetMode, fchmod),
    COMMON_TEST_INTERPOSE(ReadAt, pread),
    COMMON_TEST_INTERPOSE(WriteAt, pwrite),
    COMMON_TEST_INTERPOSE(Map, mmap),
    COMMON_TEST_INTERPOSE(Protect, mprotect),
    COMMON_TEST_INTERPOSE(QueueEvent, kevent64),
    COMMON_TEST_INTERPOSE(Poll, poll),
    COMMON_TEST_INTERPOSE(CreateSource, CFRunLoopSourceCreate),
    COMMON_TEST_INTERPOSE(GetEntropy, CCRandomGenerateBytes),
};

#undef COMMON_TEST_INTERPOSE

/**
 * @brief Prepare the next matching failure and reset the recorded descriptor.
 * @param call Native operation to match.
 * @param error Native errno to set.
 * @param skip Matching calls to pass through first.
 */
void ArmNativeFailure(NativeCall call, int error, unsigned skip) {
    pending = (struct PendingFailure){
        .descriptor_ = -1, .operation_ = call, .error_ = error, .skip_ = skip};
    atomic_store_explicit(&failureArmed, true, memory_order_relaxed);
}

/**
 * @brief Report whether the configured call reached its wrapper.
 * @return True when no failure remains pending.
 */
bool NativeFailureConsumed(void) {
    return pending.operation_ == NONE;
}

/**
 * @brief Inspect the descriptor involved in the most recent injected failure.
 * @return Captured descriptor or -1 when the operation had none.
 */
int FailedNativeDescriptor(void) {
    return pending.descriptor_;
}
