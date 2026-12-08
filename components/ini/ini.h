/**
 * @file ini.h
 * @brief Declares an in-memory index for INI configuration.
 */

#ifndef NXR_COMPONENTS_INI_INI_H
#define NXR_COMPONENTS_INI_INI_H

#include "common/types/system-support.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

namespace XOS {

/**
 * @brief Owns a configuration loaded from INI text or a local file.
 * @details A default-constructed instance is empty. Concurrent reads are safe when no thread
 *          mutates the instance. Synchronize reloads and keep borrowed views within that scope.
 */
class Ini final {
public:

    /**
     * @brief Query the INI parsing capabilities of the current system and build.
     * @return The component's system support level.
     */
    [[nodiscard]] static SystemSupport IsCurrentSystemSupported() noexcept;

    /**
     * @brief Construct an empty configuration without allocating.
     */
    Ini() noexcept;

    /**
     * @brief Construct an independent copy of a configuration.
     * @param other Configuration to copy.
     */
    Ini(const Ini& other);

    /**
     * @brief Transfer a configuration in constant time.
     * @param other Configuration left empty after the move.
     */
    Ini(Ini&& other) noexcept;

    /**
     * @brief Replace this configuration with an independent copy.
     * @param other Configuration to copy.
     * @return This configuration.
     */
    Ini& operator=(const Ini& other);

    /**
     * @brief Replace this configuration by transferring another configuration.
     * @param other Configuration left empty after the move.
     * @return This configuration.
     */
    Ini& operator=(Ini&& other) noexcept;

    /**
     * @brief Release owned configuration storage.
     */
    ~Ini();

    /**
     * @brief Replace the configuration with a parsed copy of the input.
     * @param text INI text borrowed for the duration of this call.
     * @details A successful load invalidates existing views. A failed load preserves the previous
     *          configuration and its views. Empty text clears the configuration.
     *          Input supports LF, CRLF and an optional UTF-8 BOM. Blank lines and full-line
     *          comments starting with ';' or '#' are skipped. Entries use key=value syntax.
     *          Whitespace around names and values is trimmed. The rest of each value is literal.
     *          Repeated sections merge and the last occurrence of a key wins within its section.
     * @throws std::invalid_argument If the text is malformed. The message includes the line number.
     */
    void Load(std::string_view text);

    /**
     * @brief Read a local file and replace the configuration.
     * @param path Path to the INI file. Relative paths resolve from the working directory.
     * @details Each call rereads the file and has the same replacement semantics as Load.
     * @throws std::invalid_argument If the path contains a null byte or the INI text is malformed.
     * @throws std::filesystem::filesystem_error If the file cannot be opened or read.
     */
    void LoadFile(const std::filesystem::path& path);

    /**
     * @brief Look up a global key declared before the first section.
     * @param key Case-sensitive key name.
     * @return A borrowed view of the value, including an empty value, or std::nullopt if absent.
     * @see Get(std::string_view, std::string_view)
     */
    [[nodiscard]] std::optional<std::string_view> Get(std::string_view key) const& noexcept;

    /**
     * @brief Look up a key without allocating or copying its value.
     * @param section Case-sensitive section name, or an empty view for global keys.
     * @param key Case-sensitive key name.
     * @return A view borrowed until the next successful load, assignment, move or destruction,
     *         or std::nullopt if the section or key is absent. Use value_or for a default.
     */
    [[nodiscard]] std::optional<std::string_view> Get(
        std::string_view section,
        std::string_view key) const& noexcept;

    /**
     * @brief Prevent borrowing a global value from a temporary configuration.
     * @param key Global key name.
     */
    std::optional<std::string_view> Get(std::string_view key) const&& = delete;

    /**
     * @brief Prevent borrowing a section value from a temporary configuration.
     * @param section Section name.
     * @param key Key name.
     */
    std::optional<std::string_view> Get(std::string_view section, std::string_view key) const&& =
        delete;

private:

    class Snapshot;

    /**
     * @brief Owns the current text and index. A null pointer represents an empty configuration.
     */
    std::unique_ptr<const Snapshot> snapshot_;
};

}  // namespace XOS

#endif
