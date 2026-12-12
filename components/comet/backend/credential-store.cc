/**
 * @file credential-store.cc
 * @brief Implements constant-time token lookup without scanning the registry for expired entries.
 */

#include "credential-store.h"

#include <uv.h>

#include <limits>
#include <memory>
#include <utility>

namespace XOS::Comet::Detail {

/**
 * @brief Initialize the credential hash and wheel.
 * @param capacity Live limit.
 * @param now Time.
 */
CredentialStore::CredentialStore(std::size_t capacity, std::uint64_t now)
    : capacity_(capacity), wheel_(storage_, now) {
}

/**
 * @brief Create or renew a credential in the hash and expiry wheel.
 * @param token Exact token.
 * @param duration Milliseconds from now.
 * @return Admission or allocation error.
 */
std::error_code CredentialStore::Set(std::string_view token, std::uint64_t duration) {
    const std::lock_guard lock(mutex_);
    const auto            now = uv_hrtime() / 1000000;
    if (const auto found = entries_.find(token); found != entries_.end()) {
        const auto index = found->second;
        wheel_.Remove(index);
        storage_[index].deadline_ = now + duration;
        wheel_.Add(index);
        return {};
    }
    if (entries_.size() >= capacity_) {
        Reclaim(now);
        if (entries_.size() >= capacity_) {
            return std::make_error_code(std::errc::no_buffer_space);
        }
    }
    try {
        auto [entry, inserted] = entries_.try_emplace(std::string(token), Common::Detail::kNoTimer);
        try {
            // Construct the callback before acquiring a wheel slot so allocation can roll back.
            const auto*                   key = std::addressof(entry->first);
            Common::Detail::TimerCallback expire([this, key] { entries_.erase(*key); });
            const auto                    index = storage_.Acquire();
            if (index == Common::Detail::kNoTimer) {
                entries_.erase(entry);
                return std::make_error_code(std::errc::no_buffer_space);
            }
            storage_.CallbackAt(index) = std::move(expire);
            storage_[index].deadline_  = now + duration;
            entry->second              = index;
            wheel_.Add(index);
        } catch (...) {
            entries_.erase(entry);
            throw;
        }
    } catch (const std::bad_alloc&) {
        return std::make_error_code(std::errc::not_enough_memory);
    }
    return {};
}

/**
 * @brief Remove a credential.
 * @param token Exact token.
 * @return True when found.
 */
bool CredentialStore::Remove(std::string_view token) noexcept {
    const std::lock_guard lock(mutex_);
    const auto            found = entries_.find(token);
    if (found == entries_.end()) {
        return false;
    }
    Erase(found);
    return true;
}

/**
 * @brief Query one credential.
 * @param token Exact token.
 * @return Validity.
 */
bool CredentialStore::Contains(std::string_view token) noexcept {
    const std::lock_guard lock(mutex_);
    const auto            found = entries_.find(token);
    if (found == entries_.end()) {
        return false;
    }
    if (storage_[found->second].deadline_ <= uv_hrtime() / 1000000) {
        Erase(found);
        return false;
    }
    return true;
}

/**
 * @brief Unlink an entry from both containers.
 * @param found Hash iterator.
 */
void CredentialStore::Erase(IndexMap::iterator found) noexcept {
    const auto index = found->second;
    wheel_.Remove(index);
    storage_.CallbackAt(index) = {};
    storage_.Release(index);
    entries_.erase(found);
}

/**
 * @brief Reclaim one expiry without walking the credential map.
 * @param now Monotonic time.
 */
void CredentialStore::Reclaim(std::uint64_t now) {
    while (const auto next = wheel_.NextWakeup(now)) {
        if (*next > now) {
            return;
        }
        std::size_t budget = 256;
        const auto  index  = wheel_.Take(now, std::numeric_limits<std::uint64_t>::max(), budget);
        if (index != Common::Detail::kNoTimer) {
            auto callback = std::move(storage_.CallbackAt(index));
            storage_.Release(index);
            callback();
            return;
        }
        if (budget != 0) {
            return;
        }
    }
}

}  // namespace XOS::Comet::Detail
