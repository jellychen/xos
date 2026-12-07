/**
 * @file data.h
 * @brief Owns the MIME representations of clipboard or drag-and-drop data.
 */

#ifndef XOS_CLIPBOARD_DATA_H
#define XOS_CLIPBOARD_DATA_H

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace XOS::Clipboard {

/**
 * @brief Standard MIME names for UTF-8 text, UTF-8 HTML, PNG, and URI lists.
 */
inline constexpr std::string_view kText    = "text/plain";
inline constexpr std::string_view kHtml    = "text/html";
inline constexpr std::string_view kPng     = "image/png";
inline constexpr std::string_view kUriList = "text/uri-list";

/**
 * @brief One item with alternative representations, each stored as owned bytes.
 * @details The system or receiving application chooses the representation it understands.
 */
class Data final {
public:

    /**
     * @brief Owned MIME names and their corresponding bytes, ordered by name.
     */
    using Representations = std::map<std::string, std::vector<std::byte>, std::less<>>;

    /**
     * @brief Total byte limit and maximum number of formats accepted per item.
     */
    static constexpr std::size_t kMaxBytes   = 64 * 1024 * 1024;
    static constexpr std::size_t kMaxFormats = 64;

    /**
     * @brief Copy bytes under a MIME name, replacing any representation with the same name.
     * @param mime Lowercase MIME type and subtype without parameters.
     * @param bytes Borrowed bytes. Standard text formats must contain NUL-free UTF-8.
     * @return Success, invalid_argument, or message_size. Failure preserves the prior data.
     * @throws std::bad_alloc If the copy or its map entry cannot be allocated.
     */
    [[nodiscard]] std::error_code Set(std::string_view mime, std::span<const std::byte> bytes);

    /**
     * @brief Adopt a buffer received by a native backend without a second copy.
     * @param mime Lowercase MIME type and subtype without parameters.
     * @param bytes Owned payload transferred on success.
     * @return Success, invalid_argument, or message_size. Failed validation preserves the buffer.
     */
    [[nodiscard]] std::error_code SetOwned(std::string_view mime, std::vector<std::byte>&& bytes);

    /**
     * @brief Add or replace the plain-text representation.
     * @param text Borrowed NUL-free UTF-8 text.
     * @return Success, invalid_argument, or message_size.
     * @throws std::bad_alloc If the representation cannot be allocated.
     */
    [[nodiscard]] std::error_code SetText(std::string_view text);

    /**
     * @brief Add HTML alongside any plain-text fallback already in the item.
     * @param html Borrowed NUL-free UTF-8 HTML fragment.
     * @return Success, invalid_argument, or message_size.
     */
    [[nodiscard]] std::error_code SetHtml(std::string_view html);

    /**
     * @brief Add a list of file or link URIs under the standard URI-list format.
     * @param uris Borrowed UTF-8 URI list with one URI per line.
     * @return Success, invalid_argument, or message_size.
     */
    [[nodiscard]] std::error_code SetUriList(std::string_view uris);

    /**
     * @brief Look up a representation, including a present zero-byte value.
     * @param mime Lowercase MIME name to find.
     * @return A view valid until replacement or destruction, or no value if absent.
     */
    [[nodiscard]] std::optional<std::span<const std::byte>> Get(std::string_view mime) const;

    /**
     * @brief Borrow the UTF-8 plain-text representation.
     * @return A view valid until replacement or destruction, or no value when absent.
     */
    [[nodiscard]] std::optional<std::string_view> GetText() const;

    /**
     * @brief Borrow the available representations for a system adapter.
     * @return The map, valid for the lifetime of this item.
     */
    [[nodiscard]] const Representations& GetRepresentations() const noexcept;

private:

    /**
     * @brief Validate a representation against the MIME and item limits.
     * @param mime Name being added or replaced.
     * @param bytes Borrowed payload to validate.
     * @return Success or the validation error.
     */
    [[nodiscard]] std::error_code Validate(std::string_view mime, std::span<const std::byte> bytes)
        const;

    /**
     * @brief Publish validated bytes under their MIME name.
     * @param mime Checked MIME name.
     * @param bytes Owned bytes transferred to the item.
     */
    void Store(std::string_view mime, std::vector<std::byte>&& bytes);

    /**
     * @brief Current payloads indexed by canonical MIME name.
     */
    Representations representations_;
};

}  // namespace XOS::Clipboard

#endif  // XOS_CLIPBOARD_DATA_H
