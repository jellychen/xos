/**
 * @file posix-descriptor.h
 * @brief Owns a POSIX descriptor across early errors and allocation failures.
 */

#ifndef XOS_NET_PROXY_POSIX_DESCRIPTOR_H
#define XOS_NET_PROXY_POSIX_DESCRIPTOR_H

#include <utility>
#include <unistd.h>

namespace XOS::NetProxy::Detail {

/**
 * @brief Closes a POSIX descriptor at the end of its ownership.
 */
class PosixDescriptor final {
public:

    /**
     * @brief Own an open descriptor or the value -1.
     * @param descriptor Descriptor transferred to this owner.
     */
    explicit PosixDescriptor(int descriptor) noexcept : descriptor_(descriptor) {
    }

    /**
     * @brief Move the descriptor into a new owner.
     * @param other Previous owner.
     */
    PosixDescriptor(PosixDescriptor&& other) noexcept
        : descriptor_(std::exchange(other.descriptor_, -1)) {
    }

    /**
     * @brief Close a valid descriptor once.
     */
    ~PosixDescriptor() {
        if (descriptor_ >= 0) {
            static_cast<void>(close(descriptor_));
        }
    }

    /**
     * @brief Borrow the descriptor.
     * @return Native descriptor, or -1 when empty.
     */
    [[nodiscard]] int Get() const noexcept {
        return descriptor_;
    }

private:

    /**
     * @brief Native descriptor or -1 for an empty owner.
     */
    int descriptor_;
};

}  // namespace XOS::NetProxy::Detail

#endif  // XOS_NET_PROXY_POSIX_DESCRIPTOR_H
