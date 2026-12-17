/**
 * @file http-audio-source.h
 * @brief Declares a seekable HTTP source backed by bounded Net range requests.
 */

#ifndef NXR_COMPONENTS_AUDIO_HTTP_AUDIO_SOURCE_H
#define NXR_COMPONENTS_AUDIO_HTTP_AUDIO_SOURCE_H

#include <net/core/payload-reservation.h>
#include <net/protocol/http/request-options.h>
#include <net/protocol/http/response.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Detail {

/**
 * @brief Reads an encoded resource using verified byte ranges.
 * @details Servers that ignore ranges may return a complete response within the body limit.
 */
class HttpAudioSource final {
public:

    /**
     * @brief Issues an HTTP GET through an application-owned Net session.
     */
    using Download = std::function<Net::Response(std::string_view, const Net::RequestOptions&)>;

    /**
     * @brief Read the initial HTTP response and determine the encoded length.
     * @param download GET operation bound to a Net session that outlives this source.
     * @param url URL or a path relative to the session.
     * @param request Request overrides used for each range.
     * @param video Whether to keep a short history of encoded ranges for video seeking.
     * @param waiting Optional observer for network waits, including retry backoff.
     */
    HttpAudioSource(
        Download                  download,
        std::string_view          url,
        Net::RequestOptions       request,
        bool                      video   = false,
        std::function<void(bool)> waiting = {});

    /**
     * @brief Get the size reported by the server.
     * @return Encoded byte count.
     */
    [[nodiscard]] std::int64_t Size() const noexcept;

    /**
     * @brief Read from the cached window or fetch a new one around the desired position.
     * @param offset Byte position within the resource.
     * @param bytes Destination for the next contiguous bytes.
     * @return The number of bytes written.
     */
    std::size_t Read(std::int64_t offset, std::span<std::byte> bytes);

    /**
     * @brief Replace the token used by subsequent byte requests on the reader thread.
     * @param stop Cancellation signal for the current playback position.
     */
    void SetReadStop(Net::StopToken stop) noexcept;

private:

    /**
     * @brief Fetch and verify a range before changing the window.
     * @param offset Start of the requested HTTP range in bytes.
     */
    void Fetch(std::int64_t offset);

    /**
     * @brief Isolate observer exceptions from the HTTP transport.
     * @param active True while a range request or its retries are pending.
     */
    void NotifyWait(bool active) const noexcept;

    /**
     * @brief GET operation using Net's connection pooling and request policy.
     */
    Download download_;

    /**
     * @brief Original URL and the per-request settings supplied by the caller.
     */
    std::string         url_;
    Net::RequestOptions request_;

    /**
     * @brief Shared memory allowance for a complete response from a server without range support.
     */
    Net::Detail::PayloadReservation full_body_reservation_;

    /**
     * @brief Encoded bytes in the last successful response and their starting offset.
     */
    std::string  window_;
    std::int64_t offset_{};

    /**
     * @brief Reported total size, or zero before the initial request.
     */
    std::int64_t size_{};

    /**
     * @brief Strong ETag or Last-Modified date sent as If-Range on later requests.
     */
    std::string validator_;

    bool                      video_{};  ///< Enable bounded history only for the video cursor.
    std::function<void(bool)> waiting_;  ///< Called only on cache misses.
    std::vector<std::pair<std::int64_t, std::string>> history_;  ///< Most recent ranges last.
};

}  // namespace XOS::Detail

#endif
