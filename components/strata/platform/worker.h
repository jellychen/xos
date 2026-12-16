/**
 * @file worker.h
 * @brief Joinable native worker with explicit startup errors and no virtual dispatch.
 */

#ifndef STRATA_PLATFORM_WORKER_H
#define STRATA_PLATFORM_WORKER_H

#ifndef _WIN32
#include <pthread.h>
#endif

namespace XOS::Strata::Platform {

/**
 * @brief Run a single callback until the volume signals shutdown.
 */
class Worker {
public:

    /**
     * @brief Start a worker. Creation and join are serialized by the volume owner.
     * @param action Entry point, valid through Join.
     * @param context Borrowed state which outlives the worker.
     * @return Zero on success, otherwise a positive errno.
     */
    int Start(void (*action)(void*), void* context) noexcept;

    /**
     * @brief Wait for a previously started worker. Safe before the first start.
     */
    void Join() noexcept;

private:

    /**
     * @brief Borrowed function and context published before native thread creation.
     */
    void (*action_)(void*) = nullptr;
    void* context_         = nullptr;

    /**
     * @brief Platform-owned thread token, valid until joined.
     */
#ifdef _WIN32
    void* thread_ = nullptr;

    /**
     * @brief Adapt the CRT thread convention to a borrowed volume callback.
     * @param arg Active Worker instance.
     * @return Zero after orderly shutdown.
     */
    static unsigned __stdcall Entry(void* arg) noexcept;
#else
    pthread_t thread_{};
#endif
};

}

#endif
