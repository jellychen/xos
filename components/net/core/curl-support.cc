/**
 * @file curl-support.cc
 * @brief Initializes libcurl and applies transport and certificate settings.
 */

#include "curl-support.h"
#include "error.h"
#include "common/files/util.h"
#include "common/time/deadline.h"

#include <algorithm>
#include <cstdlib>
#include <limits>

#ifndef _WIN32
#include <pthread.h>
#include <signal.h>
#endif

#if defined(NXR_NET_PRODUCTION) && LIBCURL_VERSION_NUM < 0x081700
#error "Net production builds require libcurl 8.23.0 or newer"
#elif LIBCURL_VERSION_NUM < 0x081000
#error "Net requires libcurl 8.16 or newer"
#endif

namespace Net::Detail {

/**
 * @brief Initialize libcurl once for all transports.
 * @throws Error If libcurl global initialization fails.
 */
void InitializeCurl() {
    static const auto result = [] {
        const auto code = curl_global_init(CURL_GLOBAL_DEFAULT);
        if (code == CURLE_OK && std::atexit(curl_global_cleanup) != 0) {
            curl_global_cleanup();
            return CURLE_FAILED_INIT;
        }
        return code;
    }();
    CheckCurl(result);
}

/**
 * @brief Validate the libcurl version and c-ares resolver support.
 * @throws Error If the linked libcurl lacks the required version or resolver.
 */
void RequireAsyncDns() {
    InitializeCurl();
    static const bool checked = [] {
        const auto* version = curl_version_info(CURLVERSION_NOW);
        if (!version) {
            throw Error(ErrorKind::UNSUPPORTED, "Cannot query libcurl capabilities");
        }
#ifdef NXR_NET_PRODUCTION
        if (version->version_num < 0x081700) {
            throw Error(
                ErrorKind::UNSUPPORTED, "Net production builds require libcurl 8.23.0 or newer");
        }
        if (!(version->features & CURL_VERSION_SSL)) {
            throw Error(ErrorKind::UNSUPPORTED, "Net production builds require libcurl with TLS");
        }
#if NXR_NET_HAS_HTTP || NXR_NET_HAS_DNS
        RequireProtocol("https");
#endif
#if NXR_NET_HAS_WEBSOCKET
        RequireProtocol("wss");
#endif
#else
        if (version->version_num < 0x081000) {
            throw Error(ErrorKind::UNSUPPORTED, "Net requires libcurl 8.16 or newer");
        }
#endif
        if (!(version->features & CURL_VERSION_ASYNCHDNS) || !version->ares) {
            throw Error(
                ErrorKind::UNSUPPORTED,
                "Net requires libcurl built with c-ares for DNS resolution");
        }
        for (auto* feature = version->feature_names; feature && *feature; ++feature) {
            if (std::string_view(*feature) == "asyn-rr") {
                throw Error(
                    ErrorKind::UNSUPPORTED,
                    "Net requires libcurl to use c-ares for ordinary DNS lookups");
            }
        }
        return true;
    }();
    static_cast<void>(checked);
}

/**
 * @brief Block SIGPIPE on the worker without changing signal handling for the application.
 */
void ConfigureWorkerSignals() {
#ifndef _WIN32
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    if (pthread_sigmask(SIG_BLOCK, &signals, nullptr) != 0) {
        throw Error(ErrorKind::TRANSPORT, "Could not configure network worker signals");
    }
#endif
}

/**
 * @brief Inspect the protocol list after thread-safe global initialization.
 * @param scheme Lowercase protocol name.
 * @return True if the linked library registered the requested protocol.
 * @throws Error If global initialization fails.
 */
bool HasCurlProtocol(std::string_view scheme) {
    InitializeCurl();
    const auto* version = curl_version_info(CURLVERSION_NOW);
    if (!version) {
        return false;
    }
    for (auto* entry = version->protocols; entry && *entry; ++entry) {
        if (scheme == *entry) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Reject unavailable protocols before submitting network I/O.
 * @param scheme Lowercase protocol name.
 * @throws Error If the linked libcurl does not support the protocol.
 */
void RequireProtocol(std::string_view scheme) {
    if (!HasCurlProtocol(scheme)) {
        throw Error(
            ErrorKind::UNSUPPORTED, "The linked libcurl does not support " + std::string(scheme));
    }
}

/**
 * @brief Allocate an owning libcurl easy handle.
 * @return Owning handle that cleans up the easy transfer on destruction.
 * @throws Error If libcurl cannot allocate the easy handle.
 */
EasyHandle CreateEasyHandle() {
    EasyHandle handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle) {
        CheckCurl(CURLE_FAILED_INIT);
    }
    return handle;
}

/**
 * @brief Translate a non-success easy-interface result into a Net error.
 * @param code Result code from the corresponding libcurl interface.
 * @param message Optional libcurl diagnostic message backing a failed transfer.
 * @throws Error If the supplied status is not CURLE_OK.
 */
void CheckCurl(CURLcode code, const char* message) {
    if (code != CURLE_OK) {
        auto kind = ErrorKind::TRANSPORT;
        if (code == CURLE_OPERATION_TIMEDOUT) {
            kind = ErrorKind::TIMEOUT;
        } else if (code == CURLE_UNSUPPORTED_PROTOCOL || code == CURLE_NOT_BUILT_IN) {
            kind = ErrorKind::UNSUPPORTED;
        }
        throw Error(kind, message && *message ? message : curl_easy_strerror(code), code);
    }
}

/**
 * @brief Translate a non-success Multi result into a Net error.
 * @param code Result code from the corresponding libcurl interface.
 * @throws Error If the supplied status is not CURLM_OK.
 */
void CheckMulti(CURLMcode code) {
    if (code != CURLM_OK) {
        throw Error(ErrorKind::TRANSPORT, curl_multi_strerror(code));
    }
}

/**
 * @brief Translate a non-success share result into a Net error.
 * @param code Result code from the corresponding libcurl interface.
 * @throws Error If the supplied status is not CURLSHE_OK.
 */
void CheckShare(CURLSHcode code) {
    if (code != CURLSHE_OK) {
        throw Error(ErrorKind::TRANSPORT, curl_share_strerror(code));
    }
}

/**
 * @brief Resolve the optional trust file relative to the caller's working directory.
 * @param path Filesystem path, or empty when the backend's default applies.
 * @return Absolute path or an empty path.
 * @throws std::invalid_argument If a native path would be truncated.
 */
std::filesystem::path ResolveTrustFile(std::filesystem::path path) {
    if (path.empty()) {
        return {};
    }
    if (!XOS::Common::IsValidFilePath(path)) {
        throw std::invalid_argument("Invalid trust or key file path");
    }
    return std::filesystem::absolute(path);
}

/**
 * @brief Require TLS name and chain verification and apply an optional CA bundle.
 * @param handle Borrowed libcurl easy handle.
 * @param caFile Optional PEM CA bundle; an empty path uses the TLS backend's default trust.
 * @throws Error If libcurl rejects the TLS options.
 */
void ConfigureTls(CURL* handle, const std::filesystem::path& caFile) {
#ifdef NXR_NET_PRODUCTION
    SetOption(handle, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
#endif
    SetOption(handle, CURLOPT_SSL_VERIFYPEER, 1L);
    SetOption(handle, CURLOPT_SSL_VERIFYHOST, 2L);
    if (caFile.empty()) {
        return;
    }
#ifdef _WIN32
    // Use the native UTF-16 path when the process code page may not represent it.
    const auto& nativePath = caFile.native();
    if (std::ranges::any_of(nativePath, [](wchar_t c) { return c > 0x7f; })) {
        constexpr std::size_t maxBundleBytes = 16 * 1024 * 1024;
        auto bundle = XOS::Common::ReadFile(caFile, maxBundleBytes);
        if (!bundle || bundle.GetValue().empty()) {
            CheckCurl(CURLE_SSL_CACERT_BADFILE, "Could not read the configured TLS CA bundle");
        }
        auto& bytes = bundle.GetValue();
        curl_blob blob{bytes.data(), bytes.size(), CURL_BLOB_COPY};
        SetOption(handle, CURLOPT_CAINFO_BLOB, &blob);
        return;
    }
#endif
    const auto path = caFile.string();
    SetOption(handle, CURLOPT_CAINFO, path.c_str());
}

/**
 * @brief Validate a timeout for libcurl's millisecond options.
 * @param timeout Operation time budget in milliseconds.
 * @return Positive timeout representable by libcurl's long option type.
 * @throws std::invalid_argument If the timeout is outside the supported positive range.
 */
long TimeoutMilliseconds(std::chrono::milliseconds timeout) {
    if (timeout.count() <= 0 || timeout.count() > std::numeric_limits<long>::max()) {
        throw std::invalid_argument("Timeout must be a positive number of milliseconds");
    }
    return static_cast<long>(timeout.count());
}

/**
 * @brief Create a monotonic deadline for a positive timeout.
 * @param timeout Operation time budget in milliseconds.
 * @return Monotonic time point for the end of the timeout.
 * @throws std::invalid_argument If the timeout is outside the supported positive range.
 */
std::chrono::steady_clock::time_point Deadline(std::chrono::milliseconds timeout) {
    TimeoutMilliseconds(timeout);
    const auto             now = XOS::Common::Deadline::Clock::now();
    const XOS::Common::Deadline limit(XOS::Common::Deadline::TimePoint::max());
    // Clip in whole milliseconds before converting to the native clock duration.
    const auto available =
        std::chrono::duration_cast<std::chrono::milliseconds>(limit.Remaining(now));
    return XOS::Common::Deadline::After(std::min(available, timeout), now).GetTimePoint();
}

}  // namespace Net::Detail
