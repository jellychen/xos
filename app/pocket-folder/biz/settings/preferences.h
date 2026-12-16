/**
 * @file preferences.h
 * @brief Owns one LocalStore profile shared by all application windows.
 */

#ifndef APP_POCKET_FOLDER_BIZ_SETTINGS_PREFERENCES_H
#define APP_POCKET_FOLDER_BIZ_SETTINGS_PREFERENCES_H

#include <components/store/kv.h>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief Store-backed preferences with typed defaults and recoverable I/O failure.
 */
class Preferences final {
public:

    /**
     * @brief Open one per-user key-value directory.
     * @param profile Private application settings path.
     */
    explicit Preferences(const std::filesystem::path& profile) : profile_(profile) {
        try {
            if (profile.is_absolute()) {
                store_ = std::make_unique<LocalStore>(profile / "preferences");
            }
        } catch (const std::exception&) {
            /* Keep the UI usable, but never overwrite an unreadable database. */
        }
    }

    /**
     * @brief Read an optional profile value.
     * @param key Application key.
     * @param fallback Value returned for an absent or unreadable entry.
     * @return Stored value or the supplied fallback.
     */
    [[nodiscard]] std::string Get(std::string_view key, std::string_view fallback = {}) const {
        try {
            if (store_) {
                if (auto value = store_->GetItem(key)) {
                    return std::move(*value);
                }
            }
        } catch (const std::exception&) {
            /* Storage errors must never grant a paid entitlement. */
        }
        return std::string(fallback);
    }

    /**
     * @brief Persist one complete value through the Store synchronous write boundary.
     * @param key Application key.
     * @param value Bytes to store.
     * @return True after durable acceptance.
     */
    [[nodiscard]] bool Put(std::string_view key, std::string_view value) {
        if (!store_) {
            return false;
        }
        try {
            store_->SetItem(key, value);
            return true;
        } catch (const std::exception&) {
            return false;
        }
    }

    /**
     * @brief Obtain language policy independently of the currently resolved locale.
     * @return Either a supported tag or system.
     */
    [[nodiscard]] std::string LanguagePolicy() const {
        const auto tag = Get("language");
        return tag == "zh" || tag == "en" ? tag : "system";
    }

    /**
     * @brief Obtain the application-owned base for local data and managed folders.
     * @return Profile path supplied by the platform or by an isolated test session.
     */
    [[nodiscard]] const std::filesystem::path& Profile() const noexcept {
        return profile_;
    }

private:

    /**
     * @brief Stable application profile independent of the selected storage file.
     */
    const std::filesystem::path profile_;

    /**
     * @brief One database, never reopened concurrently by child windows.
     */
    std::unique_ptr<LocalStore> store_;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_SETTINGS_PREFERENCES_H
