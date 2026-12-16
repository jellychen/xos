/**
 * @file worker.cc
 * @brief Windows worker startup and shutdown for deferred commits.
 */

#include "../worker.h"

#include <cerrno>
#include <process.h>
#include <windows.h>

namespace XOS::Strata::Platform {

/**
 * @brief Start a worker. Creation and join are serialized by the volume owner.
 * @param action Entry point, valid through Join.
 * @param context Borrowed state which outlives the worker.
 * @return Zero on success, otherwise a positive errno.
 */
int Worker::Start(void (*action)(void*), void* context) noexcept {
    if (action_) {
        return EBUSY;
    }
    action_  = action;
    context_ = context;
    thread_  = reinterpret_cast<void*>(_beginthreadex(nullptr, 0, &Entry, this, 0, nullptr));
    if (!thread_) {
        action_ = nullptr;
        return errno ? errno : EAGAIN;
    }
    return 0;
}

/**
 * @brief Adapt the CRT thread convention to a borrowed volume callback.
 * @param arg Active Worker instance.
 * @return Zero after orderly shutdown.
 */
unsigned __stdcall Worker::Entry(void* arg) noexcept {
    auto& worker = *static_cast<Worker*>(arg);
    worker.action_(worker.context_);
    return 0;
}

/**
 * @brief Wait for a previously started worker. Safe before the first start.
 */
void Worker::Join() noexcept {
    if (action_) {
        WaitForSingleObject(thread_, INFINITE);
        CloseHandle(thread_);
        thread_ = nullptr;
        action_ = nullptr;
    }
}

}
