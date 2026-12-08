/**
 * @file io-run-loop.cc
 * @brief Dispatches tracked overlapped operations and Common tasks on a Win32 completion port.
 */

#include "io-run-loop.h"
#include "../../sequence-token.h"
#include "../../../diagnostics/check.h"
#include "../../../diagnostics/log.h"
#include "../../../functional/scope-exit.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <vector>

#include <windows.h>

namespace XOS::Common {
namespace {

/**
 * @brief Keys reserved for queue wakeups and overlapped I/O. Higher keys identify jobs.
 */
constexpr ULONG_PTR kWakeKey = 0;
constexpr ULONG_PTR kIoKey   = 1;

/**
 * @brief Maximum tasks run before permitting another completion to proceed.
 */
constexpr std::size_t kTaskBatch = 32;

/**
 * @brief Stable slot owned by the loop from submission until completion packet removal.
 */
struct Operation {
    /**
     * @brief Storage borrowed by the Windows kernel.
     */
    OVERLAPPED request_{};
    /**
     * @brief Zero when the slot is vacant.
     */
    WindowsIoRunLoop::OperationId id_ = 0;
    /**
     * @brief Endpoint for CancelIoEx.
     */
    WindowsIoRunLoop::RegistrationId registration_ = 0;
    /**
     * @brief Retains captures including I/O buffers.
     */
    WindowsIoRunLoop::CompletionCallback callback_;
    /**
     * @brief Next vacant slot, meaningful only on the free list.
     */
    std::size_t next_free_ = 0;
};

/**
 * @brief Check the two I/O limits before allocating the stable slot array.
 * @param handles Maximum live handle registrations.
 * @param operations Maximum simultaneous native requests.
 * @return Validated size of the operation array.
 * @throws std::invalid_argument If either limit is zero.
 */
std::size_t CheckCapacity(std::size_t handles, std::size_t operations) {
    if (handles == 0 || operations == 0) {
        throw std::invalid_argument("WindowsIoRunLoop capacities must be positive");
    }
    return operations;
}

/**
 * @brief Construct a system-category error without consulting mutable thread error state.
 * @param code Saved Win32 error value.
 * @return Error preserving the native code.
 */
std::error_code WindowsError(DWORD code) noexcept {
    return {static_cast<int>(code), std::system_category()};
}

/**
 * @brief Normalize explicit Win32 errors for an unavailable job association operation.
 * @param code Saved error from SetInformationJobObject.
 * @return Portable unsupported error or the original Win32 error.
 */
std::error_code JobAssociationError(DWORD code) noexcept {
    if (code == ERROR_NOT_SUPPORTED || code == ERROR_CALL_NOT_IMPLEMENTED ||
        code == ERROR_INVALID_FUNCTION) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return WindowsError(code);
}

/**
 * @brief Translate the next task deadline to the completion port's wait units.
 * @param queue Queue publishing its earliest eligible task time.
 * @return Whole milliseconds rounded up, or INFINITE for an idle queue.
 */
DWORD WaitTimeout(const TaskQueue& queue) noexcept {
    const auto due = queue.NextDeadline();
    if (!due || *due == Deadline::TimePoint::max()) {
        return INFINITE;
    }
    using Milliseconds           = std::chrono::milliseconds;
    const auto             delay = Deadline(*due).Remaining();
    constexpr Milliseconds kMaximum{INFINITE - 1};
    if (delay >= kMaximum) {
        return INFINITE - 1;
    }
    return static_cast<DWORD>(std::chrono::ceil<Milliseconds>(delay).count());
}

}  // namespace

/**
 * @brief Owns Win32 port state, the task queue, and operation bookkeeping.
 */
class WindowsIoRunLoop::Impl final {
public:

    /**
     * @brief Job callback paired with the native handle duplicated for its registration.
     */
    using JobRegistrations = std::map<JobRegistrationId, std::pair<HANDLE, JobCallback>>;

    /**
     * @brief Allocate bounded storage before publishing a port and retry timer.
     * @param tasks Maximum Common tasks pending.
     * @param handles Maximum live handle registrations.
     * @param operations Maximum simultaneous native requests.
     */
    Impl(std::size_t tasks, std::size_t handles, std::size_t operations)
        : queue_(tasks),
          handle_capacity_(handles),
          operations_(CheckCapacity(handles, operations)) {
        for (std::size_t index = 0; index < operations_.size(); ++index) {
            operations_[index].next_free_ = index + 1;
        }

        port_ = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
        if (!port_) {
            throw std::system_error(WindowsError(GetLastError()), "CreateIoCompletionPort");
        }
        ScopeExit closePort([this]() noexcept { CloseHandle(port_); });
        retry_timer_ = CreateThreadpoolTimer(&OnRetry, this, nullptr);
        if (!retry_timer_) {
            throw std::system_error(WindowsError(GetLastError()), "CreateThreadpoolTimer");
        }
        closePort.Release();
    }

    /**
     * @brief Stop internal notifications before closing the drained completion port.
     */
    ~Impl() {
        CHECK(pending_ == 0 && jobs_.empty());
        {
            const std::lock_guard lock(wake_mutex_);
            stopping_wake_ = true;
            SetThreadpoolTimer(retry_timer_, nullptr, 0, 0);
        }
        WaitForThreadpoolTimerCallbacks(retry_timer_, TRUE);
        CloseThreadpoolTimer(retry_timer_);
        CloseHandle(port_);
    }

    /**
     * @brief Wake the owner through the port, coalescing concurrent task producers.
     */
    void Wake() noexcept {
        if (!wake_pending_.exchange(true, std::memory_order_relaxed)) {
            PostWake();
        }
    }

    /**
     * @brief Check the shared budget of live overlapped endpoint and job registrations.
     * @return True if an additional registration can be admitted.
     */
    [[nodiscard]] bool CanRegister() const noexcept {
        return registrations_.size() < handle_capacity_ - jobs_.size();
    }

    /**
     * @brief Prevent further dispatch and release this job's association and handle.
     * @param entry Registered job to revoke. Its completion key is never reused.
     * @return Native detachment status, including unsupported on legacy runtimes.
     */
    [[nodiscard]] std::error_code RemoveJob(JobRegistrations::iterator entry) noexcept {
        // Detach from the registry before the host can run a capture destructor.
        auto                                removed = jobs_.extract(entry);
        const auto                          job     = removed.mapped().first;
        JOBOBJECT_ASSOCIATE_COMPLETION_PORT detached{};
        const auto                          success = SetInformationJobObject(
            job, JobObjectAssociateCompletionPortInformation, &detached, sizeof(detached));
        const auto code = success ? ERROR_SUCCESS : GetLastError();
        CloseHandle(job);
        if (success) {
            return {};
        }
        // The job handle and class were accepted at registration. Older kernels can reject
        // the null port as an invalid parameter or handle.
        if (code == ERROR_INVALID_PARAMETER || code == ERROR_INVALID_HANDLE) {
            return std::make_error_code(std::errc::operation_not_supported);
        }
        return JobAssociationError(code);
    }

    /**
     * @brief Stop job notifications before waiting for any pending native I/O packets.
     */
    void CloseJobs() noexcept {
        while (!jobs_.empty()) {
            const auto error = RemoveJob(jobs_.begin());
            if (error && error != std::errc::operation_not_supported) {
                Log(LogLevel::FAILURE, "WindowsIoRunLoop could not detach a job completion port");
            }
        }
    }

    /**
     * @brief Return a slot before user callbacks or capture destructors run.
     * @param operation Operation slot that no longer belongs to the kernel.
     */
    void Release(Operation& operation) noexcept {
        operation.id_        = 0;
        operation.next_free_ = first_free_;
        first_free_          = static_cast<std::size_t>(&operation - operations_.data());
    }

    /**
     * @brief Request cancellation while keeping the original packet and callback outstanding.
     * @param operation Active slot belonging to a registered endpoint.
     * @return Whether the kernel found work to cancel, or the native error.
     */
    [[nodiscard]] Result<bool, std::error_code> RequestCancel(Operation& operation) noexcept {
        using Status            = Result<bool, std::error_code>;
        const auto registration = registrations_.find(operation.registration_);
        CHECK(registration != registrations_.end());
        if (CancelIoEx(registration->second, &operation.request_)) {
            return Status::Success(true);
        }
        const auto code = GetLastError();
        if (code == ERROR_NOT_FOUND) {
            return Status::Success(false);
        }
        return Status::Failure(WindowsError(code));
    }

    /**
     * @brief Take one packet and release any finished request, optionally invoking its callback.
     * @param timeout Native wait duration in milliseconds, or INFINITE.
     * @param deliver True to invoke a callback if the loop remains open.
     * @return Empty on work or timeout, otherwise the error of the port wait itself.
     */
    [[nodiscard]] std::error_code Poll(DWORD timeout, bool deliver) noexcept {
        DWORD       bytes   = 0;
        ULONG_PTR   key     = 0;
        OVERLAPPED* request = nullptr;
        const BOOL  success = GetQueuedCompletionStatus(port_, &bytes, &key, &request, timeout);
        const auto  code    = success ? ERROR_SUCCESS : GetLastError();
        if (!success && !request) {
            return code != WAIT_TIMEOUT ? WindowsError(code) : std::error_code{};
        }
        if (key == kWakeKey) {
            if (success && !request) {
                wake_pending_.store(false, std::memory_order_relaxed);
            }
            return {};
        }
        if (key != kIoKey) {
            if (success && deliver && !quit_.load()) {
                if (const auto job = jobs_.find(key); job != jobs_.end()) {
                    // For a job packet, the OVERLAPPED field is a value, including a null
                    // value for notifications such as ACTIVE_PROCESS_ZERO.
                    const WindowsJobNotification notification{
                        bytes, reinterpret_cast<std::uintptr_t>(request)};
                    Dispatch(job->second.second, notification);
                }
            }
            return {};
        }
        if (!request) {
            return {};
        }

        // Validate the returned pointer by address before accessing any slot. Untracked
        // packets cannot dispatch a registered callback or corrupt the free list.
        const auto base    = reinterpret_cast<std::uintptr_t>(&operations_.front().request_);
        const auto address = reinterpret_cast<std::uintptr_t>(request);
        if (address < base) {
            return {};
        }
        const auto offset = address - base;
        const auto index  = offset / sizeof(Operation);
        if (offset % sizeof(Operation) != 0 || index >= operations_.size()) {
            return {};
        }
        auto& operation = operations_[index];
        if (operation.id_ == 0) {
            return {};
        }

        auto callback = std::move(operation.callback_);
        Release(operation);
        --pending_;
        if (deliver && !quit_.load()) {
            Dispatch(
                std::move(callback),
                Completion{bytes, success ? std::error_code{} : WindowsError(code)});
        }
        return {};
    }

    /**
     * @brief Retire native requests before releasing the storage Windows might still access.
     */
    void Drain() noexcept {
        if (pending_ == 0) {
            return;
        }
        for (auto& operation : operations_) {
            if (operation.id_ != 0 && !RequestCancel(operation)) {
                Log(LogLevel::FAILURE, "WindowsIoRunLoop could not request native cancellation");
            }
        }
        while (pending_ != 0) {
            CHECK(!Poll(INFINITE, false));
        }
    }

    /**
     * @brief Run a capped batch before consuming another completion packet.
     */
    void DispatchTasks() noexcept {
        for (std::size_t count = 0; count < kTaskBatch && !quit_.load(); ++count) {
            auto task = queue_.TryTake();
            if (!task) {
                break;
            }
            Dispatch(std::move(task));
        }
    }

    // The task queue is shared. Owner-thread APIs and completion dispatch own the table fields.

    /**
     * @brief Queue of tasks and deadlines dispatched between completion packets.
     */
    TaskQueue queue_;

    /**
     * @brief Physical thread token for operations confined to the I/O loop owner.
     */
    const std::uint64_t owner_ = Detail::CurrentThreadToken();

    /**
     * @brief Maximum number of native registrations accepted by the loop.
     */
    const std::size_t handle_capacity_;

    /**
     * @brief Fixed-address slots that retain overlapped requests until completion.
     */
    std::vector<Operation> operations_;

    /**
     * @brief Borrowed native handles indexed by their active registration identifiers.
     */
    std::map<RegistrationId, NativeHandle> registrations_;

    /**
     * @brief Associations between completion keys and Windows job event callbacks.
     */
    JobRegistrations jobs_;

    /**
     * @brief Index of the next available operation slot.
     */
    std::size_t first_free_ = 0;

    /**
     * @brief Number of operation slots whose completions are still pending.
     */
    std::size_t pending_ = 0;

    /**
     * @brief Most recently issued native handle registration identifier.
     */
    RegistrationId last_registration_ = 0;

    /**
     * @brief Most recently issued job completion key.
     */
    JobRegistrationId last_job_key_ = kIoKey;

    /**
     * @brief Most recently issued generation for an overlapped operation slot.
     */
    OperationId last_generation_ = 0;

    /**
     * @brief Whether the owner is currently dispatching completion packets.
     */
    bool running_ = false;

    /**
     * @brief Guards against reentrant submission while a native request is being started.
     */
    bool submitting_ = false;

    /**
     * @brief Shutdown request visible to callers outside the owning I/O thread.
     */
    std::atomic<bool> quit_{false};

private:

    friend class WindowsIoRunLoop;

    /**
     * @brief Invoke application code outside scheduling locks and keep the pump available.
     * @tparam Callback OnceCallback or RepeatingCallback type.
     * @tparam Args Types passed to the callback.
     * @param callback Callback to invoke.
     * @param args Arguments forwarded to the callback.
     */
    template <class Callback, class... Args>
    static void Dispatch(Callback&& callback, Args&&... args) noexcept {
        try {
            std::move(callback).Run(std::forward<Args>(args)...);
        } catch (const std::exception& error) {
            Log(LogLevel::FAILURE, error.what());
        } catch (...) {
            Log(LogLevel::FAILURE, "Unhandled exception in WindowsIoRunLoop callback");
        }
    }

    /**
     * @brief Post a wake or arm a retry while the port remains available.
     */
    void PostWake() noexcept {
        const std::lock_guard lock(wake_mutex_);
        if (!stopping_wake_ && !PostQueuedCompletionStatus(port_, 0, kWakeKey, nullptr)) {
            // A failed native post must not strand work in an indefinitely sleeping loop.
            // Relative FILETIME values are negative 100 ns ticks.
            constexpr auto kRetry = static_cast<std::uint64_t>(-100000LL);
            FILETIME       delay{static_cast<DWORD>(kRetry), static_cast<DWORD>(kRetry >> 32)};
            SetThreadpoolTimer(retry_timer_, &delay, 0, 0);
        }
    }

    /**
     * @brief Reattempt a wake that already owns the coalescing slot.
     * @param context Owning adapter state retained until the native timer is joined.
     */
    static void CALLBACK OnRetry(PTP_CALLBACK_INSTANCE, void* context, PTP_TIMER) noexcept {
        static_cast<Impl*>(context)->PostWake();
    }

    /**
     * @brief Owned completion port kept open until all concurrent native retries are joined.
     */
    HANDLE port_ = nullptr;

    /**
     * @brief Owned thread pool timer that retries failed completion-port wake posts.
     */
    PTP_TIMER retry_timer_ = nullptr;

    /**
     * @brief Whether a wake packet is already posted or waiting for retry.
     */
    std::atomic<bool> wake_pending_{false};

    /**
     * @brief Serializes wake posting, retry, and native shutdown.
     */
    std::mutex wake_mutex_;

    /**
     * @brief Prevents the retry callback from posting once wake resources begin teardown.
     */
    bool stopping_wake_ = false;
};

/**
 * @brief Construct an owner-thread I/O loop with bounded task and request storage.
 * @param taskCapacity Maximum pending tasks.
 * @param handleCapacity Maximum live handle registrations.
 * @param operationCapacity Maximum native requests awaiting a completion.
 */
WindowsIoRunLoop::WindowsIoRunLoop(
    std::size_t taskCapacity,
    std::size_t handleCapacity,
    std::size_t operationCapacity)
    : impl_(std::make_unique<Impl>(taskCapacity, handleCapacity, operationCapacity)) {
    impl_->queue_.SetNativeWake(
        impl_.get(), [](void* source) noexcept { static_cast<Impl*>(source)->Wake(); });
}

/**
 * @brief Stop the owner queue and finish outstanding native requests before discarding storage.
 */
WindowsIoRunLoop::~WindowsIoRunLoop() {
    CHECK(IsOnOwningThread() && !impl_->running_ && !impl_->submitting_);
    // Capture destructors can call public methods while canceled packets are removed.
    impl_->running_ = true;
    Quit();
    impl_->CloseJobs();
    impl_->Drain();
    impl_->queue_.SetNativeWake(nullptr, nullptr);
}

/**
 * @brief Borrow a sequence that wakes the completion port through its queue binding.
 * @return Posting destination that can outlive the native loop.
 */
SequencedTaskRunner WindowsIoRunLoop::GetTaskRunner() const noexcept {
    return SequencedTaskRunner(impl_->queue_.state_, impl_->owner_);
}

/**
 * @brief Reserve registry storage before making a permanent native handle association.
 * @param handle Borrowed endpoint opened for overlapped requests.
 * @return Registration identity or local or native error.
 */
Result<WindowsIoRunLoop::RegistrationId, std::error_code> WindowsIoRunLoop::RegisterHandle(
    NativeHandle handle) {
    using Status = Result<RegistrationId, std::error_code>;
    CHECK(IsOnOwningThread());
    if (impl_->quit_.load()) {
        return Status::Failure(std::make_error_code(std::errc::operation_canceled));
    }
    if (impl_->submitting_) {
        return Status::Failure(std::make_error_code(std::errc::operation_in_progress));
    }
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        return Status::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    auto& registrations = impl_->registrations_;
    if (std::ranges::any_of(
            registrations, [handle](const auto& entry) { return entry.second == handle; })) {
        return Status::Failure(std::make_error_code(std::errc::file_exists));
    }
    if (!impl_->CanRegister()) {
        return Status::Failure(std::make_error_code(std::errc::no_buffer_space));
    }
    if (impl_->last_registration_ == std::numeric_limits<RegistrationId>::max()) {
        return Status::Failure(std::make_error_code(std::errc::value_too_large));
    }

    const auto id    = impl_->last_registration_ + 1;
    const auto entry = registrations.emplace(id, handle).first;
    if (!CreateIoCompletionPort(handle, impl_->port_, kIoKey, 0)) {
        const auto error = WindowsError(GetLastError());
        registrations.erase(entry);
        return Status::Failure(error);
    }
    impl_->last_registration_ = id;
    return Status::Success(id);
}

/**
 * @brief Remove an endpoint once its requests have drained.
 * @param registration Local identity of the borrowed endpoint.
 * @return Success or the error indicating the endpoint cannot be removed.
 */
Result<void, std::error_code> WindowsIoRunLoop::UnregisterHandle(RegistrationId registration) {
    using Status = Result<void, std::error_code>;
    CHECK(IsOnOwningThread());
    if (impl_->submitting_) {
        return Status::Failure(std::make_error_code(std::errc::operation_in_progress));
    }
    const auto entry = impl_->registrations_.find(registration);
    if (entry == impl_->registrations_.end()) {
        return Status::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (std::ranges::any_of(impl_->operations_, [registration](const Operation& operation) {
            return operation.id_ != 0 && operation.registration_ == registration;
        })) {
        return Status::Failure(std::make_error_code(std::errc::device_or_resource_busy));
    }
    impl_->registrations_.erase(entry);
    return Status::Success();
}

/**
 * @brief Retain a job handle and associate a unique native key with its callback.
 * @param job Native job handle with permission to change the association.
 * @param callback Handler transferred only if the native association succeeds.
 * @return Job registration identity or the rejection error.
 */
Result<WindowsIoRunLoop::JobRegistrationId, std::error_code> WindowsIoRunLoop::RegisterJobObject(
    NativeHandle  job,
    JobCallback&& callback) {
    using Status = Result<JobRegistrationId, std::error_code>;
    CHECK(IsOnOwningThread());
    if (impl_->quit_.load()) {
        return Status::Failure(std::make_error_code(std::errc::operation_canceled));
    }
    if (!job || job == INVALID_HANDLE_VALUE || !callback) {
        return Status::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (!impl_->CanRegister()) {
        return Status::Failure(std::make_error_code(std::errc::no_buffer_space));
    }
    if (impl_->last_job_key_ == std::numeric_limits<JobRegistrationId>::max()) {
        return Status::Failure(std::make_error_code(std::errc::value_too_large));
    }

    // Reserve storage before exposing a key to the kernel. Existing processes can generate
    // notifications as soon as the association is made.
    const auto key   = impl_->last_job_key_ + 1;
    const auto entry = impl_->jobs_.try_emplace(key).first;
    ScopeExit  erase([&]() noexcept { impl_->jobs_.erase(entry); });
    const auto current   = GetCurrentProcess();
    HANDLE     duplicate = nullptr;
    if (!DuplicateHandle(current, job, current, &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        return Status::Failure(WindowsError(GetLastError()));
    }
    ScopeExit                           close([duplicate]() noexcept { CloseHandle(duplicate); });
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT association{reinterpret_cast<void*>(key), impl_->port_};
    impl_->last_job_key_ = key;
    if (!SetInformationJobObject(
            duplicate,
            JobObjectAssociateCompletionPortInformation,
            &association,
            sizeof(association))) {
        return Status::Failure(JobAssociationError(GetLastError()));
    }
    entry->second = {duplicate, std::move(callback)};
    close.Release();
    erase.Release();
    return Status::Success(key);
}

/**
 * @brief Revoke job dispatch and detach the native port on the owning thread.
 * @param registration Local job registration identity.
 * @return Success or an error describing an invalid registration or failed detachment.
 */
Result<void, std::error_code> WindowsIoRunLoop::UnregisterJobObject(
    JobRegistrationId registration) {
    using Status = Result<void, std::error_code>;
    CHECK(IsOnOwningThread());
    const auto entry = impl_->jobs_.find(registration);
    if (entry == impl_->jobs_.end()) {
        return Status::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (const auto error = impl_->RemoveJob(entry)) {
        return Status::Failure(error);
    }
    return Status::Success();
}

/**
 * @brief Commit a native submission without moving the callback on immediate rejection.
 * @param registration Identity referring to a handle in this loop.
 * @param source Borrowed callable erased by Submit.
 * @param start Type-erased nothrow native submission function.
 * @param callback Completion to transfer only when a packet is expected.
 * @return Unique operation identity or the error explaining rejection.
 */
Result<WindowsIoRunLoop::OperationId, std::error_code> WindowsIoRunLoop::SubmitImpl(
    RegistrationId       registration,
    const void*          source,
    StartThunk           start,
    CompletionCallback&& callback) {
    using Status = Result<OperationId, std::error_code>;
    CHECK(IsOnOwningThread());
    if (impl_->quit_.load()) {
        return Status::Failure(std::make_error_code(std::errc::operation_canceled));
    }
    if (impl_->submitting_) {
        return Status::Failure(std::make_error_code(std::errc::operation_in_progress));
    }
    const auto handle = impl_->registrations_.find(registration);
    if (!callback || handle == impl_->registrations_.end()) {
        return Status::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto slots = impl_->operations_.size();
    const auto index = impl_->first_free_;
    if (index == slots) {
        return Status::Failure(std::make_error_code(std::errc::no_buffer_space));
    }
    // Encode the slot in the remainder and a nonreused generation in the quotient.
    if (impl_->last_generation_ >= (std::numeric_limits<OperationId>::max() - slots) / slots) {
        return Status::Failure(std::make_error_code(std::errc::value_too_large));
    }

    auto& operation    = impl_->operations_[index];
    operation.request_ = {};
    impl_->submitting_ = true;
    const auto error   = start(source, handle->second, operation.request_);
    impl_->submitting_ = false;
    if (error) {
        return Status::Failure(error);
    }

    impl_->first_free_      = operation.next_free_;
    operation.id_           = ++impl_->last_generation_ * slots + index + 1;
    operation.registration_ = registration;
    operation.callback_     = std::move(callback);
    ++impl_->pending_;
    return Status::Success(operation.id_);
}

/**
 * @brief Ask Windows to cancel the operation identified by an exact, current slot generation.
 * @param operation Operation identity returned by Submit.
 * @return Cancellation request status, without consuming the completion.
 */
Result<bool, std::error_code> WindowsIoRunLoop::Cancel(OperationId operation) {
    using Status = Result<bool, std::error_code>;
    CHECK(IsOnOwningThread());
    if (impl_->submitting_) {
        return Status::Failure(std::make_error_code(std::errc::operation_in_progress));
    }
    if (operation == 0) {
        return Status::Success(false);
    }
    auto& slot = impl_->operations_[(operation - 1) % impl_->operations_.size()];
    return slot.id_ == operation ? impl_->RequestCancel(slot) : Status::Success(false);
}

/**
 * @brief Interleave bounded task batches with native packet dispatch and drain on Quit.
 * @throws std::system_error If waiting for a packet fails.
 */
void WindowsIoRunLoop::Run() {
    CHECK(IsOnOwningThread() && !impl_->running_ && !impl_->submitting_);
    impl_->running_ = true;
    const ScopeExit reset([this]() noexcept { impl_->running_ = false; });

    while (!impl_->quit_.load()) {
        impl_->DispatchTasks();
        if (!impl_->quit_.load()) {
            if (const auto error = impl_->Poll(WaitTimeout(impl_->queue_), true)) {
                throw std::system_error(error, "GetQueuedCompletionStatus");
            }
        }
    }
    impl_->CloseJobs();
    impl_->Drain();
}

/**
 * @brief Close the task destination and let the owner drain its rejected I/O callbacks.
 */
void WindowsIoRunLoop::Quit() {
    impl_->quit_.store(true);
    impl_->queue_.CloseAndDiscard();
}

/**
 * @brief Compare the caller with the thread that constructed the completion port owner.
 * @return True on the owning thread.
 */
bool WindowsIoRunLoop::IsOnOwningThread() const noexcept {
    return impl_->owner_ == Detail::CurrentThreadToken();
}

}  // namespace XOS::Common
