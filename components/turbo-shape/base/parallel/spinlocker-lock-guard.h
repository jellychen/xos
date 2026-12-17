/**
 * @file spinlocker-lock-guard.h
 * @brief Holds a spin lock for the lifetime of a stack object.
 */

#ifndef TS_BASE_PARALLEL_SPINLOCKER_LOCK_GUARD_H
#define TS_BASE_PARALLEL_SPINLOCKER_LOCK_GUARD_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "spinlocker.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Holds a spin lock for the lifetime of a stack object.
 */
class SpinlockerLockGuard final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the spinlocker lock guard from the supplied parameters.
     * @param locker Locker.
     */
    SpinlockerLockGuard(Spinlocker& locker) : locker_(locker) {
        locker_.Lock();
    }

    /**
     * @brief Releases the resources held by this spinlocker lock guard.
     */
    ~SpinlockerLockGuard() {
        locker_.Unlock();
    }

private:

    /**
     * @brief Locker.
     */
    Spinlocker& locker_;
};

}

#endif
