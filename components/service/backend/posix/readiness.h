/**
 * @file readiness.h
 * @brief Declares the native readiness queue used by the shared POSIX socket backend.
 */

#ifndef XOS_SERVICE_BACKEND_POSIX_READINESS_H
#define XOS_SERVICE_BACKEND_POSIX_READINESS_H

#include <cstdint>
#include <memory>
#include <system_error>

namespace XOS::Service::Detail {

/**
 * @brief Tracks interest in level-triggered socket readiness.
 */
class Readiness {
public:

    /**
     * @brief Release the native event queue.
     */
    virtual ~Readiness() = default;

    /**
     * @brief Update the complete interest mask for a socket.
     * @param id Socket generation used in returned events.
     * @param fd Native descriptor.
     * @param previous Prior mask, with bit 0 for read and bit 1 for write.
     * @param next New mask using the same bits.
     * @return Empty on success or a native error.
     */
    virtual std::error_code Update(std::uintptr_t id, int fd, unsigned previous, unsigned next) = 0;

    /**
     * @brief Return one ready socket and its readiness mask.
     * @param timeoutMs Nonnegative wait in milliseconds.
     * @param id Receives the ready generation, or zero when no event is available.
     * @param mask Receives read and write readiness, including terminal conditions.
     * @return Empty on success or a native wait error.
     */
    virtual std::error_code Wait(int timeoutMs, std::uintptr_t& id, unsigned& mask) = 0;
};

/**
 * @brief Construct the native epoll or kqueue readiness queue.
 * @return Owned readiness queue.
 * @throws std::system_error If opening the native queue fails.
 */
[[nodiscard]] std::unique_ptr<Readiness> CreateNativeReadiness();

/**
 * @brief Construct the portable POSIX readiness queue.
 * @return Owned poll queue.
 */
[[nodiscard]] std::unique_ptr<Readiness> CreatePollReadiness();

}  // namespace XOS::Service::Detail

#endif  // XOS_SERVICE_BACKEND_POSIX_READINESS_H
