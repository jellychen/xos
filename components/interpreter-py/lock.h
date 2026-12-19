/**
 * @file lock.h
 * @brief Groups synchronous operations under one Python thread attachment.
 */

#ifndef COMPONENTS_INTERPRETER_PY_LOCK_H
#define COMPONENTS_INTERPRETER_PY_LOCK_H

namespace XOS::Python {

/**
 * @brief Acquire the main interpreter's lock on this thread until scope exit.
 * @details Public operations acquire it automatically. Keep a Lock across tight loops to
 *          amortize thread attachment. Release it before waiting for another Python caller.
 */
class Lock final {
public:

    /**
     * @brief Initialize the process runtime if necessary and attach the calling thread.
     * @throws std::runtime_error If runtime initialization fails.
     */
    Lock();

    /**
     * @brief Restore the thread state observed by the matching constructor.
     */
    ~Lock();

    /**
     * @brief Prevent transferring the obligation to detach a thread.
     * @param other Existing scope.
     */
    Lock(const Lock& other) = delete;

    /**
     * @brief Prevent replacing an active scope.
     * @param other Existing scope.
     * @return Unavailable assignment result.
     */
    Lock& operator=(const Lock& other) = delete;

private:

    /**
     * @brief Previous thread state for the outermost scope, or a negative value when nested.
     */
    int state_ = -1;
};

}

#endif
