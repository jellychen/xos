/**
 * @file io.h
 * @brief File and memory interchange for independently owned polygon soups.
 */

#ifndef TS_SOUP_IO_IO_H
#define TS_SOUP_IO_IO_H

#include "format.h"
#include "load-options.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace XOS::TS {

class Soup;

/**
 * @brief Stateless mesh codecs. Loading preserves open and damaged geometry for diagnosis.
 */
class SoupIO final {
public:

    /**
     * @brief Reads text or binary data into a separately owned soup.
     * @param bytes Borrowed bytes, including any embedded zeros.
     * @param format Input family or automatic signature detection.
     * @param options Tessellation and resource limits.
     * @param error Optional reason for a failed import. Cleared on success.
     * @return An owned soup, or null without publishing a partial model.
     */
    [[nodiscard]] static std::shared_ptr<Soup> Load(
        std::string_view       bytes,
        SoupFormat             format  = SoupFormat::AUTO,
        const SoupLoadOptions& options = {},
        std::string*           error   = nullptr);

    /**
     * @brief Borrows an in-memory byte array without copying the source.
     * @param bytes Input buffer.
     * @param format Explicit codec or detection by signature.
     * @param options Resource and tessellation settings.
     * @param error Optional diagnostic message.
     * @return Independent mesh or null for invalid or unsupported data.
     */
    [[nodiscard]] static std::shared_ptr<Soup> Load(
        std::span<const uint8_t> bytes,
        SoupFormat               format  = SoupFormat::AUTO,
        const SoupLoadOptions&   options = {},
        std::string*             error   = nullptr);

    /**
     * @brief Reads one local file with an explicit or extension-selected codec.
     * @param file Local path.
     * @param options Tessellation and resource limits.
     * @param error Optional diagnostic message.
     * @param format Override for nonstandard filenames.
     * @return Independent geometry or null if opening or decoding failed.
     */
    [[nodiscard]] static std::shared_ptr<Soup> LoadFile(
        const std::filesystem::path& file,
        const SoupLoadOptions&       options = {},
        std::string*                 error   = nullptr,
        SoupFormat                   format  = SoupFormat::AUTO);

    /**
     * @brief Encodes a soup into a binary-safe string without modifying the source mesh.
     * @param soup Source borrowed during this call.
     * @param format Explicit writable family.
     * @param bytes Destination replaced only after full success.
     * @param error Optional diagnostic message distinct from the destination.
     * @return False for unavailable features, invalid connectivity or failed tessellation.
     */
    [[nodiscard]] static bool
    Save(const Soup& soup, SoupFormat format, std::string& bytes, std::string* error = nullptr);

    /**
     * @brief Preserves the original two-argument file writer.
     * @param soup Borrowed mesh, null fails.
     * @param file Output path with an identifying extension.
     * @return True only after replacing the complete destination.
     */
    [[nodiscard]] static bool SaveFile(const Soup* soup, const std::filesystem::path& file);

    /**
     * @brief Encodes a complete file before atomically replacing a local path.
     * @param soup Borrowed source.
     * @param file Destination path.
     * @param format Explicit output family or extension detection.
     * @param error Optional diagnostic message.
     * @return True only after all bytes are written and the temporary file is renamed.
     */
    [[nodiscard]] static bool SaveFile(
        const Soup&                  soup,
        const std::filesystem::path& file,
        SoupFormat                   format = SoupFormat::AUTO,
        std::string*                 error  = nullptr);
};

}

#endif
