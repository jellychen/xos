/**
 * @file string-descriptor.cc
 * @brief Reads device-provided USB language and UTF-16LE string descriptors.
 */

#include "device-handle.h"

#include "backend/connection.h"
#include "backend/descriptor.h"

#include <array>

namespace XOS::Usb {

namespace {

/**
 * @brief Append one Unicode scalar as UTF-8.
 * @param output Text to extend.
 * @param scalar Valid Unicode scalar or the replacement character.
 * @throws std::bad_alloc If the string cannot grow.
 */
void AppendUtf8(std::string& output, char32_t scalar) {
    if (scalar < 0x80) {
        output.push_back(static_cast<char>(scalar));
        return;
    }

    // Pack continuation bytes from the least significant six-bit groups.
    const unsigned int                    width = scalar < 0x800 ? 2 : (scalar < 0x10000 ? 3 : 4);
    constexpr std::array<unsigned int, 5> kLead{0, 0, 0xc0, 0xe0, 0xf0};
    std::array<char, 4>                   bytes{};
    for (unsigned int offset = width - 1; offset > 0; --offset) {
        bytes[offset] = static_cast<char>(0x80 | (scalar & 0x3f));
        scalar >>= 6;
    }
    bytes.front() = static_cast<char>(kLead[width] | scalar);
    output.append(bytes.data(), width);
}

/**
 * @brief Decode a string descriptor payload with replacement for isolated surrogates.
 * @param bytes Complete little-endian UTF-16 payload without the descriptor header.
 * @return UTF-8 representation of the string.
 * @throws std::bad_alloc If UTF-8 storage cannot be allocated.
 */
std::string DecodeString(std::span<const std::uint8_t> bytes) {
    std::string text;
    text.reserve(bytes.size());
    for (std::size_t offset = 0; offset < bytes.size(); offset += 2) {
        char32_t scalar = Detail::ReadLittle16(bytes.data() + offset);
        if (scalar >= 0xd800 && scalar <= 0xdbff && offset + 2 < bytes.size()) {
            const auto low = Detail::ReadLittle16(bytes.data() + offset + 2);
            if (low >= 0xdc00 && low <= 0xdfff) {
                scalar = 0x10000 + ((scalar - 0xd800) << 10) + (low - 0xdc00);
                offset += 2;
            }
        }
        AppendUtf8(text, (scalar >= 0xd800 && scalar <= 0xdfff) ? 0xfffd : scalar);
    }
    return text;
}

/**
 * @brief Fetch and validate an upstream USB string descriptor.
 * @param connection Borrowed open connection.
 * @param index String index. Zero requests the language table.
 * @param language USB language identifier, zero for the language table.
 * @param buffer Space for the full descriptor, including its header.
 * @return Payload view tied to buffer, or the native or validation error.
 */
Result<std::span<const std::uint8_t>> FetchStringDescriptor(
    Detail::Connection&            connection,
    std::uint8_t                   index,
    std::uint16_t                  language,
    std::array<std::uint8_t, 255>& buffer) {
    constexpr auto kOperation   = "Read USB string descriptor";
    const auto     requestValue = static_cast<std::uint16_t>(0x0300 | index);
    const auto     transfer     = connection.Control(
        {.request_type_ = 0x80, .request_ = 6, .value_ = requestValue, .index_ = language},
        buffer,
        1000);
    using Descriptor = Result<std::span<const std::uint8_t>>;
    if (!transfer) {
        return Descriptor::Failure(transfer.GetError());
    }
    const std::size_t size = transfer.GetValue();
    if (size < 2 || buffer[0] < 2 || buffer[0] > size || (buffer[0] & 1) != 0 || buffer[1] != 3) {
        return Descriptor::Failure({ErrorCode::IO, kOperation});
    }
    return Descriptor::Success(std::span<const std::uint8_t>(buffer.data() + 2, buffer[0] - 2));
}

}  // namespace

/**
 * @brief Resolve the device's first USB string language from descriptor zero.
 * @return A language ID or a descriptor error.
 */
Result<std::uint16_t> DeviceHandle::ReadStringLanguage() const {
    if (!connection_) {
        return Result<std::uint16_t>::Failure(
            {ErrorCode::DISCONNECTED, "Read USB string language"});
    }
    std::array<std::uint8_t, 255> buffer;
    const auto                    languages = FetchStringDescriptor(*connection_, 0, 0, buffer);
    if (!languages) {
        return Result<std::uint16_t>::Failure(languages.GetError());
    }
    if (languages.GetValue().empty()) {
        return Result<std::uint16_t>::Failure({ErrorCode::NOT_FOUND, "Read USB string language"});
    }
    return Result<std::uint16_t>::Success(Detail::ReadLittle16(languages.GetValue().data()));
}

/**
 * @brief Resolve the descriptor language and decode its text as UTF-8.
 * @param index Nonzero USB string descriptor index.
 * @param languageId USB language ID, or zero to read the first language in the device table.
 * @return The decoded USB text, or a descriptor retrieval error.
 * @throws std::bad_alloc If UTF-8 storage cannot be allocated.
 */
Result<std::string> DeviceHandle::ReadString(std::uint8_t index, std::uint16_t languageId) const {
    constexpr auto kOperation = "Read USB string descriptor";
    if (!connection_) {
        return Result<std::string>::Failure({ErrorCode::DISCONNECTED, kOperation});
    }
    if (index == 0) {
        return Result<std::string>::Failure({ErrorCode::INVALID_ARGUMENT, kOperation});
    }

    if (languageId == 0) {
        const auto language = ReadStringLanguage();
        if (!language) {
            return Result<std::string>::Failure(language.GetError());
        }
        languageId = language.GetValue();
    }
    std::array<std::uint8_t, 255> buffer;
    const auto descriptor = FetchStringDescriptor(*connection_, index, languageId, buffer);
    if (!descriptor) {
        return Result<std::string>::Failure(descriptor.GetError());
    }
    return Result<std::string>::Success(DecodeString(descriptor.GetValue()));
}

}  // namespace XOS::Usb
