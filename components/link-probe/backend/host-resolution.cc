/**
 * @file backend/host-resolution.cc
 * @brief Resolves hostnames through c-ares' native asynchronous event loop.
 */

#include "host-resolution.h"

#include "reactor.h"

#include <ares.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

static_assert(
    ARES_VERSION >= ((1 << 16) | (34 << 8) | 9),
    "Link Probe requires c-ares 1.34.9 or later");

namespace XOS::LinkProbe::Detail {
namespace {

/**
 * @brief Serializes native DNS initialization and submission against process shutdown.
 */
std::mutex resolverMutex;
bool       resolverStopping = false;

/**
 * @brief Owns one name, service and publication state until c-ares completes the request.
 */
struct Lookup {
    /**
     * @brief Immutable resolver input shared with the asynchronous query.
     */
    std::shared_ptr<HostResolution> resolution_;
    std::string                     host_;
    std::string                     service_;

    /**
     * @brief Counter owned by the channel until all its callbacks have retired.
     */
    std::atomic<std::size_t>& outstanding_;
};

/**
 * @brief Transfer the first usable asynchronous resolver result to the probe reactor.
 * @param argument Owned Lookup previously submitted to c-ares.
 * @param code c-ares completion status.
 * @param timeouts Number of DNS retries that encountered a timeout.
 * @param result Resolver-owned addresses transferred to this callback.
 */
void ResolveComplete(void* argument, int code, int, ares_addrinfo* result) noexcept {
    const std::unique_ptr<Lookup> lookup(static_cast<Lookup*>(argument));
    const std::unique_ptr<ares_addrinfo, decltype(&ares_freeaddrinfo)> addresses(
        result, ares_freeaddrinfo);
    lookup->outstanding_.fetch_sub(1, std::memory_order_relaxed);
    if (lookup->resolution_->stop_.stop_requested()) {
        return;
    }

    if (code == ARES_SUCCESS && addresses) {
        for (auto* node = addresses->nodes; node; node = node->ai_next) {
            if (CopyResolvedAddress(
                    node->ai_addr, node->ai_addrlen, lookup->resolution_->address_)) {
                PublishHostResolution(*lookup->resolution_, Result{.status_ = Status::REACHED});
                return;
            }
        }
        code = ARES_ENODATA;
    }

    auto status = Status::RESOLUTION_FAILED;
    if (code == ARES_ETIMEOUT) {
        status = Status::TIMEOUT;
    } else if (code == ARES_ENOTIMP) {
        status = Status::UNSUPPORTED;
    }
    PublishHostResolution(*lookup->resolution_, Result{.status_ = status, .native_error_ = code});
}

/**
 * @brief Owns the shared resolver and bounds work retained by its native asynchronous queue.
 */
class Resolver {
public:

    /**
     * @brief Initialize c-ares with its native socket event thread.
     */
    Resolver() {
        error_ = ares_library_init(ARES_LIB_INIT_ALL);
        if (error_ != ARES_SUCCESS) {
            return;
        }
        initialized_ = true;
        if (!ares_threadsafety()) {
            error_ = ARES_ENOTIMP;
            return;
        }
        ares_options settings{};
        // Require the real OS dispatcher instead of a caller-thread or polling fallback.
#if defined(_WIN32)
        settings.evsys = ARES_EVSYS_WIN32;
#elif defined(XOS_LINK_PROBE_EPOLL)
        settings.evsys = ARES_EVSYS_EPOLL;
#else
        settings.evsys = ARES_EVSYS_KQUEUE;
#endif
        error_ = ares_init_options(&channel_, &settings, ARES_OPT_EVENT_THREAD);
    }

    /**
     * @brief Cancel and retire c-ares callbacks before releasing global resolver services.
     */
    ~Resolver() {
        {
            const std::lock_guard lock(resolverMutex);
            resolverStopping = true;
        }
        CloseReactorAdmission();
        if (channel_) {
            ares_destroy(channel_);
        }
        if (initialized_) {
            ares_library_cleanup();
        }
    }

    /**
     * @brief Start an asynchronous address query.
     * @param resolution State already admitted by the diagnostic reactor.
     * @param host Owned hostname.
     * @param options Requested family and TCP port.
     */
    void Start(
        const std::shared_ptr<HostResolution>& resolution,
        std::string&&                          host,
        const Options&                         options) {
        if (error_ != ARES_SUCCESS) {
            const auto status = error_ == ARES_ENOTIMP ? Status::UNSUPPORTED : Status::SYSTEM_ERROR;
            PublishHostResolution(*resolution, Result{.status_ = status, .native_error_ = error_});
            return;
        }

        auto lookup = std::make_unique<Lookup>(Lookup{
            resolution,
            std::move(host),
            options.mode_ == Mode::TCP_CONNECT ? std::to_string(options.port_) : std::string{},
            outstanding_});
        if (outstanding_.fetch_add(1, std::memory_order_relaxed) >= kDiagnosticQueueLimit) {
            outstanding_.fetch_sub(1, std::memory_order_relaxed);
            PublishHostResolution(*resolution, Result{.status_ = Status::BUSY});
            return;
        }

        ares_addrinfo_hints hints{};
        hints.ai_family   = options.family_ == AddressFamily::IPV4   ? AF_INET
                            : options.family_ == AddressFamily::IPV6 ? AF_INET6
                                                                     : AF_UNSPEC;
        hints.ai_socktype = options.mode_ == Mode::TCP_CONNECT ? SOCK_STREAM : SOCK_DGRAM;
        auto* request     = lookup.release();
        // A cached answer can complete inline, so the callback owns the request before dispatch.
        ares_getaddrinfo(
            channel_,
            request->host_.c_str(),
            request->service_.empty() ? nullptr : request->service_.c_str(),
            &hints,
            ResolveComplete,
            request);
    }

private:

    /**
     * @brief Owned channel and startup status, zero on successful initialization.
     */
    ares_channel_t* channel_     = nullptr;
    int             error_       = ARES_SUCCESS;
    bool            initialized_ = false;

    /**
     * @brief DNS requests retained by c-ares, including queries retired by the probe reactor.
     */
    std::atomic<std::size_t> outstanding_ = 0;
};

}  // namespace

/**
 * @brief Start asynchronous name resolution after the reactor has admitted the request.
 * @param resolution Shared publication state.
 * @param host Owned hostname.
 * @param options Requested address family and service.
 */
void StartHostResolution(
    const std::shared_ptr<HostResolution>& resolution,
    std::string&&                          host,
    const Options&                         options) {
    const std::lock_guard lock(resolverMutex);
    if (resolverStopping) {
        PublishHostResolution(*resolution, Result{.status_ = Status::CANCELLED});
        return;
    }
    // The reactor necessarily exists before the first query, so DNS callbacks can drain first.
    static Resolver resolver;
    resolver.Start(resolution, std::move(host), options);
}

}  // namespace XOS::LinkProbe::Detail
