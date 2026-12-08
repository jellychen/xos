/**
 * @file data.cc
 * @brief Validates and stores typed clipboard representations.
 */

#include "data.h"
#include "mime-name.h"

#include "common/strings/utf8.h"

#include <algorithm>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Check characters allowed in a canonical MIME name component.
 * @param character ASCII byte from a type or subtype.
 * @return True for lowercase letters, digits, and MIME name punctuation.
 */
bool IsNameCharacter(char character) noexcept {
    constexpr std::string_view punctuation = "!#$&-^_.+";
    return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9') ||
           punctuation.find(character) != std::string_view::npos;
}

/**
 * @brief Interpret valid UTF-8 representation storage as text bytes.
 * @param bytes Borrowed representation storage.
 * @return Text view borrowing from the given bytes.
 */
std::string_view AsText(std::span<const std::byte> bytes) noexcept {
    if (bytes.empty()) {
        return {};
    }
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

}  // namespace

/**
 * @brief Validate a lowercase MIME type and subtype.
 * @param mime Borrowed MIME name.
 * @return True if the name can identify a portable representation.
 */
bool Detail::IsMimeName(std::string_view mime) noexcept {
    const auto slash = mime.find('/');
    if (slash == std::string_view::npos || slash == 0 || slash > 127 || mime.size() - slash <= 1 ||
        mime.size() - slash > 128) {
        return false;
    }
    const auto typeEnd = mime.begin() + slash;
    return std::all_of(mime.begin(), typeEnd, IsNameCharacter) &&
           std::all_of(typeEnd + 1, mime.end(), IsNameCharacter);
}

/**
 * @brief Validate a replacement against the current item's limits.
 * @param mime Lowercase MIME name.
 * @param bytes Borrowed payload, which may alias the current representation.
 * @return Success, invalid_argument, or message_size.
 */
std::error_code Data::Validate(std::string_view mime, std::span<const std::byte> bytes) const {
    if (!Detail::IsMimeName(mime)) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (bytes.size() > kMaxBytes) {
        return std::make_error_code(std::errc::message_size);
    }
    if (mime == kText || mime == kHtml || mime == kUriList) {
        const auto text = AsText(bytes);
        if (text.find('\0') != std::string_view::npos || !Common::IsValidUtf8(text)) {
            return std::make_error_code(std::errc::invalid_argument);
        }
    }

    const auto existing = representations_.find(mime);
    if (existing == representations_.end() && representations_.size() >= kMaxFormats) {
        return std::make_error_code(std::errc::message_size);
    }
    std::size_t totalBytes = bytes.size();
    for (auto it = representations_.begin(); it != representations_.end(); ++it) {
        if (it != existing) {
            totalBytes += it->second.size();
        }
    }
    if (totalBytes > kMaxBytes) {
        return std::make_error_code(std::errc::message_size);
    }

    return {};
}

/**
 * @brief Replace or insert one validated representation.
 * @param mime Validated portable format name.
 * @param bytes Owned representation transferred into the MIME map.
 */
void Data::Store(std::string_view mime, std::vector<std::byte>&& bytes) {
    const auto existing = representations_.find(mime);
    if (existing != representations_.end()) {
        existing->second = std::move(bytes);
    } else {
        representations_.emplace(std::string(mime), std::move(bytes));
    }
}

/**
 * @brief Safely copy a representation, including from this item's current storage.
 * @param mime Lowercase MIME name.
 * @param bytes Borrowed byte storage.
 * @return Success or the validation error.
 */
std::error_code Data::Set(std::string_view mime, std::span<const std::byte> bytes) {
    if (const auto error = Validate(mime, bytes)) {
        return error;
    }
    std::vector<std::byte> copy;
    if (!bytes.empty()) {
        copy.assign(bytes.begin(), bytes.end());
    }
    Store(mime, std::move(copy));
    return {};
}

/**
 * @brief Adopt an already owned payload after validating its size and format.
 * @param mime Lowercase MIME name.
 * @param bytes Buffer moved only after successful validation.
 * @return Success or the validation error.
 */
std::error_code Data::SetOwned(std::string_view mime, std::vector<std::byte>&& bytes) {
    if (const auto error = Validate(mime, bytes)) {
        return error;
    }
    Store(mime, std::move(bytes));
    return {};
}

/**
 * @brief Store UTF-8 text using the standard plain-text MIME name.
 * @param text Borrowed NUL-free UTF-8 value.
 * @return Success or the validation error.
 */
std::error_code Data::SetText(std::string_view text) {
    return Set(kText, std::as_bytes(std::span(text.data(), text.size())));
}

/**
 * @brief Store a UTF-8 HTML fragment under the standard HTML name.
 * @param html Borrowed HTML text.
 * @return Success or the validation error.
 */
std::error_code Data::SetHtml(std::string_view html) {
    return Set(kHtml, std::as_bytes(std::span(html.data(), html.size())));
}

/**
 * @brief Store a portable URI list without transforming its line endings.
 * @param uris Borrowed UTF-8 URI list.
 * @return Success or the validation error.
 */
std::error_code Data::SetUriList(std::string_view uris) {
    return Set(kUriList, std::as_bytes(std::span(uris.data(), uris.size())));
}

/**
 * @brief Find the requested representation without copying its bytes.
 * @param mime Lowercase MIME name to find.
 * @return A borrowed byte view, or no value if the format is absent.
 */
std::optional<std::span<const std::byte>> Data::Get(std::string_view mime) const {
    const auto value = representations_.find(mime);
    if (value == representations_.end()) {
        return std::nullopt;
    }
    return std::span<const std::byte>(value->second);
}

/**
 * @brief Borrow the stored plain text without decoding a second format.
 * @return A borrowed UTF-8 view, or no value if plain text is absent.
 */
std::optional<std::string_view> Data::GetText() const {
    const auto bytes = Get(kText);
    if (!bytes) {
        return std::nullopt;
    }
    return AsText(*bytes);
}

/**
 * @brief Borrow the source representations for native publication.
 * @return The MIME map owned by this item.
 */
const Data::Representations& Data::GetRepresentations() const noexcept {
    return representations_;
}

}  // namespace XOS::Clipboard
