/**
 * @file registry-service.cc
 * @brief Coordinates shared service creation across registries.
 */

#include "registry.h"

#include "class-entry.h"

namespace XOS::Xcom {

#if !XCOM_SINGLE_THREADED

namespace Detail {

/**
 * @brief One active constructor thread in the service dependency graph.
 */
struct ServiceThread {
    /**
     * @brief Entry this thread is waiting on, or null while its constructor is running.
     */
    const ClassEntry* waiting_for_ = nullptr;
};

}  // namespace Detail

namespace {

/**
 * @brief Protects cold service initialization and the wait graph across registry instances.
 */
std::mutex& ServiceMutex() {
    // Older MSVC runtimes cannot constant-initialize std::mutex.
    static std::mutex mutex;
    return mutex;
}

/**
 * @brief Graph node for the current thread, valid while the thread constructs or waits.
 */
thread_local Detail::ServiceThread serviceThread{nullptr};

/**
 * @brief Keeps a wait edge in the graph until the waiter resumes with the lock again held.
 */
class ServiceWait final {
public:

    /**
     * @brief Add an edge from the current thread to an entry it needs.
     * @param entry Entry retained by the waiting call.
     */
    explicit ServiceWait(const Detail::ClassEntry& entry) noexcept {
        serviceThread.waiting_for_ = &entry;
    }

    /**
     * @brief Clear the edge after wakeup or while unwinding a failed wait.
     */
    ~ServiceWait() {
        serviceThread.waiting_for_ = nullptr;
    }
};

/**
 * @brief Check whether the requested constructor depends on the requesting thread.
 * @param entry Requested service under the service mutex.
 * @return True if waiting for the service would close a cycle.
 */
[[nodiscard]] bool HasCycle(const Detail::ClassEntry& entry) noexcept {
    // An active builder has a live thread node until it clears the link under this lock.
    for (auto* builder = entry.builder_; builder;) {
        if (builder == &serviceThread) {
            return true;
        }
        const auto* dependency = builder->waiting_for_;
        builder                = dependency ? dependency->builder_ : nullptr;
    }
    return false;
}

}  // namespace

#endif

/**
 * @brief Resolve or construct the canonical service for the acquired registration.
 * @param entry Registration retained until consumption of the returned service.
 * @param service Receives a pointer to the canonical interface owner.
 * @return XCOM_OK or a construction or dependency cycle error.
 */
XComStatus Registry::ResolveService(Detail::ClassEntry& entry, const XComPtr<>*& service) {
    // Published services stay immutable and bypass the construction lock.
    if (entry.service_ready_.load(std::memory_order_acquire)) {
        service = &entry.service_;
        return XCOM_OK;
    }

#if XCOM_SINGLE_THREADED
    if (entry.building_) {
        return XCOM_SERVICE_CYCLE;
    }
#else
    std::unique_lock lock(ServiceMutex());
    while (entry.builder_) {
        if (HasCycle(entry)) {
            return XCOM_SERVICE_CYCLE;
        }
        const ServiceWait waiting(entry);
        entry.changed_.wait(lock);
    }
#endif

    if (entry.service_) {
        service = &entry.service_;
        return XCOM_OK;
    }
#if XCOM_SINGLE_THREADED
    entry.building_ = true;
#else
    entry.builder_ = &serviceThread;
    lock.unlock();
#endif

    // Component code can request other services in any registry.
    XComInterface value{};
    const auto    status = Detail::ValidateInterface(entry.create_(&Supports::id_, &value), value);

#if !XCOM_SINGLE_THREADED
    lock.lock();
#endif
    if (status == XCOM_OK) {
        entry.service_ = XComPtr<>(value, entry.image_);
        entry.service_ready_.store(true, std::memory_order_release);
        service = &entry.service_;
    }
#if XCOM_SINGLE_THREADED
    entry.building_ = false;
#else
    entry.builder_ = nullptr;
    lock.unlock();
    entry.changed_.notify_all();
#endif
    return status;
}

}  // namespace XOS::Xcom
