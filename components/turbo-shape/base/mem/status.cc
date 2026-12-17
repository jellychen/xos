/**
 * @file status.cc
 * @brief Restores the enclosing change observer even when an edit throws.
 */

#include "status.h"

namespace XOS::TS::Base::Storage {
namespace {
thread_local Status* activeStatus = nullptr;
}

/**
 * @brief Initializes the status with its default state.
 */
Status::Status() noexcept : previous_(activeStatus) {
    activeStatus = this;
}

/**
 * @brief Releases the resources held by this status.
 */
Status::~Status() {
    activeStatus = previous_;
}

/**
 * @brief Retrieves the current of the status.
 * @return Borrowed pointer to the current, valid while its owner retains the storage.
 */
Status* Status::Current() noexcept {
    return activeStatus;
}

}
