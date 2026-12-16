/**
 * @file lease.h
 * @brief Exclusive lifetime protection for services borrowing an attached volume.
 */

#ifndef STRATA_FS_LEASE_H
#define STRATA_FS_LEASE_H

namespace XOS::Strata {

class Volume;

namespace Detail {

class Engine;

/**
 * @brief Keep shutdown from racing a sequence of operations without holding the I/O mutex.
 * @details The caller must keep the owning volume alive. Only one lease can be active.
 */
class Lease {
public:

    /**
     * @brief Start without a borrowed volume.
     */
    Lease() = default;

    /**
     * @brief Keep release responsibility unique.
     * @param other Source lease.
     */
    Lease(const Lease& other) = delete;

    /**
     * @brief Prevent overwriting an active lease.
     * @param other Source lease.
     * @return Assignment is disabled.
     */
    Lease& operator=(const Lease& other) = delete;

    /**
     * @brief Release any acquired lease when the borrowed operation ends.
     */
    ~Lease();

    /**
     * @brief Acquire a lease while admission is still open.
     * @param volume Volume borrowed until destruction.
     * @return Zero on success, minus one with errno set on failure.
     */
    [[nodiscard]] int Acquire(Volume& volume);

private:

    /**
     * @brief Borrowed engine, set only after successful acquisition.
     */
    Engine* engine_ = nullptr;
};

}
}

#endif
