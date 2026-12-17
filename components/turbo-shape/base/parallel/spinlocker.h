/**
 * @file spinlocker.h
 * @brief Provides exclusive access for short critical sections.
 */

#ifndef TS_BASE_PARALLEL_SPINLOCKER_H
#define TS_BASE_PARALLEL_SPINLOCKER_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Provides exclusive access for short critical sections.
 */
class Spinlocker final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the spinlocker with its default state.
     */
    Spinlocker() = default;

    /**
     * @brief Acquires exclusive access to the protected resource.
     */
    void Lock();

    /**
     * @brief Releases exclusive access to the protected resource.
     */
    void Unlock();

private:

    /**
     * @brief Locked.
     */
    std::atomic_flag locked_ = ATOMIC_FLAG_INIT;
};

}

#endif
