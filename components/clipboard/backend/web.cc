/**
 * @file web.cc
 * @brief Uses the browser Clipboard API from a WebAssembly user's copy or paste gesture.
 */

#include "native.h"

#include <emscripten.h>
#include <emscripten/threading.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace XOS::Clipboard::Detail {
namespace {

// clang-format off
/**
 * @brief Read bounded MIME representations through the browser's asynchronous clipboard.
 * @param requested Optional NUL-terminated MIME name.
 * @param output Receives an allocated wire buffer.
 * @param length Receives the byte length of the buffer.
 * @param limit Maximum total payload bytes.
 * @param maxFormats Maximum representation count.
 * @return Zero on success, or a browser status code.
 */
EM_ASYNC_JS(int, ReadBrowser, (const char* requested, std::uint8_t** output,
    std::uint32_t* length, std::uint32_t limit, std::uint32_t maxFormats), {
    const board = globalThis.navigator?.clipboard;
    if (!board) return 1;
    try {
        const mime = UTF8ToString(requested);
        const encoder = new TextEncoder();
        const formats = new Map();
        let payloadSize = 0;
        if (mime === "text/plain" || !board.read) {
            if ((mime && mime !== "text/plain") || !board.readText) return 1;
            const bytes = encoder.encode(await board.readText());
            if (bytes.byteLength > limit) return 3;
            formats.set("text/plain", bytes);
        } else {
            for (const item of await board.read()) {
                for (const nativeType of item.types) {
                    const type = nativeType.startsWith("web ") ? nativeType.substring(4) : nativeType;
                    if (type.length > 255 || (mime && mime !== type) || formats.has(type)) continue;
                    const blob = await item.getType(nativeType);
                    if (formats.size >= maxFormats || blob.size > limit - payloadSize) return 3;
                    payloadSize += blob.size;
                    formats.set(type, new Uint8Array(await blob.arrayBuffer()));
                }
            }
        }
        const values = Array.from(formats, ([type, bytes]) => [encoder.encode(type), bytes]);
        const size = values.reduce((sum, [type, bytes]) => sum + 8 + type.length + bytes.length, 0);
        if (size === 0) return 0;
        const address = _malloc(size);
        if (!address) return 3;
        const wire = new DataView(HEAPU8.buffer, address, size);
        let offset = 0;
        for (const [type, bytes] of values) {
            wire.setUint32(offset, type.length, true);
            wire.setUint32(offset + 4, bytes.length, true);
            offset += 8;
            HEAPU8.set(type, address + offset);
            offset += type.length;
            HEAPU8.set(bytes, address + offset);
            offset += bytes.length;
        }
        HEAPU32[output >>> 2] = address;
        HEAPU32[length >>> 2] = size;
        return 0;
    } catch (error) {
        return error.name === "NotAllowedError" || error.name === "SecurityError" ? 2 : 4;
    }
});

/**
 * @brief Submit one clipboard item through the browser's asynchronous write API.
 * @param input Borrowed MIME wire buffer, copied to browser blobs before suspension.
 * @param length Byte length of the wire buffer.
 * @return Zero on success, or a browser status code.
 */
EM_ASYNC_JS(int, WriteBrowser, (const std::byte* input, std::uint32_t length), {
    const board = globalThis.navigator?.clipboard;
    if (!board) return 1;
    try {
        if (length === 0) {
            if (!board.writeText) return 1;
            await board.writeText("");
            return 0;
        }
        const decoder = new TextDecoder();
        const wire = new DataView(HEAPU8.buffer, input, length);
        const values = Object.create(null);
        let plainText;
        let count = 0;
        let offset = 0;
        while (offset < length) {
            const nameSize = wire.getUint32(offset, true);
            const byteSize = wire.getUint32(offset + 4, true);
            offset += 8;
            const mime = decoder.decode(HEAPU8.subarray(input + offset, input + offset + nameSize));
            offset += nameSize;
            const bytes = HEAPU8.subarray(input + offset, input + offset + byteSize);
            offset += byteSize;
            if (mime === "text/plain") plainText = decoder.decode(bytes);
            const type = ["text/plain", "text/html", "image/png"].includes(mime) ? mime
                                                                                : "web " + mime;
            values[type] = new Blob([bytes], {type: mime});
            ++count;
        }
        if (count === 1 && plainText !== undefined && board.writeText) {
            await board.writeText(plainText);
            return 0;
        }
        if (!board.write || !globalThis.ClipboardItem) return 1;
        await board.write([new ClipboardItem(values)]);
        return 0;
    } catch (error) {
        if (error.name === "NotAllowedError" || error.name === "SecurityError") return 2;
        return error.name === "NotSupportedError" || error.name === "TypeError" ? 1 : 4;
    }
});
// clang-format on

/**
 * @brief Translate browser bridge status to the portable error domain.
 * @param status Status code supplied by a browser operation.
 * @return Success or the corresponding portable error.
 */
std::error_code BrowserError(int status) noexcept {
    switch (status) {
    case 0:  return {};
    case 1:  return std::make_error_code(std::errc::operation_not_supported);
    case 2:  return std::make_error_code(std::errc::permission_denied);
    case 3:  return std::make_error_code(std::errc::message_size);
    default: return std::make_error_code(std::errc::io_error);
    }
}

/**
 * @brief Read a little-endian wire length from WebAssembly memory.
 * @param source Borrowed four-byte field.
 * @return Length from the browser bridge.
 */
std::uint32_t ReadLength(const std::byte* source) noexcept {
    std::uint32_t value = 0;
    std::memcpy(&value, source, sizeof(value));
    return value;
}

/**
 * @brief Append one wire length to a preallocated buffer.
 * @param output Current output position, advanced by four bytes.
 * @param value Length of the upcoming wire field.
 */
void WriteLength(std::byte*& output, std::uint32_t value) noexcept {
    std::memcpy(output, &value, sizeof(value));
    output += sizeof(value);
}

}  // namespace

/**
 * @brief Copy browser clipboard data into bounded portable representations.
 * @param mime Optional lowercase MIME name.
 * @return Owned clipboard item or a permission, format, or runtime error.
 */
ReadResult ReadNative(std::string_view mime) {
#if defined(__EMSCRIPTEN_PTHREADS__)
    if (!emscripten_is_main_browser_thread()) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
#endif
    if (mime.find('\0') != std::string_view::npos) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const std::string requested(mime);
    std::uint8_t*     memory = nullptr;
    std::uint32_t     size   = 0;
    const auto        status =
        ReadBrowser(requested.c_str(), &memory, &size, Data::kMaxBytes, Data::kMaxFormats);
    const std::unique_ptr<std::uint8_t, decltype(&std::free)> buffer(memory, std::free);
    if (const auto error = BrowserError(status)) {
        return ReadResult::Failure(error);
    }
    Data                       data;
    std::span<const std::byte> wire(reinterpret_cast<const std::byte*>(memory), size);
    while (!wire.empty()) {
        if (wire.size() < 8) {
            return ReadResult::Failure(std::make_error_code(std::errc::io_error));
        }
        const auto name  = ReadLength(wire.data());
        const auto bytes = ReadLength(wire.data() + 4);
        wire             = wire.subspan(8);
        if (name > wire.size() || bytes > wire.size() - name) {
            return ReadResult::Failure(std::make_error_code(std::errc::io_error));
        }
        const std::string_view format(reinterpret_cast<const char*>(wire.data()), name);
        const auto             error = data.Set(format, wire.subspan(name, bytes));
        if (error == std::errc::message_size) {
            return ReadResult::Failure(error);
        }
        wire = wire.subspan(name + bytes);
    }
    return ReadResult::Success(std::move(data));
}

/**
 * @brief Marshal the clipboard item to the browser's native Clipboard API.
 * @param data Borrowed portable item.
 * @return Success or a permission, format, or runtime error.
 */
std::error_code WriteNative(const Data& data) {
#if defined(__EMSCRIPTEN_PTHREADS__)
    if (!emscripten_is_main_browser_thread()) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
#endif
    std::size_t size = 0;
    for (const auto& [mime, bytes] : data.GetRepresentations()) {
        size += 8 + mime.size() + bytes.size();
    }
    std::unique_ptr<std::byte[]> buffer(size ? new std::byte[size] : nullptr);
    auto*                        output = buffer.get();
    for (const auto& [mime, bytes] : data.GetRepresentations()) {
        WriteLength(output, static_cast<std::uint32_t>(mime.size()));
        WriteLength(output, static_cast<std::uint32_t>(bytes.size()));
        std::memcpy(output, mime.data(), mime.size());
        output += mime.size();
        if (!bytes.empty()) {
            std::memcpy(output, bytes.data(), bytes.size());
            output += bytes.size();
        }
    }
    return BrowserError(WriteBrowser(buffer.get(), static_cast<std::uint32_t>(size)));
}

}  // namespace XOS::Clipboard::Detail
