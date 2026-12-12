/**
 * @file toml-error.h
 * @brief Declares errors raised when loading or reading TOML configuration.
 */

#ifndef NXR_COMPONENTS_TOML_TOML_ERROR_H
#define NXR_COMPONENTS_TOML_TOML_ERROR_H

#include <stdexcept>
#include <string>

namespace XOS {

/**
 * @brief Reports a configuration failure with context in what() and a stable category.
 */
class TomlError final : public std::runtime_error {
public:

    /**
     * @brief Identifies the operation or configuration issue behind the error.
     */
    enum class Kind {
        /**
         * @brief The configuration file could not be opened or read.
         */
        FILE,
        /**
         * @brief The document contains invalid TOML syntax.
         */
        SYNTAX,
        /**
         * @brief A required configuration path does not exist.
         */
        MISSING_KEY,
        /**
         * @brief The lookup path contains an invalid array index or separator.
         */
        INVALID_PATH,
        /**
         * @brief A configured value has the wrong type or lies outside the requested range.
         */
        INVALID_VALUE,
        /**
         * @brief The target or runtime has no file loading capability.
         */
        UNSUPPORTED,
    };

    /**
     * @brief Store a diagnostic and its category.
     * @param kind Category callers can use to recover.
     * @param message Diagnostic for a user or log.
     */
    TomlError(Kind kind, const std::string& message) : std::runtime_error(message), kind_(kind) {
    }

    /**
     * @brief Retrieve the category independent of the message text.
     * @return Category assigned when the error was raised.
     */
    [[nodiscard]] Kind Code() const noexcept {
        return kind_;
    }

private:

    /**
     * @brief Category of the failure.
     */
    Kind kind_;
};

}  // namespace XOS

#endif
