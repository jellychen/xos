/**
 * @file harmony.cc
 * @brief Connects the portable clipboard to the HarmonyOS Pasteboard and UDMF services.
 */

#include "../harmony-drag.h"
#include "native.h"

#if __has_include(<database/pasteboard/oh_pasteboard.h>) && \
    __has_include(<database/udmf/udmf.h>) && __has_include(<database/udmf/uds.h>)
#define XOS_CLIPBOARD_HARMONY_HEADERS 1
#include <database/pasteboard/oh_pasteboard.h>
#include <database/udmf/udmf.h>
#include <database/udmf/uds.h>
#include <dlfcn.h>

#if __has_include(<arkui/drag_and_drop.h>)
#define XOS_CLIPBOARD_HARMONY_DRAG_HEADERS 1
#include <arkui/drag_and_drop.h>
#endif

#include <cstring>
#include <memory>
#endif

namespace XOS::Clipboard::Detail {
namespace {

#if defined(XOS_CLIPBOARD_HARMONY_HEADERS)
/**
 * @brief Looks up versioned pasteboard entry points once without accessing its contents.
 */
struct PasteboardApi {
    /**
     * @brief Process-lifetime pasteboard and unified data management libraries.
     */
    void* board_ = dlopen("libpasteboard.so", RTLD_LOCAL | RTLD_NOW);
    void* udmf_  = dlopen("libudmf.so", RTLD_LOCAL | RTLD_NOW);

    /**
     * @brief Native pasteboard ownership, availability and data exchange entry points.
     */
#define XOS_LOAD_CLIPBOARD(field, library, api) \
    decltype(&api) field =                      \
        library ? reinterpret_cast<decltype(&api)>(dlsym(library, #api)) : nullptr
    XOS_LOAD_CLIPBOARD(create_, board_, OH_Pasteboard_Create);
    XOS_LOAD_CLIPBOARD(destroy_, board_, OH_Pasteboard_Destroy);
    XOS_LOAD_CLIPBOARD(has_, board_, OH_Pasteboard_HasType);
    XOS_LOAD_CLIPBOARD(read_, board_, OH_Pasteboard_GetData);
    XOS_LOAD_CLIPBOARD(write_, board_, OH_Pasteboard_SetData);

    /**
     * @brief UDMF object lifetimes and representation lookup or publication.
     */
    XOS_LOAD_CLIPBOARD(new_data_, udmf_, OH_UdmfData_Create);
    XOS_LOAD_CLIPBOARD(drop_data_, udmf_, OH_UdmfData_Destroy);
    XOS_LOAD_CLIPBOARD(new_record_, udmf_, OH_UdmfRecord_Create);
    XOS_LOAD_CLIPBOARD(drop_record_, udmf_, OH_UdmfRecord_Destroy);
    XOS_LOAD_CLIPBOARD(read_record_, udmf_, OH_UdmfData_GetRecord);
    XOS_LOAD_CLIPBOARD(add_record_, udmf_, OH_UdmfData_AddRecord);
    XOS_LOAD_CLIPBOARD(new_text_, udmf_, OH_UdsPlainText_Create);
    XOS_LOAD_CLIPBOARD(drop_text_, udmf_, OH_UdsPlainText_Destroy);
    XOS_LOAD_CLIPBOARD(get_text_, udmf_, OH_UdsPlainText_GetContent);
    XOS_LOAD_CLIPBOARD(set_text_, udmf_, OH_UdsPlainText_SetContent);
    XOS_LOAD_CLIPBOARD(read_text_, udmf_, OH_UdmfRecord_GetPlainText);
    XOS_LOAD_CLIPBOARD(add_text_, udmf_, OH_UdmfRecord_AddPlainText);
    XOS_LOAD_CLIPBOARD(new_html_, udmf_, OH_UdsHtml_Create);
    XOS_LOAD_CLIPBOARD(drop_html_, udmf_, OH_UdsHtml_Destroy);
    XOS_LOAD_CLIPBOARD(get_html_, udmf_, OH_UdsHtml_GetContent);
    XOS_LOAD_CLIPBOARD(set_html_, udmf_, OH_UdsHtml_SetContent);
    XOS_LOAD_CLIPBOARD(read_html_, udmf_, OH_UdmfRecord_GetHtml);
    XOS_LOAD_CLIPBOARD(add_html_, udmf_, OH_UdmfRecord_AddHtml);
#if defined(XOS_CLIPBOARD_HARMONY_DRAG_HEADERS)
    /**
     * @brief ArkUI native drag offer and drop access, when exported by the runtime.
     */
    void* arkui_ = dlopen("libace_ndk.z.so", RTLD_LOCAL | RTLD_NOW);
    XOS_LOAD_CLIPBOARD(read_drop_, arkui_, OH_ArkUI_DragEvent_GetUdmfData);
    XOS_LOAD_CLIPBOARD(write_drag_, arkui_, OH_ArkUI_DragEvent_SetData);
#endif
#undef XOS_LOAD_CLIPBOARD
};

/**
 * @brief Resolve and retain the runtime function table without opening a pasteboard handle.
 * @return The process-wide function table.
 */
const PasteboardApi& Resolve() noexcept {
    static const PasteboardApi api;
    return api;
}

/**
 * @brief Check whether this runtime has the rich HTML record functions.
 * @param api Resolved system entry points.
 * @return True when HTML can be both read and written.
 */
bool HasHtml(const PasteboardApi& api) noexcept {
    return api.new_html_ && api.drop_html_ && api.get_html_ && api.set_html_ && api.read_html_ &&
           api.add_html_;
}

/**
 * @brief Check for the shared text-item conversion and ownership operations.
 * @param api Resolved platform function table.
 * @return True when a text representation can be decoded and published.
 */
bool HasUdmf(const PasteboardApi& api) noexcept {
    return api.new_data_ && api.drop_data_ && api.new_record_ && api.drop_record_ &&
           api.read_record_ && api.add_record_ && api.new_text_ && api.drop_text_ &&
           api.get_text_ && api.set_text_ && api.read_text_ && api.add_text_;
}

/**
 * @brief Read one bounded representation from a native clipboard string.
 * @param data Portable destination.
 * @param mime Portable format name.
 * @param text Borrowed NUL-terminated UDMF string.
 * @return Success or a portable size or encoding error.
 */
std::error_code Store(Data& data, std::string_view mime, const char* text) {
    if (!text) {
        return {};
    }
    const auto count = strnlen(text, Data::kMaxBytes + 1);
    if (count > Data::kMaxBytes) {
        return std::make_error_code(std::errc::message_size);
    }
    return data.Set(mime, std::as_bytes(std::span(text, count)));
}

/**
 * @brief Read requested representations from the first UDMF item in an offer.
 * @param api Runtime functions owning access to the UDMF item.
 * @param item Borrowed clipboard or drag content.
 * @param plain Whether to fetch plain text.
 * @param html Whether to fetch HTML.
 * @return Owned MIME data or a conversion error.
 */
ReadResult ReadItem(const PasteboardApi& api, OH_UdmfData* item, bool plain, bool html) {
    Data  output;
    auto* record = api.read_record_(item, 0);
    if (record && plain) {
        const std::unique_ptr<OH_UdsPlainText, decltype(api.drop_text_)> text(
            api.new_text_(), api.drop_text_);
        if (text && api.read_text_(record, text.get()) == 0) {
            if (const auto error = Store(output, kText, api.get_text_(text.get()))) {
                return ReadResult::Failure(error);
            }
        }
    }
    if (record && html) {
        const std::unique_ptr<OH_UdsHtml, decltype(api.drop_html_)> rich(
            api.new_html_(), api.drop_html_);
        if (rich && api.read_html_(record, rich.get()) == 0) {
            if (const auto error = Store(output, kHtml, api.get_html_(rich.get()))) {
                return ReadResult::Failure(error);
            }
        }
    }
    return ReadResult::Success(std::move(output));
}

/**
 * @brief Build one native MIME item and publish it while all its representations are alive.
 * @param api Runtime UDMF functions.
 * @param data Borrowed portable clipboard or drag content.
 * @param publish Native callback that consumes the prepared item.
 * @return Success or a format, construction or publication error.
 */
template <typename Publisher>
std::error_code PublishItem(const PasteboardApi& api, const Data& data, Publisher publish) {
    const auto plain = data.GetText();
    const auto html  = data.Get(kHtml);
    if ((html && !HasHtml(api)) ||
        data.GetRepresentations().size() !=
            static_cast<std::size_t>(plain.has_value() + html.has_value())) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    const std::unique_ptr<OH_UdsPlainText, decltype(api.drop_text_)> text(
        api.new_text_(), api.drop_text_);
    const std::unique_ptr<OH_UdsHtml, decltype(api.drop_html_)> rich(
        html ? api.new_html_() : nullptr, api.drop_html_);
    const std::unique_ptr<OH_UdmfRecord, decltype(api.drop_record_)> record(
        api.new_record_(), api.drop_record_);
    const std::unique_ptr<OH_UdmfData, decltype(api.drop_data_)> item(
        api.new_data_(), api.drop_data_);
    if (!record || !item || !text || (html && !rich)) {
        return std::make_error_code(std::errc::not_enough_memory);
    }
    if (plain || !html) {
        const std::string value(plain.value_or(std::string_view{}));
        if (api.set_text_(text.get(), value.c_str()) != 0 ||
            api.add_text_(record.get(), text.get()) != 0) {
            return std::make_error_code(std::errc::io_error);
        }
    }
    if (html) {
        const std::string value =
            html->empty() ? std::string{}
                          : std::string(reinterpret_cast<const char*>(html->data()), html->size());
        if (api.set_html_(rich.get(), value.c_str()) != 0 ||
            api.add_html_(record.get(), rich.get()) != 0) {
            return std::make_error_code(std::errc::io_error);
        }
    }
    if (api.add_record_(item.get(), record.get()) != 0 || publish(item.get()) != 0) {
        return std::make_error_code(std::errc::io_error);
    }
    return {};
}

#endif

}  // namespace

/**
 * @brief Check for the minimum set of native HarmonyOS clipboard entry points.
 * @return True when the runtime supports both reading and publishing plain text.
 */
bool HasHarmonyBackend() noexcept {
#if defined(XOS_CLIPBOARD_HARMONY_HEADERS)
    const auto& api = Resolve();
    return api.create_ && api.destroy_ && api.has_ && api.read_ && api.write_ && HasUdmf(api);
#else
    return false;
#endif
}

/**
 * @brief Read a HarmonyOS pasteboard text or HTML representation.
 * @param mime Optional portable MIME name.
 * @return Owned data or the applicable native error.
 */
ReadResult ReadNative([[maybe_unused]] std::string_view mime) {
#if defined(XOS_CLIPBOARD_HARMONY_HEADERS)
    if (!HasHarmonyBackend() || (!mime.empty() && mime != kText && mime != kHtml)) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const auto& api = Resolve();
    if (mime == kHtml && !HasHtml(api)) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const std::unique_ptr<OH_Pasteboard, decltype(api.destroy_)> board(api.create_(), api.destroy_);
    if (!board) {
        return ReadResult::Failure(std::make_error_code(std::errc::not_connected));
    }
    const bool plain = (mime.empty() || mime == kText) && api.has_(board.get(), "text/plain");
    const bool html =
        HasHtml(api) && (mime.empty() || mime == kHtml) && api.has_(board.get(), "text/html");
    Data output;
    if (!plain && !html) {
        return ReadResult::Success(std::move(output));
    }
    int                                                          status = 0;
    const std::unique_ptr<OH_UdmfData, decltype(api.drop_data_)> data(
        api.read_(board.get(), &status), api.drop_data_);
    if (!data || status != 0) {
        return ReadResult::Failure(std::make_error_code(std::errc::permission_denied));
    }
    return ReadItem(api, data.get(), plain, html);
#else
    return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Publish one HarmonyOS item with text and optional HTML representations.
 * @param data Borrowed portable clipboard item.
 * @return Success or a format, access, or platform error.
 */
std::error_code WriteNative([[maybe_unused]] const Data& data) {
#if defined(XOS_CLIPBOARD_HARMONY_HEADERS)
    if (!HasHarmonyBackend()) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    const auto&                                                  api = Resolve();
    const std::unique_ptr<OH_Pasteboard, decltype(api.destroy_)> board(api.create_(), api.destroy_);
    if (!board) {
        return std::make_error_code(std::errc::not_connected);
    }
    return PublishItem(api, data, [&](OH_UdmfData* item) { return api.write_(board.get(), item); });
#else
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Clipboard::Detail

namespace XOS::Clipboard {

/**
 * @brief Decode the UDMF item provided by the native ArkUI drop event.
 * @param event Borrowed active drop event on the ArkUI thread.
 * @param mime Optional text or HTML format.
 * @return Owned portable item or a platform error.
 */
ReadResult ReadDrop(
    [[maybe_unused]] ArkUI_DragEvent* event,
    [[maybe_unused]] std::string_view mime) {
#if defined(XOS_CLIPBOARD_HARMONY_DRAG_HEADERS)
    if (!event) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto& api = Detail::Resolve();
    if (!api.read_drop_ || !Detail::HasUdmf(api) ||
        (!mime.empty() && mime != kText && mime != kHtml) ||
        (mime == kHtml && !Detail::HasHtml(api))) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const std::unique_ptr<OH_UdmfData, decltype(api.drop_data_)> item(
        api.new_data_(), api.drop_data_);
    if (!item) {
        return ReadResult::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
    if (api.read_drop_(event, item.get()) != 0) {
        return ReadResult::Failure(std::make_error_code(std::errc::io_error));
    }
    return Detail::ReadItem(
        api,
        item.get(),
        mime.empty() || mime == kText,
        Detail::HasHtml(api) && (mime.empty() || mime == kHtml));
#else
    return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
#endif
}

/**
 * @brief Provide the current ArkUI drag with a native UDMF item.
 * @param event Borrowed active drag-start event on the ArkUI thread.
 * @param data Borrowed portable representations.
 * @return Success or a native publication or format error.
 */
std::error_code WriteDrag(
    [[maybe_unused]] ArkUI_DragEvent* event,
    [[maybe_unused]] const Data&      data) {
#if defined(XOS_CLIPBOARD_HARMONY_DRAG_HEADERS)
    if (!event || data.GetRepresentations().empty()) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    const auto& api = Detail::Resolve();
    if (!api.write_drag_ || !Detail::HasUdmf(api)) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return Detail::PublishItem(
        api, data, [&](OH_UdmfData* item) { return api.write_drag_(event, item); });
#else
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

}  // namespace XOS::Clipboard
