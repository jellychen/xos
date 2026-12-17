/**
 * @file http-audio-source.cc
 * @brief Provides bounded random access to audio resources through Net.
 */

#include "http-audio-source.h"
#include "common/functional/scope-exit.h"
#include <net/core/error.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace XOS::Detail {
namespace {

/**
 * @brief Smaller first window reduces the amount received before parsing can start.
 */
constexpr std::size_t kStartupBytes = 128 * 1024;

/**
 * @brief Subsequent windows amortize round-trip latency while reading sequentially.
 */
constexpr std::size_t kWindowBytes = 256 * 1024;

/**
 * @brief Maximum response allowed for a server without range support by default.
 */
constexpr std::size_t kDefaultResponseLimit = 64 * 1024 * 1024;

/**
 * @brief Process-wide budget for complete encoded bodies retained by audio readers.
 */
constinit Net::Detail::PayloadBudget fullBodyBudget{128 * 1024 * 1024};

/**
 * @brief Parse a nonnegative integer from a Content-Range field.
 * @param value Remaining field text, advanced past the number.
 * @return Parsed offset or length.
 * @throws std::runtime_error If the field is invalid.
 */
std::int64_t ReadNumber(std::string_view& value) {
    // Reject empty, negative, or out-of-range values before using them as offsets.
    std::int64_t result{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || result < 0) {
        throw std::runtime_error("Invalid Content-Range for audio byte source");
    }
    value.remove_prefix(static_cast<std::size_t>(end - value.data()));
    return result;
}

/**
 * @brief Consume a required part of a Content-Range field.
 * @param value Remaining field text.
 * @param token Prefix to consume.
 * @throws std::runtime_error If the expected prefix is missing.
 */
void Consume(std::string_view& value, std::string_view token) {
    if (!value.starts_with(token)) {
        throw std::runtime_error("Invalid Content-Range for audio byte source");
    }
    value.remove_prefix(token.size());
}

/**
 * @brief Compare an HTTP header name to a known lowercase ASCII name.
 * @param name Actual header name.
 * @param lower Lowercase header name.
 * @return True when the names match regardless of ASCII case.
 */
bool HeaderMatches(std::string_view name, std::string_view lower) {
    return std::equal(name.begin(), name.end(), lower.begin(), lower.end(), [](char a, char b) {
        return (a >= 'A' && a <= 'Z' ? a + ('a' - 'A') : a) == b;
    });
}

/**
 * @brief Classify transient failures safe to retry for an idempotent range GET.
 * @param error Failure returned by Net.
 * @return True for a recoverable HTTP or network condition.
 */
bool CanRetry(const Net::Error& error) {
    if (error.Kind() == Net::ErrorKind::TIMEOUT || error.Kind() == Net::ErrorKind::BACKPRESSURE ||
        error.Kind() == Net::ErrorKind::TRANSPORT) {
        return true;
    }
    const auto* response = error.GetResponse();
    if (error.Kind() == Net::ErrorKind::HTTP && response) {
        switch (response->status_) {
        case 408:
        case 502:
        case 503:
        case 504: return true;
        default:  return false;
        }
    }
    return false;
}

/**
 * @brief Retry a range read with bounded backoff while honoring cancellation.
 * @param download GET operation bound to the Net session.
 * @param url Session-relative or absolute audio URL.
 * @param request Headers and status policy for the prepared byte range.
 * @return First successful response.
 */
Net::Response GetRange(
    const HttpAudioSource::Download& download,
    std::string_view                 url,
    const Net::RequestOptions&       request) {
    constexpr int kMaxAttempts = 3;
    const auto    stop         = request.stop_token_;
    for (int attempt = 1;; ++attempt) {
        try {
            return download(url, request);
        } catch (const Net::Error& error) {
            if (attempt == kMaxAttempts || stop.stop_requested() || !CanRetry(error)) {
                throw;
            }
            // Release the backoff promptly if a voice stops while its request is between attempts.
            std::mutex              mutex;
            std::condition_variable wake;
            const auto              notify = [&]() noexcept {
                const std::lock_guard lock(mutex);
                wake.notify_one();
            };
            const Net::StopCallback<decltype(notify)> wakeOnStop(stop, notify);
            std::unique_lock                          lock(mutex);
            if (wake.wait_for(lock, std::chrono::milliseconds(100 * attempt), [&] {
                    return stop.stop_requested();
                })) {
                throw Net::Error(Net::ErrorKind::CANCELLED, "Audio range read cancelled");
            }
        }
    }
}

}  // namespace

/**
 * @brief Initialize a source with the first response window.
 * @param download Operation used for all byte requests.
 * @param url URL or path through the session.
 * @param request Request overrides shared by all byte requests.
 * @param video Keep a small encoded range history for video seeks.
 * @param waiting Optional network activity callback.
 */
HttpAudioSource::HttpAudioSource(
    Download                  download,
    std::string_view          url,
    Net::RequestOptions       request,
    bool                      video,
    std::function<void(bool)> waiting)
    : download_(std::move(download)),
      url_(url),
      request_(std::move(request)),
      full_body_reservation_(fullBodyBudget),
      video_(video),
      waiting_(std::move(waiting)) {
    Fetch(0);
}

/**
 * @brief Report range activity without letting observers interrupt I/O.
 * @param active Whether a request is in progress.
 */
void HttpAudioSource::NotifyWait(bool active) const noexcept {
    if (waiting_) {
        try {
            waiting_(active);
        } catch (...) {
            /*
             * Observers cannot replace a network error or a successful response.
             */
        }
    }
}

/**
 * @brief Read the total size learned from the first response.
 * @return Encoded size in bytes.
 */
std::int64_t HttpAudioSource::Size() const noexcept {
    return size_;
}

/**
 * @brief Use the current playback position's cancellation token for Net transfers.
 * @param stop Cancellation signal for subsequent reads.
 */
void HttpAudioSource::SetReadStop(Net::StopToken stop) noexcept {
    request_.stop_token_ = std::move(stop);
}

/**
 * @brief Copy from the cached response, fetching bytes if the requested offset moved out of it.
 * @param offset Byte position in the encoded source.
 * @param bytes Writable destination.
 * @return Number of bytes copied before the end of the current window.
 */
std::size_t HttpAudioSource::Read(std::int64_t offset, std::span<std::byte> bytes) {
    if (offset < 0 || offset > size_) {
        throw std::out_of_range("HTTP audio offset is outside its resource");
    }
    if (offset == size_ || bytes.empty()) {
        return 0;
    }
    // The decoder may seek backwards while probing or when a container stores its index last.
    if (offset < offset_ || offset - offset_ >= static_cast<std::int64_t>(window_.size())) {
        const auto cached =
            std::find_if(history_.rbegin(), history_.rend(), [offset](const auto& entry) {
                return offset >= entry.first &&
                       offset - entry.first < static_cast<std::int64_t>(entry.second.size());
            });
        if (cached == history_.rend()) {
            Fetch(offset);
        } else {
            std::swap(offset_, cached->first);
            window_.swap(cached->second);
            std::rotate(cached.base() - 1, cached.base(), history_.end());
        }
    }

    // Return a short read at a window boundary so no request reads across an invalid offset.
    const auto start = static_cast<std::size_t>(offset - offset_);
    const auto count = std::min(bytes.size(), window_.size() - start);
    std::memcpy(bytes.data(), window_.data() + start, count);
    return count;
}

/**
 * @brief Request and validate one range, or use the initial complete response as a fallback.
 * @param offset Start of the desired range in bytes.
 */
void HttpAudioSource::Fetch(std::int64_t offset) {
    auto       request = request_;
    const auto limit   = request.max_response_body_bytes_.value_or(kDefaultResponseLimit);
    if (limit == 0) {
        throw std::invalid_argument("HTTP audio requires a positive response body limit");
    }

    // Only the first window can fall back to a full response. Later windows may include a
    // transient HTTP error body even when very few media bytes remain.
    const bool initial       = size_ == 0;
    const auto window        = std::min(initial ? kStartupBytes : kWindowBytes, limit);
    const auto endOfResource = initial ? std::numeric_limits<std::int64_t>::max() : size_ - 1;
    const auto last =
        offset + std::min(static_cast<std::int64_t>(window - 1), endOfResource - offset);
    std::erase_if(request.headers_, [](const auto& header) {
        return HeaderMatches(header.first, "range") || HeaderMatches(header.first, "if-range") ||
               HeaderMatches(header.first, "accept-encoding");
    });
    request.headers_.emplace_back(
        "Range", "bytes=" + std::to_string(offset) + "-" + std::to_string(last));
    request.headers_.emplace_back("Accept-Encoding", "identity");
    if (!validator_.empty()) {
        request.headers_.emplace_back("If-Range", validator_);
    }
    request.throw_on_http_error_     = true;
    request.max_response_body_bytes_ = initial ? limit : window;

    // Net owns redirects, credentials, TLS, cancellation and deadlines for every request.
    NotifyWait(true);
    Common::ScopeExit finished([this]() noexcept { NotifyWait(false); });
    auto response = GetRange(download_, url_, request);
    if (response.body_.empty() || !std::in_range<std::int64_t>(response.body_.size())) {
        throw std::runtime_error("HTTP audio response has an invalid body size");
    }

    // Require identity representation so offsets remain valid after transport decoding.
    const auto encoding = response.Header("Content-Encoding");
    if (!encoding.empty() && !HeaderMatches(encoding, "identity")) {
        throw std::runtime_error("HTTP audio requires identity content encoding");
    }

    // Only the very first request may silently fall back to a complete response.
    const auto length       = static_cast<std::int64_t>(response.body_.size());
    auto       resourceSize = length;
    if (response.status_ != 200 || !initial) {
        if (response.status_ != 206) {
            throw std::runtime_error("HTTP audio server did not honor the requested byte range");
        }

        // A server may cap each response. The next read starts after the last delivered byte.
        auto       field   = response.Header("Content-Range");
        const auto unitEnd = field.find(' ');
        if (unitEnd == std::string_view::npos ||
            !HeaderMatches(field.substr(0, unitEnd), "bytes")) {
            throw std::runtime_error("HTTP audio returned an unsupported range unit");
        }
        field.remove_prefix(unitEnd + 1);
        const auto start = ReadNumber(field);
        Consume(field, "-");
        const auto end = ReadNumber(field);
        Consume(field, "/");
        const auto total = ReadNumber(field);
        if (!field.empty() || start != offset || end < start || end > last || end >= total ||
            length - 1 != end - start || (size_ != 0 && size_ != total)) {
            throw std::runtime_error("HTTP audio returned an inconsistent byte range");
        }
        resourceSize = total;
    }

    // Compare a returned validator before replacing the cache, even if a server ignored If-Range.
    const auto etag     = response.Header("ETag");
    const auto modified = response.Header("Last-Modified");
    if (!validator_.empty()) {
        const auto received = validator_.starts_with('"') ? etag : modified;
        if (!received.empty() && received != validator_) {
            throw std::runtime_error("HTTP audio changed during playback");
        }
    }

    // Use a strong entity validator when offered so subsequent requests cannot mix revisions.
    if (initial) {
        validator_ = etag.starts_with('"') ? etag : modified;
    }
    if (response.status_ == 200 && !full_body_reservation_.TryAdd(response.body_.capacity())) {
        throw Net::Error(Net::ErrorKind::BACKPRESSURE, "Audio full-response cache budget is full");
    }
    /*
     * Retain up to seven previous ranges. Move the buffers only after validating the
     * replacement. Full responses never enter this history or bypass their shared budget.
     */
    if (video_ && !initial && window_.capacity() <= 2 * kWindowBytes) {
        if (history_.size() == 7) {
            history_.erase(history_.begin());
        }
        history_.emplace_back(offset_, std::move(window_));
    }
    size_   = resourceSize;
    offset_ = offset;
    window_ = std::move(response.body_);
}

}  // namespace XOS::Detail
