/**
 * @file kqueue.cc
 * @brief Collects socket readiness on Apple and BSD systems with kqueue.
 */

#include "../posix/readiness.h"

#if __has_include(<sys/event.h>)
#include <array>
#include <cerrno>
#include <type_traits>

#include <fcntl.h>
#include <sys/types.h>
#include <sys/event.h>
#include <unistd.h>

namespace XOS::Service::Detail {
namespace {

/**
 * @brief Convert between pointer or integer kqueue user data and a socket ID.
 * @tparam To Destination representation.
 * @tparam From Source representation.
 * @param value Source user data.
 * @return Converted socket ID or user data.
 */
template <class To, class From>
To ConvertUserData(From value) noexcept {
    if constexpr (std::is_pointer_v<To> || std::is_pointer_v<From>) {
        return reinterpret_cast<To>(value);
    } else {
        return static_cast<To>(value);
    }
}

/**
 * @brief Owns the level-triggered kqueue socket filters.
 */
class Kqueue final : public Readiness {
public:

    /**
     * @brief Create a close-on-exec kqueue descriptor.
     * @throws std::system_error If the queue cannot be configured.
     */
    Kqueue() : queue_(kqueue()) {
        if (queue_ < 0 || fcntl(queue_, F_SETFD, FD_CLOEXEC) < 0) {
            const int error = errno;
            if (queue_ >= 0) {
                close(queue_);
            }
            throw std::system_error(error, std::generic_category(), "kqueue");
        }
    }

    /**
     * @brief Release the queue descriptor.
     */
    ~Kqueue() override {
        close(queue_);
    }

    /**
     * @brief Change the read or write filter for a socket.
     * @param id Socket generation.
     * @param fd Native socket descriptor.
     * @param previous Previously installed interest.
     * @param next Requested interest, differing by one direction.
     * @return Empty on success or the native error.
     */
    std::error_code Update(std::uintptr_t id, int fd, unsigned previous, unsigned next) override {
        const auto    direction = previous ^ next;
        struct kevent entry{};
        EV_SET(
            &entry,
            static_cast<std::uintptr_t>(fd),
            direction == 1 ? EVFILT_READ : EVFILT_WRITE,
            (next & direction) ? EV_ADD : EV_DELETE,
            0,
            0,
            ConvertUserData<decltype(entry.udata)>(id));
        int result;
        do {
            result = kevent(queue_, &entry, 1, nullptr, 0, nullptr);
        } while (result < 0 && errno == EINTR);
        return result < 0 ? std::error_code(errno, std::generic_category()) : std::error_code{};
    }

    /**
     * @brief Retrieve the first ready socket filter.
     * @param timeoutMs Maximum wait in milliseconds.
     * @param id Ready socket generation.
     * @param mask Direction of the ready filter.
     * @return Empty on success or interruption, or the native error.
     */
    std::error_code Wait(int timeoutMs, std::uintptr_t& id, unsigned& mask) override {
        if (next_ == count_) {
            const timespec timeout{timeoutMs / 1000, (timeoutMs % 1000) * 1000000L};
            const int      count = kevent(
                queue_, nullptr, 0, ready_.data(), static_cast<int>(ready_.size()), &timeout);
            if (count < 0 && errno != EINTR) {
                return {errno, std::generic_category()};
            }
            next_  = 0;
            count_ = count > 0 ? static_cast<std::size_t>(count) : 0;
        }
        if (next_ != count_) {
            // Each event carries a generation so a cached event cannot target a reused socket.
            const auto& entry = ready_[next_++];
            id                = ConvertUserData<std::uintptr_t>(entry.udata);
            mask              = entry.filter == EVFILT_READ ? 1U : 2U;
        }
        return {};
    }

private:

    /**
     * @brief Owned kqueue descriptor.
     */
    int queue_;

    /**
     * @brief Readiness events retained from one kernel wait.
     */
    std::array<struct kevent, 64> ready_;

    /**
     * @brief First unconsumed event in the current batch.
     */
    std::size_t next_ = 0;

    /**
     * @brief Events placed in the current batch.
     */
    std::size_t count_ = 0;
};

}  // namespace

/**
 * @brief Open the Apple or BSD readiness backend.
 * @return Owned kqueue.
 */
std::unique_ptr<Readiness> CreateNativeReadiness() {
    return std::make_unique<Kqueue>();
}

}  // namespace XOS::Service::Detail
#else
/**
 * @brief Use poll when the BSD target SDK omits kqueue.
 * @return Owned POSIX readiness queue.
 */
std::unique_ptr<XOS::Service::Detail::Readiness> XOS::Service::Detail::CreateNativeReadiness() {
    return CreatePollReadiness();
}
#endif
