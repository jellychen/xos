/**
 * @file asm.cc
 * @brief Transfers mapping ownership and exposes native entry addresses.
 */

#include "asm.h"

#include <utility>

namespace XOS::ASM {

/**
 * @brief Takes the allocation and clears the source entry.
 * @param other Source owner.
 */
Code::Code(Code&& other) noexcept
    : base_(std::exchange(other.base_, nullptr)),
      size_(std::exchange(other.size_, 0)),
      status_(std::exchange(other.status_, Status::EMPTY)) {
}

/**
 * @brief Retires the previous mapping after transferring ownership.
 * @param other Source owner.
 * @return Updated owner.
 */
Code& Code::operator=(Code&& other) noexcept {
    if (this != &other) {
        /*
         * The temporary releases the displaced pages at scope exit.
         */
        Code incoming(std::move(other));
        std::swap(base_, incoming.base_);
        std::swap(size_, incoming.size_);
        std::swap(status_, incoming.status_);
    }
    return *this;
}

/**
 * @brief Keeps callable addresses separate from allocation bases for Thumb.
 * @return Tagged entry on Thumb, direct entry otherwise, or null on failure.
 */
void* Code::GetAddress() const noexcept {
    if (status_ != Status::READY) {
        return nullptr;
    }
#if defined(__thumb__) || defined(_M_ARM)
    return static_cast<char*>(base_) + 1;
#else
    return base_;
#endif
}

}
