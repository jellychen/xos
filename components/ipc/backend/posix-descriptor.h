/**
 * @file posix-descriptor.h
 * @brief Owns a POSIX descriptor used by the local IPC backend.
 */

#ifndef XOS_IPC_BACKEND_POSIX_DESCRIPTOR_H
#define XOS_IPC_BACKEND_POSIX_DESCRIPTOR_H

#include <utility>
#include <unistd.h>

namespace XOS::Ipc::Detail {

/**
 * @brief Move-only owner of a socket or lock descriptor.
 */
class Descriptor final {
public:

    /**
     * @brief Takes ownership of a native descriptor.
     * @param descriptor Descriptor to close, or -1 for an empty owner.
     */
    explicit Descriptor(int descriptor = -1) noexcept : descriptor_(descriptor) {
    }

    /**
     * @brief Moves ownership of the descriptor.
     * @param other Source, left empty.
     */
    Descriptor(Descriptor&& other) noexcept : descriptor_(std::exchange(other.descriptor_, -1)) {
    }

    /**
     * @brief Closes the current descriptor and transfers another.
     * @param other Source, left empty when distinct.
     * @return This descriptor.
     */
    Descriptor& operator=(Descriptor&& other) noexcept {
        if (this != &other) {
            Reset();
            descriptor_ = std::exchange(other.descriptor_, -1);
        }
        return *this;
    }

    /**
     * @brief Closes the owned descriptor.
     */
    ~Descriptor() {
        Reset();
    }

    /**
     * @brief Borrows the native descriptor.
     * @return Native descriptor, or -1 if empty.
     */
    [[nodiscard]] int Get() const noexcept {
        return descriptor_;
    }

    /**
     * @brief Closes the native descriptor and leaves this owner empty.
     */
    void Reset() noexcept {
        if (descriptor_ >= 0) {
            // Retrying close after EINTR can close a different descriptor after reuse.
            close(std::exchange(descriptor_, -1));
        }
    }

private:

    /**
     * @brief Owned native descriptor, or -1.
     */
    int descriptor_;
};

}  // namespace XOS::Ipc::Detail

#endif  // XOS_IPC_BACKEND_POSIX_DESCRIPTOR_H
