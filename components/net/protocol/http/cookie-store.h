/**
 * @file cookie-store.h
 * @brief Owns and persists the cookies stored by a libcurl session.
 */

#ifndef NXR_NET_PROTOCOL_HTTP_COOKIE_STORE_H
#define NXR_NET_PROTOCOL_HTTP_COOKIE_STORE_H

#include <curl/curl.h>

#include <filesystem>
#include <memory>
#include <string>

namespace Net::Detail {

/**
 * @brief Persists cookies owned by one libcurl share handle.
 */
class CookieStore {
public:

    /**
     * @brief Configure the optional persistent cookie jar.
     * @param path Path to the cookie jar.
     */
    explicit CookieStore(std::filesystem::path path);

    /**
     * @brief Release the journal's writer lock.
     */
    ~CookieStore();

    /**
     * @brief Release the writer after the owning HTTP client has drained its work.
     */
    void ReleaseWriter() noexcept;

    /**
     * @brief Import persisted cookies into the shared in-memory cookie engine.
     * @param handle Borrowed libcurl easy handle.
     * @throws Error If the configured cookie jar cannot be loaded.
     */
    void Load(CURL* handle);

    /**
     * @brief Write an atomic replacement after a response may have changed the jar.
     * @param handle Borrowed libcurl easy handle.
     * @param receivedCookie Whether any response hop carried a Set-Cookie header.
     * @throws Error If the cookie snapshot cannot be written.
     */
    void Save(CURL* handle, bool receivedCookie);

    /**
     * @brief Delete the jar and empty the in-memory cookie engine.
     * @param handle Borrowed libcurl easy handle.
     * @throws Error If clearing stored cookies fails.
     */
    void Clear(CURL* handle);

private:

    struct WriterLock;

    /**
     * @brief Absolute persistent cookie jar path, or empty for an in-memory session.
     */
    std::filesystem::path path_;

    /**
     * @brief Exclusive lock on a stable sidecar that survives journal replacement.
     */
    std::unique_ptr<WriterLock> writer_;

    /**
     * @brief Last cookie snapshot successfully written or loaded.
     */
    std::string saved_cookies_;

    /**
     * @brief Retain a failed save for retry on subsequent request completion.
     */
    bool dirty_ = false;
};

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_HTTP_COOKIE_STORE_H
