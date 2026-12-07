/**
 * @file web-drag.cc
 * @brief Uses DOM drag offers and File blobs for WebAssembly hosts.
 */

#include "../web-drag.h"
#include "../operation.h"

#include <emscripten.h>
#include <emscripten/threading.h>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Read a File as an ArrayBuffer, converting browser failures to a null result.
 * @param file Borrowed JavaScript handle retained by the pending request.
 * @return An owned JavaScript handle to a buffer or null.
 */
// clang-format off
EM_ASYNC_JS(emscripten::EM_VAL, ReadFile, (emscripten::EM_VAL file), {
    try {
        return Emval.toHandle(await Emval.toValue(file).arrayBuffer());
    } catch {
        return Emval.toHandle(null);
    }
});

/**
 * @brief Add a text representation or a typed File to the drag's native data store.
 * @param transfer Borrowed DataTransfer handle supplied by a dragstart callback.
 * @param type NUL-terminated MIME name in Wasm memory.
 * @param bytes Borrowed payload, consumed synchronously in this call.
 * @param size Payload length in bytes.
 * @return Nonzero if the browser accepted the representation.
 */
EM_JS(int, OfferDragType, (emscripten::EM_VAL transfer, const char* type,
    const std::byte* bytes, std::size_t size), {
    try {
        const target = Emval.toValue(transfer);
        const mime = UTF8ToString(type);
        const payload = HEAPU8.subarray(bytes, bytes + size);
        if (mime.startsWith("text/")) {
            const value = new TextDecoder("utf-8", {fatal: true, ignoreBOM: true}).decode(payload);
            target.setData(mime, value);
            return 1;
        }
        const name = mime === "image/png" ? "clipboard.png" : "clipboard-data";
        return target.items.add(new File([payload], name, {type: mime})) ? 1 : 0;
    } catch {
        return 0;
    }
});
// clang-format on

/**
 * @brief Collect browser string entries before the drag event data store is closed.
 * @param transfer Borrowed DataTransfer offer.
 * @param mime Optional requested format.
 * @param data Destination portable item.
 * @return Success or a size error while importing strings.
 */
std::error_code ReadStrings(const emscripten::val& transfer, std::string_view mime, Data& data) {
    const auto types = transfer["types"];
    const auto count = types["length"].as<unsigned>();
    for (unsigned i = 0; i < count; ++i) {
        const auto type = types[i].as<std::string>();
        if (type == "Files" || (!mime.empty() && mime != type)) {
            continue;
        }
        const auto text  = transfer.call<std::string>("getData", type);
        const auto error = data.Set(type, std::as_bytes(std::span(text)));
        if (error == std::errc::message_size) {
            return error;
        }
    }
    return {};
}

}  // namespace

/**
 * @brief Convert the browser's live data offer into an owned portable payload.
 * @param transfer Borrowed drag event's DataTransfer value.
 * @param mime Optional format to read selectively.
 * @return Owned data or a native access or size error.
 */
ReadResult ReadDrop(const emscripten::val& transfer, std::string_view mime) {
#if defined(__EMSCRIPTEN_PTHREADS__)
    if (!emscripten_is_main_browser_thread()) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
#endif
    const Detail::Operation operation;
    if (!operation) {
        return ReadResult::Failure(std::make_error_code(std::errc::device_or_resource_busy));
    }
    if (transfer.isNull() || transfer.isUndefined()) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    Data data;
    if (const auto error = ReadStrings(transfer, mime, data)) {
        return ReadResult::Failure(error);
    }

    // The browser protects the event's FileList after its handler returns. Retain each File
    // while the event is still active, before the first asynchronous read suspends Wasm.
    std::map<std::string, emscripten::val, std::less<>> files;
    const auto                                          nativeFiles = transfer["files"];
    const auto count = nativeFiles["length"].as<unsigned>();
    for (unsigned i = 0; i < count; ++i) {
        auto file = nativeFiles[i];
        auto type = file["type"].as<std::string>();
        if (type.empty()) {
            type = "application/octet-stream";
        }
        if ((mime.empty() || mime == type) && !data.Get(type)) {
            files.try_emplace(std::move(type), std::move(file));
        }
        if (files.size() + data.GetRepresentations().size() > Data::kMaxFormats) {
            return ReadResult::Failure(std::make_error_code(std::errc::message_size));
        }
    }
    for (const auto& [type, file] : files) {
        if (file["size"].as<double>() > Data::kMaxBytes) {
            return ReadResult::Failure(std::make_error_code(std::errc::message_size));
        }
        const auto content = emscripten::val::take_ownership(ReadFile(file.as_handle()));
        if (content.isNull()) {
            return ReadResult::Failure(std::make_error_code(std::errc::io_error));
        }
        const auto size = content["byteLength"].as<std::size_t>();
        if (size > Data::kMaxBytes) {
            return ReadResult::Failure(std::make_error_code(std::errc::message_size));
        }
        std::vector<std::byte> bytes(size);
        if (size > 0) {
            emscripten::val view(emscripten::typed_memory_view(
                size, reinterpret_cast<unsigned char*>(bytes.data())));
            const auto      input = emscripten::val::global("Uint8Array").new_(content);
            view.call<void>("set", input);
        }
        const auto error = data.SetOwned(type, std::move(bytes));
        if (error == std::errc::message_size) {
            return ReadResult::Failure(error);
        }
    }
    return ReadResult::Success(std::move(data));
}

/**
 * @brief Publish portable formats during the browser's writable dragstart event.
 * @param transfer Borrowed writable DataTransfer value.
 * @param data Borrowed representations.
 * @return Success or a browser access error.
 */
std::error_code WriteDrag(const emscripten::val& transfer, const Data& data) {
#if defined(__EMSCRIPTEN_PTHREADS__)
    if (!emscripten_is_main_browser_thread()) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
#endif
    const Detail::Operation operation;
    if (!operation) {
        return std::make_error_code(std::errc::device_or_resource_busy);
    }
    if (transfer.isNull() || transfer.isUndefined()) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    for (const auto& [type, bytes] : data.GetRepresentations()) {
        if (!OfferDragType(transfer.as_handle(), type.c_str(), bytes.data(), bytes.size())) {
            return std::make_error_code(std::errc::operation_not_permitted);
        }
    }
    return {};
}

}  // namespace XOS::Clipboard
