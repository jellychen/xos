/**
 * @file platform.cc
 * @brief Publishes caller-provided native functions through the selected OS backend.
 */

#include "platform.h"

#include "platform/select.h"

namespace XOS::ASM {

/**
 * @brief Publishes one independent allocation with no writable alias.
 * @param bytes Complete trusted native function borrowed during construction.
 */
Code::Code(std::span<const std::uint8_t> bytes) noexcept {
    if (bytes.empty()) {
        status_ = Status::INVALID_ARGUMENT;
        return;
    }
    size_   = bytes.size();
    status_ = Detail::MapCode(base_, bytes);
    if (base_ && status_ != Status::READY) {
        Detail::ReleaseCode(base_, size_);
        base_ = nullptr;
    }
}

/**
 * @brief Releases the mapping when ownership ends.
 */
Code::~Code() {
    if (base_) {
        Detail::ReleaseCode(base_, size_);
    }
}

namespace Platform {

/**
 * @brief Transfers a copy of the instruction bytes into an owning mapping.
 * @param bytes Complete native function borrowed for this call.
 * @return Page owner carrying the publication status.
 */
Code Allocate(std::span<const std::uint8_t> bytes) noexcept {
    return Code(bytes);
}

}

}
