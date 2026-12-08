/**
 * @file io-run-loop.h
 * @brief Runs bounded tasks and tracked overlapped I/O through a Win32 completion port.
 */

#ifndef COMMON_THREAD_BACKEND_WINDOWS_IO_RUN_LOOP_H
#define COMMON_THREAD_BACKEND_WINDOWS_IO_RUN_LOOP_H

#include "job-notification.h"
#include "../../sequenced-task-runner.h"
#include "../../../functional/once-callback.h"
#include "../../../functional/repeating-callback.h"
#include "../../../types/result.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <system_error>
#include <type_traits>
#include <utility>

struct _OVERLAPPED;

namespace XOS::Common {

/**
 * @brief Drives overlapped I/O, job notifications and Common tasks on an owning thread.
 * @details Register handles opened for overlapped I/O. The caller keeps each registered handle
 *          open until it is unregistered or the loop has drained. Windows keeps the association
 *          until the underlying handle is closed. The loop owns each accepted OVERLAPPED and
 *          its completion callback until it removes the native packet. A callback may own its
 *          I/O buffers. Quit rejects new work and discards callbacks after draining their packets.
 *          Run and destruction are owner-thread operations. Use GetTaskRunner to post or cancel
 *          tasks from other threads.
 */
class WindowsIoRunLoop final {
public:

    /**
     * @brief Native Win32 handle used for overlapped I/O endpoints and job objects.
     */
    using NativeHandle = void*;

    /**
     * @brief Registration identity within this loop.
     */
    using RegistrationId = std::uint64_t;

    /**
     * @brief Operation identity within this loop, valid until its completion is removed.
     */
    using OperationId = std::uint64_t;

    /**
     * @brief Identity of a job registration on this loop, encoded in the completion key.
     */
    using JobRegistrationId = std::uintptr_t;

    /**
     * @brief Byte count and error as reported by the I/O completion port.
     */
    struct Completion {
        /**
         * @brief Number of bytes the kernel reported, including on a partial failure.
         */
        std::uint32_t bytes_;

        /**
         * @brief Empty on success, otherwise a Win32 system error such as ERROR_OPERATION_ABORTED.
         */
        std::error_code error_;
    };

    /**
     * @brief Move-only completion invoked once on the owner for the native result.
     */
    using CompletionCallback = OnceCallback<void(Completion)>;

    /**
     * @brief Receives one native job message on the owner without copying its payload.
     * @details The notification reference stays valid until the callback returns.
     */
    using JobCallback = RepeatingCallback<void(const WindowsJobNotification&)>;

    /**
     * @brief Open an I/O completion port for tasks and overlapped requests on the calling thread.
     * @param taskCapacity Positive maximum number of queued Common tasks.
     * @param handleCapacity Positive maximum number of live I/O and job registrations combined.
     * @param operationCapacity Positive maximum number of outstanding native operations.
     * @throws std::invalid_argument If any capacity is zero.
     * @throws std::bad_alloc If queue or operation storage cannot be allocated.
     * @throws std::system_error If an I/O completion port or wake timer cannot be created.
     */
    WindowsIoRunLoop(
        std::size_t taskCapacity,
        std::size_t handleCapacity,
        std::size_t operationCapacity);

    /**
     * @brief Cancel and drain native operations before releasing the completion port.
     * @details May wait until the underlying driver completes pending I/O.
     * @pre Call on the owning thread outside Run and after external calls on this adapter finish.
     */
    ~WindowsIoRunLoop();

    /**
     * @brief Borrow the task destination associated with this I/O thread.
     * @return A cross-thread posting handle that safely rejects work after shutdown.
     */
    [[nodiscard]] SequencedTaskRunner GetTaskRunner() const noexcept;

    /**
     * @brief Associate a borrowed handle with the loop's completion port.
     * @param handle Open overlapped Win32 handle without outstanding operations or a foreign port.
     * @return Registration identity or an error, including no_buffer_space at the handle limit.
     * @throws std::bad_alloc If registration storage cannot be allocated.
     * @pre Call on the owner. Submit every operation on the registered handle through this loop.
     */
    [[nodiscard]] Result<RegistrationId, std::error_code> RegisterHandle(NativeHandle handle);

    /**
     * @brief Release an idle registration and its slot.
     * @param registration Local identity returned by RegisterHandle.
     * @return Success or device_or_resource_busy if a native packet is still owed.
     * @details The caller owns the handle and can close it after this call. Windows maintains
     *          the native association until close, including if this function has succeeded.
     * @pre Call on the owner.
     */
    [[nodiscard]] Result<void, std::error_code> UnregisterHandle(RegistrationId registration);

    /**
     * @brief Subscribe a job object to notifications on this loop's completion port.
     * @param job Job handle with JOB_OBJECT_SET_ATTRIBUTES access and no port association.
     * @param callback Handler transferred only on success. It may unregister itself.
     * @return Local registration identity, no_buffer_space at the handle limit, or a native error.
     * @details The loop duplicates the handle. The duplicate keeps the job alive and delays
     *          any kill-on-last-close policy until the registration releases it. Attach before
     *          adding processes when possible. Job notifications are best effort, except for
     *          notification-limit messages. The caller retains control of its original handle.
     * @throws std::bad_alloc If registration storage cannot be allocated.
     * @pre Call on the owner and leave management of this job's association to the loop.
     */
    [[nodiscard]] Result<JobRegistrationId, std::error_code> RegisterJobObject(
        NativeHandle  job,
        JobCallback&& callback);

    /**
     * @brief Revoke a job callback and detach its native completion port association.
     * @param registration Local identity returned by RegisterJobObject.
     * @return Success or an error explaining why native detachment failed. operation_not_supported
     *         indicates that the runtime does not support detachment.
     * @details Even on a detach error, queued messages for this registration are ignored and the
     *          duplicate is released. The caller can close or retain its original handle. A
     *          callback that unregisters itself may finish.
     * @pre Call on the owner.
     */
    [[nodiscard]] Result<void, std::error_code> UnregisterJobObject(JobRegistrationId registration);

    /**
     * @brief Reserve a stable OVERLAPPED and start exactly one native operation.
     * @tparam Starter Nothrow callable accepting the registered handle and request by reference.
     * @param registration Local identity of the endpoint for the new request.
     * @param start Borrowed callable invoked synchronously with a zero-initialized OVERLAPPED.
     * @param callback Completion moved only when the operation is accepted.
     * @return Operation identity or the rejection error. no_buffer_space leaves the starter
     *         uncalled. A starter must return an empty error when exactly one native packet is
     *         expected, including ERROR_IO_PENDING and synchronous success with normal
     *         notification settings. Return an error only if no packet will be queued.
     * @details Keep notification enabled, including for synchronous completion. Use the supplied
     *          handle and request, and keep all native buffers alive until packet removal. Do not
     *          free or reuse the request while pending. Cancellation can race normal success.
     * @pre Call on the owner. The starter must not run or destroy the loop.
     */
    template <class Starter>
        requires(
            std::is_object_v<Starter> && std::is_nothrow_invocable_r_v<
                                             std::error_code,
                                             const Starter&,
                                             NativeHandle,
                                             ::_OVERLAPPED&>)
    [[nodiscard]] Result<OperationId, std::error_code>
    Submit(RegistrationId registration, const Starter& start, CompletionCallback&& callback) {
        return SubmitImpl(
            registration,
            std::addressof(start),
            [](const void* source, NativeHandle handle, ::_OVERLAPPED& request) noexcept {
                return static_cast<std::error_code>(
                    std::invoke(*static_cast<const Starter*>(source), handle, request));
            },
            std::move(callback));
    }

    /**
     * @brief Request native cancellation of one accepted operation.
     * @param operation Local identity of the operation.
     * @return True when Windows accepts cancellation, false for a stale or already completed
     *         operation, or the Win32 error on failure. Await the original completion to determine
     *         whether cancellation won the race. This call does not release the request.
     * @pre Call on the owner.
     */
    [[nodiscard]] Result<bool, std::error_code> Cancel(OperationId operation);

    /**
     * @brief Run the queue and completion port until Quit, then drain accepted native requests.
     * @throws std::system_error If waiting on the completion port fails.
     * @details User callback exceptions are logged.
     * @pre Call on the owner outside an active Run or native starter.
     */
    void Run();

    /**
     * @brief Reject new work, discard queued tasks, and wake the owner to cancel and drain I/O.
     * @details May be called from another thread while the adapter is alive. A callback that has
     *          already been claimed may finish.
     */
    void Quit();

    /**
     * @brief Check whether the calling thread owns this loop.
     * @return True on the thread that constructed the adapter.
     */
    [[nodiscard]] bool IsOnOwningThread() const noexcept;

private:

    class Impl;

    /**
     * @brief Borrowed native submission function with an opaque context.
     */
    using StartThunk = std::error_code (*)(const void*, NativeHandle, ::_OVERLAPPED&) noexcept;

    /**
     * @brief Validate, reserve and start one native operation.
     * @param registration Local identity of a borrowed handle.
     * @param source Starter object valid for the duration of the call.
     * @param start Thunk to invoke the object exactly once.
     * @param callback Completion callback transferred only on acceptance.
     * @return Operation identity or the rejection error.
     */
    [[nodiscard]] Result<OperationId, std::error_code> SubmitImpl(
        RegistrationId       registration,
        const void*          source,
        StartThunk           start,
        CompletionCallback&& callback);

    /**
     * @brief Completion port, queue, and stable operation storage.
     */
    const std::unique_ptr<Impl> impl_;
};

}  // namespace XOS::Common

#endif  // COMMON_THREAD_BACKEND_WINDOWS_IO_RUN_LOOP_H
