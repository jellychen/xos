/**
 * @file status.h
 * @brief Tracks page detachment across nested edit scopes on one thread.
 */

#ifndef TS_BASE_MEM_STATUS_H
#define TS_BASE_MEM_STATUS_H

namespace XOS::TS::Base::Storage {

/**
 * @brief Stack-bound observer of writes that separate a mesh from its snapshots.
 */
class Status final {
public:

    /**
     * @brief Initializes the status with its default state.
     */
    Status() noexcept;

    /**
     * @brief Releases the resources held by this status.
     */
    ~Status();

    /**
     * @brief Initializes the status with its default state.
     */
    Status(const Status&) = delete;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    Status& operator=(const Status&) = delete;

    /**
     * @brief Retrieves the current of the status.
     * @return Borrowed pointer to the current, valid while its owner retains the storage.
     */
    [[nodiscard]] static Status* Current() noexcept;

    /**
     * @brief Checks for data changed.
     * @return True if data changed is available.
     */
    [[nodiscard]] bool HasDataChanged() const noexcept {
        return changed_;
    }

    /**
     * @brief Restores the initial state.
     */
    void Reset() noexcept {
        changed_ = false;
    }

    /**
     * @brief Marks the data changed.
     */
    void MarkDataChanged() noexcept {
        for (auto* scope = this; scope; scope = scope->previous_) {
            scope->changed_ = true;
        }
    }

private:

    /**
     * @brief Enclosing edit scope restored on destruction.
     */
    Status* previous_;

    /**
     * @brief Flag controlling changed.
     */
    bool changed_ = false;
};

}

#endif
