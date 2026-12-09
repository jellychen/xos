/**
 * @file credential-store.h
 * @brief Shares a bounded credential hash index and expiry wheel across listener workers.
 */

#ifndef XOS_COMET_BACKEND_CREDENTIAL_STORE_H
#define XOS_COMET_BACKEND_CREDENTIAL_STORE_H

#include "../../../common/timer/timer-wheel.h"

#include <mutex>
#include <string_view>
#include <system_error>
#include <unordered_map>

namespace XOS::Comet::Detail {

/**
 * @brief Hashes owned and borrowed credential bytes identically.
 */
struct CredentialHash {
    /**
     * @brief Enable lookup without constructing an owned string.
     */
    using is_transparent = void;

    /**
     * @brief Hash borrowed token bytes.
     * @param token Exact verification bytes.
     * @return Hash value for the credential index.
     */
    std::size_t operator()(std::string_view token) const noexcept {
        return std::hash<std::string_view>{}(token);
    }
};

/**
 * @brief Serializes only token administration and lookup, independently of connection workers.
 */
class CredentialStore final {
public:

    /**
     * @brief Construct an empty, bounded registry.
     * @param capacity Maximum concurrently valid entries.
     * @param now Current monotonic milliseconds.
     */
    CredentialStore(std::size_t capacity, std::uint64_t now);

    /**
     * @brief Insert or renew one token.
     * @param token Exact verification bytes.
     * @param duration Lifetime in monotonic milliseconds.
     * @return Registry update or capacity error.
     */
    std::error_code Set(std::string_view token, std::uint64_t duration);

    /**
     * @brief Remove one credential.
     * @param token Exact verification bytes.
     * @return True when a stored token is removed.
     */
    bool Remove(std::string_view token) noexcept;

    /**
     * @brief Check and lazily remove an expired token.
     * @param token Exact verification bytes.
     * @return True if active.
     */
    bool Contains(std::string_view token) noexcept;

private:

    /**
     * @brief Slot in the expiry wheel.
     */
    using Index = Common::Detail::TimerIndex;
    /**
     * @brief Hash map owning credentials and their corresponding timer slot IDs.
     */
    using IndexMap = std::unordered_map<std::string, Index, CredentialHash, std::equal_to<>>;

    /**
     * @brief Erase a credential and its deadline while holding the registry lock.
     * @param found Valid credential iterator.
     */
    void Erase(IndexMap::iterator found) noexcept;

    /**
     * @brief Free one expired slot if the registry is full.
     * @param now Current monotonic milliseconds.
     */
    void Reclaim(std::uint64_t now);

    /**
     * @brief Registry capacity, synchronization, hash table and deadline storage.
     */
    const std::size_t            capacity_;
    std::mutex                   mutex_;
    IndexMap                     entries_;
    Common::Detail::TimerStorage storage_;
    Common::Detail::TimerWheel   wheel_;
};

}  // namespace XOS::Comet::Detail

#endif
