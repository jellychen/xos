/**
 * @file android.cc
 * @brief Implements Android clipboard text and HTML through its application service.
 */

#include "../android.h"
#include "../host.h"
#include "android-dispatch.h"

#include "common/functional/scope-exit.h"
#include "common/strings/utf8.h"

#include <thread>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Check that a JNI window action is running on the application's main looper.
 * @param env JNI environment corresponding to the calling thread.
 * @return True only when the environment belongs to the Android UI thread.
 */
bool IsAndroidUiThread(JNIEnv* env) noexcept {
    if (!env || env->ExceptionCheck()) {
        return false;
    }
    if (env->PushLocalFrame(3) != JNI_OK) {
        env->ExceptionClear();
        return false;
    }
    const Common::ScopeExit finish([&]() noexcept {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
    });
    const auto              looper = env->FindClass("android/os/Looper");
    if (!looper) {
        return false;
    }
    const auto myLooper = env->GetStaticMethodID(looper, "myLooper", "()Landroid/os/Looper;");
    if (!myLooper) {
        return false;
    }
    const auto getMain = env->GetStaticMethodID(looper, "getMainLooper", "()Landroid/os/Looper;");
    if (!getMain) {
        return false;
    }
    const auto current = env->CallStaticObjectMethod(looper, myLooper);
    if (!current || env->ExceptionCheck()) {
        return false;
    }
    const auto main = env->CallStaticObjectMethod(looper, getMain);
    return main && !env->ExceptionCheck() && env->IsSameObject(current, main);
}

/**
 * @brief Retains the ClipboardManager and its JVM for the lifetime of the installed provider.
 */
class AndroidService final {
public:

    /**
     * @brief Take ownership of an already retained Java service reference.
     * @param vm Borrowed process JVM.
     * @param object Global ClipboardManager reference transferred to this owner.
     */
    AndroidService(JavaVM* vm, jobject object) noexcept
        : vm_(vm), object_(object), ui_thread_(std::this_thread::get_id()) {
    }

    /**
     * @brief Release the global Android service reference on a JVM-attached thread.
     */
    ~AndroidService() {
        JNIEnv* env      = CurrentEnv();
        bool    attached = false;
        if (!env) {
            if (vm_->AttachCurrentThread(&env, nullptr) != JNI_OK) {
                return;
            }
            attached = true;
        }
        env->DeleteGlobalRef(object_);
        if (attached) {
            vm_->DetachCurrentThread();
        }
    }

    /**
     * @brief Fetch the native service for the calling foreground thread.
     * @return JNI environment if the current thread is attached.
     */
    JNIEnv* CurrentEnv() const noexcept {
        void* result = nullptr;
        if (vm_->GetEnv(&result, JNI_VERSION_1_6) != JNI_OK) {
            return nullptr;
        }
        return static_cast<JNIEnv*>(result);
    }

    /**
     * @brief Get the JNI environment when called on the installing UI thread.
     * @return The UI thread's JNI environment, or null on any other thread.
     */
    JNIEnv* UiEnv() const noexcept {
        return std::this_thread::get_id() == ui_thread_ ? CurrentEnv() : nullptr;
    }

    /**
     * @brief Present the Java clipboard service to the native callback.
     * @return Borrowed global service reference.
     */
    jobject Get() const noexcept {
        return object_;
    }

private:

    /**
     * @brief JVM owning the managed references.
     */
    JavaVM* vm_;

    /**
     * @brief Global ClipboardManager reference owned by this provider.
     */
    jobject object_;

    /**
     * @brief Thread that installed the service after verifying it owns the main looper.
     */
    const std::thread::id ui_thread_;
};

/**
 * @brief Convert an Android UTF-16 string to portable UTF-8.
 * @param env Current JNI environment.
 * @param value Borrowed Java string.
 * @param mime Portable text or HTML format.
 * @param output Destination item for the converted representation.
 * @return Success or a conversion or size error.
 */
std::error_code StoreString(JNIEnv* env, jstring value, std::string_view mime, Data& output) {
    if (!value) {
        return {};
    }
    const auto length = env->GetStringLength(value);
    if (static_cast<std::size_t>(length) > Data::kMaxBytes) {
        return std::make_error_code(std::errc::message_size);
    }
    const jchar* units = env->GetStringChars(value, nullptr);
    if (!units) {
        return std::make_error_code(std::errc::not_enough_memory);
    }
    const Common::ScopeExit release([&]() noexcept { env->ReleaseStringChars(value, units); });
    std::string             text;
    text.reserve(static_cast<std::size_t>(length));
    for (jsize i = 0; i < length; ++i) {
        char32_t scalar = units[i];
        if (scalar >= 0xd800 && scalar <= 0xdbff && i + 1 < length && units[i + 1] >= 0xdc00 &&
            units[i + 1] <= 0xdfff) {
            scalar = 0x10000 + ((scalar - 0xd800) << 10) + (units[++i] - 0xdc00);
        }
        if (!Common::AppendUtf8(text, scalar)) {
            return std::make_error_code(std::errc::illegal_byte_sequence);
        }
        if (text.size() > Data::kMaxBytes) {
            return std::make_error_code(std::errc::message_size);
        }
    }
    return output.Set(mime, std::as_bytes(std::span(text)));
}

/**
 * @brief Copy valid UTF-8 into a Java string without using JNI's modified UTF-8 encoding.
 * @param env Current JNI environment.
 * @param text Borrowed validated UTF-8 data.
 * @return Local Java reference or null on conversion failure.
 */
jstring MakeString(JNIEnv* env, std::string_view text) {
    std::vector<jchar> units;
    units.reserve(text.size());
    while (!text.empty()) {
        const auto scalar = Common::ConsumeUtf8(text);
        if (!scalar) {
            return nullptr;
        }
        if (*scalar <= 0xffff) {
            units.push_back(static_cast<jchar>(*scalar));
        } else {
            const auto pair = *scalar - 0x10000;
            units.push_back(static_cast<jchar>(0xd800 + (pair >> 10)));
            units.push_back(static_cast<jchar>(0xdc00 + (pair & 0x3ff)));
        }
    }
    const jchar empty = 0;
    return env->NewString(units.empty() ? &empty : units.data(), static_cast<jsize>(units.size()));
}

/**
 * @brief Convert standard Android ClipData representations to the portable item.
 * @param env Calling UI thread's JNI environment with an active local frame.
 * @param clip Borrowed clipboard or drag data from the Android framework.
 * @param mime Optional requested text or HTML representation.
 * @return Owned MIME data or a conversion error.
 */
ReadResult ReadClipData(JNIEnv* env, jobject clip, std::string_view mime) {
    if (!mime.empty() && mime != kText && mime != kHtml) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    Data output;
    if (!clip) {
        return ReadResult::Success(std::move(output));
    }
    const auto clipType = env->GetObjectClass(clip);
    const auto getItem =
        env->GetMethodID(clipType, "getItemAt", "(I)Landroid/content/ClipData$Item;");
    if (!getItem) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const auto item = env->CallObjectMethod(clip, getItem, 0);
    if (!item || env->ExceptionCheck()) {
        return ReadResult::Failure(std::make_error_code(std::errc::io_error));
    }
    const auto itemType = env->GetObjectClass(item);
    if (mime.empty() || mime == kText) {
        const auto getText = env->GetMethodID(itemType, "getText", "()Ljava/lang/CharSequence;");
        const auto value   = getText ? env->CallObjectMethod(item, getText) : nullptr;
        if (value && !env->ExceptionCheck()) {
            const auto valueType = env->GetObjectClass(value);
            const auto stringify = env->GetMethodID(valueType, "toString", "()Ljava/lang/String;");
            const auto text =
                stringify ? static_cast<jstring>(env->CallObjectMethod(value, stringify)) : nullptr;
            if (const auto error = StoreString(env, text, kText, output)) {
                return ReadResult::Failure(error);
            }
        }
    }
    if (!env->ExceptionCheck() && (mime.empty() || mime == kHtml)) {
        const auto getHtml = env->GetMethodID(itemType, "getHtmlText", "()Ljava/lang/String;");
        const auto html =
            getHtml ? static_cast<jstring>(env->CallObjectMethod(item, getHtml)) : nullptr;
        if (const auto error = StoreString(env, html, kHtml, output)) {
            return ReadResult::Failure(error);
        }
    }
    if (env->ExceptionCheck()) {
        return ReadResult::Failure(std::make_error_code(std::errc::io_error));
    }
    return ReadResult::Success(std::move(output));
}

/**
 * @brief Read Android text representations directly from ClipboardManager.
 * @param service Owned backend service for this callback.
 * @param mime Optional requested format.
 * @return Owned item or a permission, access, or size error.
 */
ReadResult ReadAndroid(const AndroidService& service, std::string_view mime) {
    JNIEnv* env = service.UiEnv();
    if (!env || env->ExceptionCheck()) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    if (env->PushLocalFrame(24) != JNI_OK) {
        env->ExceptionClear();
        return ReadResult::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
    const Common::ScopeExit finish([&]() noexcept {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
    });
    if (!mime.empty() && mime != kText && mime != kHtml) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const auto managerType = env->GetObjectClass(service.Get());
    const auto getClip =
        env->GetMethodID(managerType, "getPrimaryClip", "()Landroid/content/ClipData;");
    if (!getClip) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const auto clip = env->CallObjectMethod(service.Get(), getClip);
    if (env->ExceptionCheck()) {
        return ReadResult::Failure(std::make_error_code(std::errc::permission_denied));
    }
    return ReadClipData(env, clip, mime);
}

/**
 * @brief Prepare an Android ClipData item for either clipboard or drag publication.
 * @param env Calling UI thread's JNI environment with an active local frame.
 * @param data Borrowed portable representations.
 * @return Local ClipData reference or a conversion error.
 */
Common::Result<jobject, std::error_code> MakeClipData(JNIEnv* env, const Data& data) {
    using ClipResult = Common::Result<jobject, std::error_code>;
    const auto text  = data.GetText();
    const auto html  = data.Get(kHtml);
    if (data.GetRepresentations().size() !=
        static_cast<std::size_t>(text.has_value() + html.has_value())) {
        return ClipResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const auto clipType = env->FindClass("android/content/ClipData");
    if (!clipType) {
        return ClipResult::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    const auto plain = MakeString(env, text.value_or(std::string_view{}));
    if (!plain) {
        return ClipResult::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
    jobject clip = nullptr;
    if (html) {
        const auto method = env->GetStaticMethodID(
            clipType,
            "newHtmlText",
            "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;Ljava/lang/String;)Landroid/content/"
            "ClipData;");
        if (method) {
            const std::string_view source =
                html->empty()
                    ? std::string_view{}
                    : std::string_view(reinterpret_cast<const char*>(html->data()), html->size());
            const auto rich = MakeString(env, source);
            if (rich) {
                clip = env->CallStaticObjectMethod(clipType, method, nullptr, plain, rich);
            }
        }
    } else {
        const auto method = env->GetStaticMethodID(
            clipType,
            "newPlainText",
            "(Ljava/lang/CharSequence;Ljava/lang/CharSequence;)Landroid/content/ClipData;");
        if (method) {
            clip = env->CallStaticObjectMethod(clipType, method, nullptr, plain);
        }
    }
    if (!clip || env->ExceptionCheck()) {
        return ClipResult::Failure(std::make_error_code(std::errc::io_error));
    }
    return ClipResult::Success(clip);
}

/**
 * @brief Publish text and optional HTML as one Android ClipData item.
 * @param service Backend service for the application's clipboard.
 * @param data Borrowed portable clipboard item.
 * @return Success or a native access or format error.
 */
std::error_code WriteAndroid(const AndroidService& service, const Data& data) {
    JNIEnv* env = service.UiEnv();
    if (!env || env->ExceptionCheck()) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
    if (env->PushLocalFrame(16) != JNI_OK) {
        env->ExceptionClear();
        return std::make_error_code(std::errc::not_enough_memory);
    }
    const Common::ScopeExit finish([&]() noexcept {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
    });
    const auto              managerType = env->GetObjectClass(service.Get());
    const auto              setClip =
        env->GetMethodID(managerType, "setPrimaryClip", "(Landroid/content/ClipData;)V");
    if (!setClip) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    if (data.GetRepresentations().empty()) {
        const auto clear = env->GetMethodID(managerType, "clearPrimaryClip", "()V");
        if (clear) {
            env->CallVoidMethod(service.Get(), clear);
            return env->ExceptionCheck() ? std::make_error_code(std::errc::permission_denied)
                                         : std::error_code{};
        }
        env->ExceptionClear();
    }
    const auto clip = MakeClipData(env, data);
    if (!clip) {
        return clip.GetError();
    }
    env->CallVoidMethod(service.Get(), setClip, clip.GetValue());
    return env->ExceptionCheck() ? std::make_error_code(std::errc::permission_denied)
                                 : std::error_code{};
}

}  // namespace

/**
 * @brief Install the Android application clipboard service for shared C++ calls.
 * @param env JNI environment on the calling foreground thread.
 * @param manager Borrowed ClipboardManager.
 * @return Success or a JVM reference error.
 */
std::error_code SetAndroidClipboard(JNIEnv* env, jobject manager) {
    if (!env || !manager || env->ExceptionCheck()) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (!IsAndroidUiThread(env)) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
    JavaVM* vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK) {
        return std::make_error_code(std::errc::io_error);
    }
    const auto retained = env->NewGlobalRef(manager);
    if (!retained) {
        env->ExceptionClear();
        return std::make_error_code(std::errc::not_enough_memory);
    }
    Common::ScopeExit release([&]() noexcept { env->DeleteGlobalRef(retained); });
    const auto        service = std::make_shared<AndroidService>(vm, retained);
    release.Release();
    Detail::PrepareAndroidDispatch();
    return SetHost(std::make_shared<Host>(Host{
        .read_     = [service](std::string_view mime) { return ReadAndroid(*service, mime); },
        .write_    = [service](const Data& data) { return WriteAndroid(*service, data); },
        .dispatch_ = Detail::DispatchAndroid,
    }));
}

/**
 * @brief Publish one ClipData item and start the native View drag.
 * @param env JNI environment on Android's UI thread.
 * @param view Borrowed source view handling the user gesture.
 * @param data Borrowed text or HTML representations.
 * @param external Allow the Android system to advertise the offer outside this app.
 * @return Success or the corresponding native error.
 */
std::error_code BeginDrag(JNIEnv* env, jobject view, const Data& data, bool external) {
    if (!view || data.GetRepresentations().empty()) {
        return std::make_error_code(std::errc::invalid_argument);
    }
    if (!IsAndroidUiThread(env)) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
    if (env->PushLocalFrame(12) != JNI_OK) {
        env->ExceptionClear();
        return std::make_error_code(std::errc::not_enough_memory);
    }
    const Common::ScopeExit finish([&]() noexcept {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
    });
    const auto              clip = MakeClipData(env, data);
    if (!clip) {
        return clip.GetError();
    }
    const auto     type = env->GetObjectClass(view);
    constexpr auto signature =
        "(Landroid/content/ClipData;Landroid/view/View$DragShadowBuilder;"
        "Ljava/lang/Object;I)Z";
    auto start = env->GetMethodID(type, "startDragAndDrop", signature);
    if (!start) {
        env->ExceptionClear();
        if (external) {
            return std::make_error_code(std::errc::operation_not_supported);
        }
        start = env->GetMethodID(type, "startDrag", signature);
        if (!start) {
            return std::make_error_code(std::errc::operation_not_supported);
        }
    }
    jint flags = 0;
    if (external) {
        const auto global = env->GetStaticFieldID(type, "DRAG_FLAG_GLOBAL", "I");
        if (!global) {
            return std::make_error_code(std::errc::operation_not_supported);
        }
        flags = env->GetStaticIntField(type, global);
    }
    const auto shadowType = env->FindClass("android/view/View$DragShadowBuilder");
    if (!shadowType) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    const auto shadowInit = env->GetMethodID(shadowType, "<init>", "(Landroid/view/View;)V");
    if (!shadowInit) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    const auto shadow = env->NewObject(shadowType, shadowInit, view);
    if (!shadow || env->ExceptionCheck()) {
        return std::make_error_code(std::errc::io_error);
    }
    const bool accepted =
        env->CallBooleanMethod(view, start, clip.GetValue(), shadow, nullptr, flags);
    return accepted && !env->ExceptionCheck()
               ? std::error_code{}
               : std::make_error_code(std::errc::operation_not_permitted);
}

/**
 * @brief Read portable representations from a native Android ACTION_DROP event.
 * @param env JNI environment on Android's UI thread.
 * @param event Borrowed Android drag event.
 * @param mime Optional text or HTML format.
 * @return Owned data for the receiving application.
 */
ReadResult ReadDrop(JNIEnv* env, jobject event, std::string_view mime) {
    if (!event) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (!IsAndroidUiThread(env)) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    if (env->PushLocalFrame(16) != JNI_OK) {
        env->ExceptionClear();
        return ReadResult::Failure(std::make_error_code(std::errc::not_enough_memory));
    }
    const Common::ScopeExit finish([&]() noexcept {
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
    });
    const auto              type = env->GetObjectClass(event);
    const auto              drop = env->GetStaticFieldID(type, "ACTION_DROP", "I");
    if (!drop) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto action = env->GetMethodID(type, "getAction", "()I");
    if (!action) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const jint dropAction = env->GetStaticIntField(type, drop);
    if (env->CallIntMethod(event, action) != dropAction || env->ExceptionCheck()) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    const auto getClip = env->GetMethodID(type, "getClipData", "()Landroid/content/ClipData;");
    if (!getClip) {
        return ReadResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto clip = env->CallObjectMethod(event, getClip);
    if (env->ExceptionCheck()) {
        return ReadResult::Failure(std::make_error_code(std::errc::io_error));
    }
    return ReadClipData(env, clip, mime);
}

}  // namespace XOS::Clipboard
