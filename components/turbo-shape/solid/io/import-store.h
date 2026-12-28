/**
 * @file import-store.h
 * @brief Defines a file cache for opaque converted STEP payloads.
 * @details C++20 adaptation of SolidCraft STEP imports. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_IMPORT_STORE_H
#define TS_SOLID_IO_IMPORT_STORE_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::TS::Solid {

/**
 * @brief Stores bounded raw DEFLATE entries under the SolidCraft STEP key scheme.
 * @details Use a dedicated directory and a distinct identity for each payload codec. The store does
 * not interpret the bytes.
 */
class ImportStore {
public:

    /**
     * @brief Selects an isolated cache directory and the caller's payload version.
     * @param directory Path to the cache directory, created on first write.
     * @param identity Stable version of the application and its payload codec.
     * @param budget Maximum combined size of compressed STEP entries in bytes.
     */
    ImportStore(
        std::filesystem::path directory,
        std::string           identity,
        std::uintmax_t        budget = 512u << 20)
        : directory_(std::move(directory)), identity_(std::move(identity)), budget_(budget) {
    }

    /**
     * @brief Reports the payload compatibility identifier.
     * @return Identifier with the same lifetime as this store.
     */
    [[nodiscard]] const std::string& Identity() const noexcept {
        return identity_;
    }

    /**
     * @brief Computes the SCSTEPI4 key from exact text, identity and the current thread rigor.
     * @param text Entire UTF-8 STEP source, including its header.
     * @param bodyIndex Selected body, or no selection for a whole document.
     * @param heal Whether healing was requested.
     * @return Lowercase hexadecimal digest.
     */
    [[nodiscard]] std::string Key(
        std::string_view           text,
        std::optional<std::size_t> bodyIndex = std::nullopt,
        bool                       heal      = false) const;

    /**
     * @brief Reads a complete cached payload and refreshes its modification time.
     * @param key Exactly 64 ASCII hexadecimal characters.
     * @return Bytes including embedded zeros. Invalid, damaged or missing entries yield no value.
     */
    [[nodiscard]] std::optional<std::string> Read(std::string_view key) const noexcept;

    /**
     * @brief Publishes opaque converted bytes through a temporary sibling.
     * @param key Exactly 64 ASCII hexadecimal characters.
     * @param bytes Complete payload, bounded by the geometry IO limit.
     * @return True after atomic publication and budget enforcement.
     */
    [[nodiscard]] bool Write(std::string_view key, std::string_view bytes) const noexcept;

private:

    /**
     * @brief Directory containing this store's STEP entries.
     */
    std::filesystem::path directory_;

    /**
     * @brief Version salt for the converted payload format.
     */
    std::string identity_;

    /**
     * @brief Maximum stored bytes, before decompression.
     */
    std::uintmax_t budget_;
};

}

#endif
