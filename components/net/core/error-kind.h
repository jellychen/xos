/**
 * @file error-kind.h
 * @brief Categories of request and cookie storage failures.
 */

#ifndef NXR_NET_CORE_ERROR_KIND_H
#define NXR_NET_CORE_ERROR_KIND_H

namespace Net {

/**
 * @brief Categories used to distinguish transport, protocol and application failures.
 */
enum class ErrorKind {
    /**
     * @brief The network operation or protocol exchange failed.
     */
    TRANSPORT,

    /**
     * @brief The configured deadline expired.
     */
    TIMEOUT,

    /**
     * @brief The server returned a status rejected by the request policy.
     */
    HTTP,

    /**
     * @brief Reading, saving or deleting a cookie jar failed.
     */
    COOKIE_STORAGE,

    /**
     * @brief A queue reached its configured admission limit.
     */
    BACKPRESSURE,

    /**
     * @brief The submitted arguments could not describe a valid request.
     */
    INVALID_REQUEST,

    /**
     * @brief An HTTP response exceeded the configured body or header byte limit.
     */
    RESPONSE_TOO_LARGE,

    /**
     * @brief The caller requested cancellation of the operation.
     */
    CANCELLED,

    /** @brief Opening, writing or publishing a downloaded file failed. */
    FILE_STORAGE,

    /** @brief A response body could not be decoded as the requested format. */
    INVALID_RESPONSE,

    /**
     * @brief The selected backend or linked library cannot provide this operation.
     */
    UNSUPPORTED,

    /**
     * @name Source compatibility with earlier enum spellings
     */
    /// @{
    Transport      = TRANSPORT,
    Timeout        = TIMEOUT,
    Http           = HTTP,
    CookieStorage  = COOKIE_STORAGE,
    Backpressure   = BACKPRESSURE,
    InvalidRequest = INVALID_REQUEST,

    /// @}
};

}  // namespace Net

#endif  // NXR_NET_CORE_ERROR_KIND_H
