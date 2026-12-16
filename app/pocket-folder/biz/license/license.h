/**
 * @file license.h
 * @brief Defines one-time purchase editions and offline verification.
 */

#ifndef APP_POCKET_FOLDER_BIZ_LICENSE_LICENSE_H
#define APP_POCKET_FOLDER_BIZ_LICENSE_LICENSE_H

#include "../settings/preferences.h"
#include <filesystem>
#include <string>
#include <string_view>

namespace XOS::PocketFolder {

/**
 * @brief Purchase tiers describe entitlement only, all workspaces remain accessible.
 */
enum class Edition {
    FREE,
    PLUS,
    PRO
};

/**
 * @brief An invalid or unconfigured issuer must never silently upgrade a device.
 */
enum class Activation {
    ACCEPTED,
    INVALID,
    UNCONFIGURED,
    SAVE_FAILED,
    DOWNGRADE,
    TOO_LONG
};

/**
 * @brief Validate a store link before passing it to the desktop URL handler.
 * @param link Absolute ASCII HTTPS address.
 * @return True for an accepted public checkout address.
 */
[[nodiscard]] bool IsStoreLink(std::string_view link) noexcept;

/**
 * @brief Load the two independently configurable purchase destinations.
 * @param config Path to the UTF-8 store configuration.
 * @param edition Requested checkout.
 * @return Valid URL or an empty string when no destination is configured.
 */
[[nodiscard]] std::string StoreLink(const std::filesystem::path& config, Edition edition);

/**
 * @brief Owns a verified entitlement and rechecks the original signature on every launch.
 */
class License final {
public:

    /**
     * @brief Revalidate any previous activation against the trusted public key.
     * @param profile Shared application preferences.
     * @param issuer Trusted RSA public key in SPKI PEM format.
     */
    License(Preferences& profile, std::string_view issuer);

    /**
     * @brief Verify before updating the persisted license or the displayed edition.
     * @param code Pasted signed activation text.
     * @return Typed result for localized feedback.
     */
    [[nodiscard]] Activation Activate(std::string_view code);

    /**
     * @brief Check for the presence of an issuer key before collecting a purchase code.
     * @return True when verification can be attempted.
     */
    [[nodiscard]] bool Configured() const noexcept {
        return !issuer_.empty();
    }

    /**
     * @brief Maximum signed token length after trimming clipboard whitespace.
     */
    static constexpr std::size_t max_code_bytes_ = 4096;

    /**
     * @brief Display name for the most recently verified grant.
     * @return Stable untranslated product name.
     */
    [[nodiscard]] const char* Name() const noexcept {
        switch (edition_) {
        case Edition::PLUS: return "Plus";
        case Edition::PRO:  return "Pro";
        default:            return "Free";
        }
    }

    /**
     * @brief Read the last verified edition.
     * @return Current entitlement.
     */
    [[nodiscard]] Edition Current() const noexcept {
        return edition_;
    }

private:

    /**
     * @brief Validate signature, product identifier, grant type and purchase identifier.
     * @param code Trimmed activation token.
     * @return Verified paid tier or FREE for a rejected token.
     */
    [[nodiscard]] Edition Verify(std::string_view code) const;

    /**
     * @brief Trusted distribution key, independent of the editable purchase links.
     */
    std::string issuer_;

    /**
     * @brief Only the signed token is persisted.
     */
    Preferences& preferences_;

    /**
     * @brief No entitlement is assumed at launch.
     */
    Edition edition_ = Edition::FREE;
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_BIZ_LICENSE_LICENSE_H
