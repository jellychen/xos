/**
 * @file lanhello.cc
 * @brief Publication lifecycle, bounded discovery and peer deduplication.
 */

#include "lanhello.h"
#include "publication.h"
#include "scan-reactor.h"
#include "common/strings/utf8.h"
#include "common/uuid/uuid.h"

#include <stdexcept>
#include <utility>

#if defined(_AIX) || defined(__sun) || defined(__HAIKU__) || defined(__CYGWIN__) || \
    defined(__MSYS__)
#define XOS_LANHELLO_HAS_RANDOM_DEVICE
#include "common/functional/scope-exit.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace XOS::LanHello {
namespace {

#if defined(XOS_LANHELLO_HAS_RANDOM_DEVICE)
/**
 * @brief Obtain a publication identity from the OS random device on POSIX ports.
 * @return Random version 4 identity.
 * @throws std::system_error If the native random source is unavailable or fails to read.
 */
Common::UUID ReadInstanceIdentity() {
#ifdef O_CLOEXEC
    constexpr int kFlags = O_RDONLY | O_NONBLOCK | O_CLOEXEC;
#else
    constexpr int kFlags = O_RDONLY | O_NONBLOCK;
#endif
    int descriptor;
    do {
        descriptor = open("/dev/urandom", kFlags);
    } while (descriptor < 0 && errno == EINTR);
    if (descriptor < 0) {
        auto error = std::error_code(errno, std::generic_category());
        if (error == std::errc::no_such_file_or_directory || error == std::errc::no_such_device) {
            error = std::make_error_code(std::errc::operation_not_supported);
        }
        throw std::system_error(error, "LanHello: open system random device");
    }
    const Common::ScopeExit cleanup([descriptor]() noexcept { close(descriptor); });
#ifndef O_CLOEXEC
    if (fcntl(descriptor, F_SETFD, FD_CLOEXEC) < 0) {
        throw std::system_error(
            errno, std::generic_category(), "LanHello: configure random device");
    }
#endif
    struct stat status{};
    if (fstat(descriptor, &status) != 0) {
        throw std::system_error(errno, std::generic_category(), "LanHello: verify random device");
    }
    if (!S_ISCHR(status.st_mode)) {
        throw std::system_error(
            std::make_error_code(std::errc::operation_not_supported),
            "LanHello: system random source is not a character device");
    }
    Common::UUID::Bytes bytes;
    for (std::size_t offset = 0; offset < bytes.size();) {
        const auto count = read(descriptor, bytes.data() + offset, bytes.size() - offset);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            const auto error = count == 0 ? std::make_error_code(std::errc::io_error)
                                          : std::error_code(errno, std::generic_category());
            throw std::system_error(error, "LanHello: read system random device");
        }
        offset += static_cast<std::size_t>(count);
    }
    return Common::UUID::FormatRandomDataAsV4(bytes);
}
#endif

/**
 * @brief Construct a publication identity after validating caller-owned data.
 * @param name UTF-8 display name.
 * @param port Nonzero TCP application port.
 * @return Owned device description with a unique DNS-SD instance.
 * @throws std::invalid_argument If the name or port cannot be advertised.
 * @throws std::system_error If the system random source fails.
 */
Device MakeDevice(std::string_view name, std::uint16_t port) {
    if (port == 0 || name.empty() || name.size() > 63 || name.find('\0') != name.npos ||
        !Common::IsValidUtf8(name)) {
        throw std::invalid_argument("LanHello: expected a 1–63 byte UTF-8 name and nonzero port");
    }
    const auto id = Common::UUID::GenerateRandomV4();
#if defined(XOS_LANHELLO_HAS_RANDOM_DEVICE)
    if (!id && id.GetError() == std::errc::operation_not_supported) {
        return {ReadInstanceIdentity().AsLowercaseString(), std::string(name), port, {}};
    }
#endif
    if (!id) {
        throw std::system_error(id.GetError(), "LanHello: generate advertisement identity");
    }
    return {id.GetValue().AsLowercaseString(), std::string(name), port, {}};
}

}  // namespace

/**
 * @brief Keeps the registration alive until the advertiser is destroyed.
 */
struct Advertiser::State {
    /**
     * @brief Publication owned jointly by this advertiser and the shared I/O loop.
     */
    std::shared_ptr<Detail::Publication> publication_;
};

/**
 * @brief Register the publication and wait for its initial send status.
 * @param name User-facing UTF-8 device name.
 * @param port TCP port advertised for this device.
 * @throws std::invalid_argument If the name or port is not valid.
 * @throws std::system_error If identity generation, transport setup or I/O loop startup fails.
 */
Advertiser::Advertiser(std::string_view name, std::uint16_t port) : Advertiser(name, port, false) {
}

/**
 * @brief Launch publication and apply the selected initial network error handling.
 * @param name User-facing UTF-8 device name.
 * @param port TCP application port.
 * @param retryNetwork Whether to recover from a startup network error in the background.
 * @throws std::invalid_argument If the name or port is invalid.
 * @throws std::system_error If a required startup operation fails.
 */
Advertiser::Advertiser(std::string_view name, std::uint16_t port, bool retryNetwork) {
    if (!IsSupported()) {
        throw std::system_error(std::make_error_code(std::errc::operation_not_supported));
    }
    auto device          = MakeDevice(name, port);
    state_               = std::make_unique<State>();
    state_->publication_ = std::make_shared<Detail::Publication>(std::move(device), retryNetwork);
    if (const auto error = Detail::StartNativePublication(state_->publication_)) {
        throw std::system_error(error, "LanHello: start publication");
    }
}

/**
 * @brief Withdraw this advertisement from the shared I/O loop.
 */
Advertiser::~Advertiser() {
    state_->publication_->Stop();
}

/**
 * @brief Borrow the immutable instance identifier.
 * @return DNS-SD identifier owned by the advertiser.
 */
std::string_view Advertiser::Id() const noexcept {
    return state_->publication_->Id();
}

/**
 * @brief Read the most recent publication failure safely across threads.
 * @return Zero if publication is healthy, or the operation's error code.
 */
std::error_code Advertiser::Error() const {
    return state_->publication_->Error();
}

/**
 * @brief Collect devices during a bounded scan and merge duplicate responses.
 * @param timeout Maximum scan duration after entry.
 * @param excludeId Instance to omit, or empty to include every instance.
 * @param cancellation Optional cancellation object.
 * @return Snapshot of devices and their discovered addresses in identifier order.
 * @throws std::invalid_argument If timeout is negative.
 * @throws std::system_error If discovery transport operations fail.
 */
std::vector<Device> Discover(
    std::chrono::milliseconds timeout,
    std::string_view          excludeId,
    const Cancellation*       cancellation) {
    return DiscoverAsync(timeout, excludeId, cancellation).get();
}

/**
 * @brief Submit a scan to the shared I/O loop and return the original throwing future.
 * @param timeout Maximum scan duration.
 * @param excludeId Identifier copied into the request.
 * @param cancellation Optional shared stop request.
 * @return Future completed by the I/O loop, with exceptions for invalid arguments or I/O errors.
 */
std::future<std::vector<Device>> DiscoverAsync(
    std::chrono::milliseconds timeout,
    std::string_view          excludeId,
    const Cancellation*       cancellation) {
    auto       promise = std::make_shared<std::promise<std::vector<Device>>>();
    auto       future  = promise->get_future();
    const auto token   = cancellation ? *cancellation : Cancellation{};
    Detail::SubmitScan(
        timeout,
        excludeId,
        token,
        [promise](ScanResult result) {
            try {
                promise->set_value(Detail::UnwrapScan(std::move(result)));
            } catch (...) {
                promise->set_exception(std::current_exception());
            }
        },
        false);
    return future;
}

}  // namespace XOS::LanHello
