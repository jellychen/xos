/**
 * @file android-dispatch.cc
 * @brief Wakes Android's main looper for clipboard work submitted by native threads.
 */

#include "android-dispatch.h"

#include <android/looper.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <cerrno>
#include <list>
#include <mutex>
#include <thread>

namespace XOS::Clipboard::Detail {
namespace {

/**
 * @brief Owns one notification descriptor and the pending tasks on the main looper.
 */
class MainLooper final {
public:

    /**
     * @brief Remember the UI thread that installs the first Android clipboard provider.
     */
    MainLooper() : thread_(std::this_thread::get_id()) {
    }

    /**
     * @brief Register the channel after Android has prepared its main looper.
     * @details An early installation can retry on the next SetAndroidClipboard call.
     */
    void Prepare() {
        std::lock_guard lock(mutex_);
        if (looper_) {
            return;
        }
        auto* looper = ALooper_forThread();
        if (!looper) {
            return;
        }
        descriptor_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        if (descriptor_ < 0) {
            return;
        }
        if (ALooper_addFd(
                looper, descriptor_, ALOOPER_POLL_CALLBACK, ALOOPER_EVENT_INPUT, Wake, this) != 1) {
            close(descriptor_);
            descriptor_ = -1;
            return;
        }
        ALooper_acquire(looper);
        looper_ = looper;
    }

    /**
     * @brief Remove the looper registration and close the notification descriptor.
     */
    ~MainLooper() {
        if (looper_) {
            ALooper_removeFd(looper_, descriptor_);
            close(descriptor_);
            ALooper_release(looper_);
        }
    }

    /**
     * @brief Submit a task, coalescing wakeups from concurrent workers.
     * @param task Operation with owned arguments and completion.
     * @return Success or an error before executing the task.
     */
    std::error_code Dispatch(std::function<void()> task) {
        if (std::this_thread::get_id() == thread_) {
            task();
            return {};
        }
        std::lock_guard lock(mutex_);
        if (!looper_) {
            return std::make_error_code(std::errc::not_connected);
        }
        const bool wake = tasks_.empty();
        tasks_.push_back(std::move(task));
        if (wake) {
            int status;
            do {
                status = eventfd_write(descriptor_, 1);
            } while (status < 0 && errno == EINTR);
            if (status < 0 && errno != EAGAIN) {
                const std::error_code error(errno, std::generic_category());
                tasks_.pop_back();
                return error;
            }
        }
        return {};
    }

private:

    /**
     * @brief Drain a snapshot of queued tasks without holding the worker lock during callbacks.
     * @param descriptor Notification descriptor registered with ALooper.
     * @param events Poll flags from the looper.
     * @param opaque Borrowed dispatcher registered for the lifetime of the native channel.
     * @return One to retain the looper callback.
     */
    static int Wake(int descriptor, int events, void* opaque) {
        if ((events & ALOOPER_EVENT_INPUT) == 0) {
            return 1;
        }
        eventfd_t value;
        while (eventfd_read(descriptor, &value) < 0 && errno == EINTR) {
        }
        auto&                            self = *static_cast<MainLooper*>(opaque);
        std::list<std::function<void()>> ready;
        {
            std::lock_guard lock(self.mutex_);
            ready.splice(ready.end(), self.tasks_);
        }
        for (auto& task : ready) {
            task();
        }
        return 1;
    }

    /**
     * @brief Identity of the thread on which the service was installed.
     */
    const std::thread::id thread_;

    /**
     * @brief Native looper registration and its readable event descriptor.
     */
    ALooper* looper_     = nullptr;
    int      descriptor_ = -1;

    /**
     * @brief Pending tasks protected until the looper takes ownership of them.
     */
    std::mutex                       mutex_;
    std::list<std::function<void()>> tasks_;
};

/**
 * @brief Return the dispatcher initialized by the app's main thread at installation.
 * @return Process-owned Android clipboard dispatcher.
 */
MainLooper& Dispatcher() {
    static MainLooper dispatcher;
    return dispatcher;
}

}  // namespace

/**
 * @brief Initialize the dispatcher before publishing the host to worker threads.
 */
void PrepareAndroidDispatch() {
    Dispatcher().Prepare();
}

/**
 * @brief Execute or enqueue one clipboard operation on the installed UI looper.
 * @param task Operation with owned arguments.
 * @return Success or the native scheduling error.
 */
std::error_code DispatchAndroid(std::function<void()> task) {
    return Dispatcher().Dispatch(std::move(task));
}

}  // namespace XOS::Clipboard::Detail
