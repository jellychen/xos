/**
 * @file clipboard.cc
 * @brief Uses the local HarmonyOS Pasteboard and UDMF C APIs for plain text.
 */

#include "observation.h"
#include "../../status-internal.h"

#if __has_include(<database/pasteboard/oh_pasteboard.h>) && \
    __has_include(<database/udmf/udmf.h>) && __has_include(<database/udmf/uds.h>)
#define NXR_HAS_HARMONY_PASTEBOARD 1
#include <database/pasteboard/oh_pasteboard.h>
#include <database/udmf/udmf.h>
#include <database/udmf/uds.h>
#include <atomic>
#include <cstring>
#include <mutex>
#endif

namespace XOS::Platform::Internal {
#ifdef NXR_HAS_HARMONY_PASTEBOARD
namespace {

/**
 * @brief Resolves the local pasteboard and record APIs with version-dependent entry points.
 */
class PasteboardApi final {
public:

    // The pasteboard owns OS operations and UDMF owns the corresponding data representations.
    void* records_    = dlopen("libudmf.so", RTLD_LOCAL | RTLD_NOW);
    void* pasteboard_ = dlopen("libpasteboard.so", RTLD_LOCAL | RTLD_NOW);
#define NXR_PASTEBOARD_SYMBOL(field, library, name) \
    decltype(&name) field = HarmonySymbol<decltype(&name)>(library, #name)
    NXR_PASTEBOARD_SYMBOL(create_, pasteboard_, OH_Pasteboard_Create);
    NXR_PASTEBOARD_SYMBOL(destroy_, pasteboard_, OH_Pasteboard_Destroy);
    NXR_PASTEBOARD_SYMBOL(remote_, pasteboard_, OH_Pasteboard_IsRemoteData);
    NXR_PASTEBOARD_SYMBOL(has_type_, pasteboard_, OH_Pasteboard_HasType);
    NXR_PASTEBOARD_SYMBOL(read_, pasteboard_, OH_Pasteboard_GetData);
    NXR_PASTEBOARD_SYMBOL(write_, pasteboard_, OH_Pasteboard_SetData);
    NXR_PASTEBOARD_SYMBOL(observe_, pasteboard_, OH_Pasteboard_Subscribe);
    NXR_PASTEBOARD_SYMBOL(unobserve_, pasteboard_, OH_Pasteboard_Unsubscribe);
    NXR_PASTEBOARD_SYMBOL(create_observer_, pasteboard_, OH_PasteboardObserver_Create);
    NXR_PASTEBOARD_SYMBOL(destroy_observer_, pasteboard_, OH_PasteboardObserver_Destroy);
    NXR_PASTEBOARD_SYMBOL(configure_observer_, pasteboard_, OH_PasteboardObserver_SetData);
    NXR_PASTEBOARD_SYMBOL(create_data_, records_, OH_UdmfData_Create);
    NXR_PASTEBOARD_SYMBOL(destroy_data_, records_, OH_UdmfData_Destroy);
    NXR_PASTEBOARD_SYMBOL(get_record_, records_, OH_UdmfData_GetRecord);
    NXR_PASTEBOARD_SYMBOL(add_record_, records_, OH_UdmfData_AddRecord);
    NXR_PASTEBOARD_SYMBOL(create_record_, records_, OH_UdmfRecord_Create);
    NXR_PASTEBOARD_SYMBOL(destroy_record_, records_, OH_UdmfRecord_Destroy);
    NXR_PASTEBOARD_SYMBOL(get_plain_, records_, OH_UdmfRecord_GetPlainText);
    NXR_PASTEBOARD_SYMBOL(add_plain_, records_, OH_UdmfRecord_AddPlainText);
    NXR_PASTEBOARD_SYMBOL(create_plain_, records_, OH_UdsPlainText_Create);
    NXR_PASTEBOARD_SYMBOL(destroy_plain_, records_, OH_UdsPlainText_Destroy);
    NXR_PASTEBOARD_SYMBOL(get_text_, records_, OH_UdsPlainText_GetContent);
    NXR_PASTEBOARD_SYMBOL(set_text_, records_, OH_UdsPlainText_SetContent);
#undef NXR_PASTEBOARD_SYMBOL
    // The change count was added after the original observer API.
    using Count  = std::uint32_t (*)(OH_Pasteboard*);
    Count count_ = HarmonySymbol<Count>(pasteboard_, "OH_Pasteboard_GetChangeCount");
};

/**
 * @brief Returns the runtime functions shared by clipboard calls and observers.
 * @return Process-owned Pasteboard and UDMF function table.
 */
const PasteboardApi& ClipboardApi() {
    // Clipboard workers can still be inside a read or unsubscribe on application exit.
    static const auto* const api = new PasteboardApi;
    return *api;
}

// Older runtimes expose local notifications but no native change counter.
std::atomic<std::uint64_t> localRevision{0};

/**
 * @brief Advances clipboard metadata and wakes the status worker without reading clipboard data.
 */
void ClipboardChanged(void*, Pasteboard_NotifyType) {
    ++localRevision;
    PublishStatusSignal(StatusTopic::CLIPBOARD);
}

/**
 * @brief Leaves the process-owned observer context intact when the registration is finalized.
 */
void FinalizeClipboardContext(void*) {
}

/**
 * @brief Owns one native pasteboard listener and its relay lease.
 */
struct ClipboardObservation {
    using Board = std::unique_ptr<OH_Pasteboard, decltype(&OH_Pasteboard_Destroy)>;
    using Observer =
        std::unique_ptr<OH_PasteboardObserver, decltype(&OH_PasteboardObserver_Destroy)>;

    /**
     * @brief Takes ownership of native handles after successful registration.
     * @param board Pasteboard instance used to register the observer.
     * @param observer Native observer token to unsubscribe before destruction.
     */
    ClipboardObservation(Board board, Observer observer) noexcept
        : board_(std::move(board)), observer_(std::move(observer)) {
    }

    /**
     * @brief Removes the local change notification before destroying its handles.
     */
    ~ClipboardObservation() {
        ClipboardApi().unobserve_(board_.get(), NOTIFY_LOCAL_DATA_CHANGE, observer_.get());
    }

    // Native ownership follows the lifetime of the last subscriber.
    Board    board_;
    Observer observer_;
};

// All subscribers share one native registration and one revision increment per notification.
std::mutex                          clipboardObserverMutex;
std::weak_ptr<ClipboardObservation> clipboardObserver;

}  // namespace
#endif

/**
 * @brief Checks for the local pasteboard metadata or notification entry points.
 * @return True when the current SDK and runtime can provide change revisions.
 */
bool HasHarmonyClipboardReader() {
#ifdef NXR_HAS_HARMONY_PASTEBOARD
    const auto& api = ClipboardApi();
    return api.create_ && api.destroy_ &&
           (api.count_ || (api.observe_ && api.unobserve_ && api.create_observer_ &&
                           api.destroy_observer_ && api.configure_observer_));
#else
    return false;
#endif
}

/**
 * @brief Checks for pasteboard write support independently of metadata and clipboard reads.
 * @return True when all entry points needed to create and submit a plain-text record exist.
 */
bool HasHarmonyClipboardWriter() {
#ifdef NXR_HAS_HARMONY_PASTEBOARD
    const auto& api = ClipboardApi();
    return api.create_ && api.destroy_ && api.create_data_ && api.destroy_data_ &&
           api.create_record_ && api.destroy_record_ && api.create_plain_ && api.destroy_plain_ &&
           api.set_text_ && api.add_plain_ && api.add_record_ && api.write_;
#else
    return false;
#endif
}

/**
 * @brief Reads the local pasteboard revision without accessing pasted contents.
 * @return Clipboard change counter or a capability error.
 */
Result<ClipboardStatus> ReadNativeClipboardStatus() {
#ifdef NXR_HAS_HARMONY_PASTEBOARD
    const auto& api = ClipboardApi();
    if (!HasHarmonyClipboardReader()) {
        return Unsupported();
    }
    ClipboardObservation::Board board(api.create_(), api.destroy_);
    if (!board) {
        return Unavailable("The HarmonyOS pasteboard is unavailable");
    }
    return ClipboardStatus{api.count_ ? api.count_(board.get()) : localRevision.load()};
#else
    return Unsupported();
#endif
}

/**
 * @brief Reads the first plain-text record from the local HarmonyOS pasteboard.
 * @return Bounded UTF-8 text, an empty value when unavailable as plain text, or a platform error.
 */
Result<std::optional<std::string>> ReadNativeClipboardText() {
#ifdef NXR_HAS_HARMONY_PASTEBOARD
    const auto& api = ClipboardApi();
    if (!api.create_ || !api.destroy_ || !api.remote_ || !api.has_type_ || !api.read_ ||
        !api.destroy_data_ || !api.get_record_ || !api.get_plain_ || !api.create_plain_ ||
        !api.destroy_plain_ || !api.get_text_) {
        return Unsupported();
    }
    ClipboardObservation::Board board(api.create_(), api.destroy_);
    if (!board) {
        return Unavailable("The HarmonyOS pasteboard is unavailable");
    }
    if (api.remote_(board.get()) || !api.has_type_(board.get(), "text/plain")) {
        return std::nullopt;
    }
    int                                                       status = 0;
    std::unique_ptr<OH_UdmfData, decltype(api.destroy_data_)> data(
        api.read_(board.get(), &status), api.destroy_data_);
    if (!data || status != 0) {
        return Unavailable("HarmonyOS did not grant access to the clipboard contents");
    }
    auto* record = api.get_record_(data.get(), 0);
    std::unique_ptr<OH_UdsPlainText, decltype(api.destroy_plain_)> plain(
        api.create_plain_(), api.destroy_plain_);
    if (!plain || !record || api.get_plain_(record, plain.get()) != 0) {
        return std::nullopt;
    }
    const char* text = api.get_text_(plain.get());
    if (!text) {
        return std::nullopt;
    }
    const auto size = strnlen(text, kClipboardTextLimit + 1);
    if (size > kClipboardTextLimit) {
        return Unavailable("Clipboard text exceeds 64 KiB");
    }
    return std::optional<std::string>(std::in_place, text, size);
#else
    return Unsupported();
#endif
}

/**
 * @brief Publishes one UDMF plain-text record through the local pasteboard.
 * @param text Validated UTF-8 text to publish.
 * @return Success when the native pasteboard accepts the record, or a platform error.
 */
ActionResult WriteNativeClipboardText([[maybe_unused]] std::string_view text) {
#ifdef NXR_HAS_HARMONY_PASTEBOARD
    const auto& api = ClipboardApi();
    if (!HasHarmonyClipboardWriter()) {
        return Unsupported();
    }
    ClipboardObservation::Board board(api.create_(), api.destroy_);
    std::unique_ptr<OH_UdsPlainText, decltype(api.destroy_plain_)> plain(
        api.create_plain_(), api.destroy_plain_);
    std::unique_ptr<OH_UdmfRecord, decltype(api.destroy_record_)> record(
        api.create_record_(), api.destroy_record_);
    std::unique_ptr<OH_UdmfData, decltype(api.destroy_data_)> data(
        api.create_data_(), api.destroy_data_);
    const std::string native(text);
    if (!board || !plain || !record || !data || api.set_text_(plain.get(), native.c_str()) != 0 ||
        api.add_plain_(record.get(), plain.get()) != 0 ||
        api.add_record_(data.get(), record.get()) != 0 ||
        api.write_(board.get(), data.get()) != 0) {
        return Unavailable("The HarmonyOS pasteboard did not accept plain text");
    }
    return std::monostate{};
#else
    return Unsupported();
#endif
}

/**
 * @brief Subscribes to local HarmonyOS pasteboard changes.
 * @param signal Callback that requests a new metadata snapshot.
 * @return Owning observation or an empty token when native registration is unavailable.
 */
NativeObservation ObserveNativeClipboard([[maybe_unused]] SignalStatus signal) {
#ifdef NXR_HAS_HARMONY_PASTEBOARD
    const auto& api = ClipboardApi();
    if (!api.create_ || !api.destroy_ || !api.create_observer_ || !api.destroy_observer_ ||
        !api.configure_observer_ || !api.observe_ || !api.unobserve_) {
        return {};
    }
    auto            listener = ListenForStatusSignals(StatusTopic::CLIPBOARD, std::move(signal));
    std::lock_guard lock(clipboardObserverMutex);
    auto            owned = clipboardObserver.lock();
    if (!owned) {
        ClipboardObservation::Board    board(api.create_(), api.destroy_);
        ClipboardObservation::Observer observer(api.create_observer_(), api.destroy_observer_);
        if (!board || !observer ||
            api.configure_observer_(
                observer.get(), &localRevision, ClipboardChanged, FinalizeClipboardContext) != 0 ||
            api.observe_(board.get(), NOTIFY_LOCAL_DATA_CHANGE, observer.get()) != 0) {
            return {};
        }
        try {
            owned = std::make_shared<ClipboardObservation>(std::move(board), std::move(observer));
        } catch (...) {
            api.unobserve_(board.get(), NOTIFY_LOCAL_DATA_CHANGE, observer.get());
            throw;
        }
        clipboardObserver = owned;
    }
    auto lease =
        std::make_shared<std::pair<std::shared_ptr<ClipboardObservation>, std::shared_ptr<void>>>(
            std::move(owned), std::move(listener));
    return {
        api.count_ ? ObservationSource::NATIVE_AND_SAMPLED : ObservationSource::NATIVE,
        std::move(lease)};
#else
    return {};
#endif
}

}  // namespace XOS::Platform::Internal
