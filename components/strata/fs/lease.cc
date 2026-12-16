/**
 * @file lease.cc
 * @brief Coordinate exclusive users with the existing terminal shutdown transition.
 */

#include "lease.h"

#include "engine.h"

#include <cerrno>
#include <mutex>

namespace XOS::Strata::Detail {

/**
 * @brief Acquire a lease while admission is still open.
 * @param volume Volume borrowed until destruction.
 * @return Zero on success, minus one with errno set on failure.
 */
int Lease::Acquire(Volume& volume) {
    auto* engine = volume.engine_;
    if (!engine) {
        errno = ENOMEM;
        return -1;
    }

    /*
     * This is the same mutex used to seal admission in RequestShutdown.
     * Taking a lease must never drain dirty data or materialize a checkout.
     */
    std::lock_guard lock(engine->mutex_);
    if (volume.GetExitState() != ExitState::RUNNING || !engine->db_.IsOpen()) {
        errno = EBADF;
        return -1;
    }
    if (engine_ || engine->leased_ || engine->batch_ || engine->editing_) {
        errno = EBUSY;
        return -1;
    }
    engine->leased_ = true;
    engine_         = engine;
    return 0;
}

/**
 * @brief Release any acquired lease when the borrowed operation ends.
 */
Lease::~Lease() {
    if (engine_) {
        std::lock_guard lock(engine_->mutex_);
        engine_->leased_ = false;
    }
}

}
