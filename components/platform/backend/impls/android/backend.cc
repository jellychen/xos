/**
 * @file backend.cc
 * @brief Implements Android operations and routes calls through the Java host.
 */

#include "../../proc-memory.h"
#include "jni-scope.h"
#include "../../desktop-shortcut-internal.h"
#include "../../posix-status.h"
#include "../../status-internal.h"
#include "../../schedule-internal.h"
#include "../../file-open-native.h"

#include <jni.h>
#include <sys/system_properties.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#include <charconv>
#include <limits>
#include <mutex>
#include <vector>

namespace XOS::Platform {
namespace {

using namespace Internal;
using Path = std::filesystem::path;

struct AndroidHost {
    JavaVM*   vm_        = nullptr;
    jclass    provider_  = nullptr;
    jobject   context_   = nullptr;
    jmethodID directory_ = nullptr;
    jmethodID home_      = nullptr;
    jmethodID intent_    = nullptr;
    bool      watch_     = false;
};

std::mutex  host_mutex;
AndroidHost host;

/**
 * @brief Captures the immutable Java bridge references under the host mutex.
 * @return A copy of the current JNI host references.
 */
AndroidHost CurrentHost() {
    std::lock_guard lock(host_mutex);
    return host;
}

/**
 * @brief Encodes the portable URL for Android intent dispatch.
 * @param url Validated destination URL supplied by the caller.
 * @return ASCII URL suitable for passing to a Java intent.
 */
std::string AsciiUrl(std::string_view url) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string    encoded;
    for (const unsigned char c : url) {
        if (c < 128) {
            encoded += static_cast<char>(c);
        } else {
            encoded += '%';
            encoded += hex[c >> 4];
            encoded += hex[c & 15];
        }
    }
    return encoded;
}

/**
 * @brief Maps supported settings pages to Android intent actions.
 * @param page Native settings page requested by the caller.
 * @return The Android action string or null when the page is unsupported.
 */
const char* SettingsAction(SettingsPage page) {
    switch (page) {
    case SettingsPage::HOME:      return "android.settings.SETTINGS";
    case SettingsPage::ABOUT:     return "android.settings.DEVICE_INFO_SETTINGS";
    case SettingsPage::DISPLAY:   return "android.settings.DISPLAY_SETTINGS";
    case SettingsPage::SOUND:     return "android.settings.SOUND_SETTINGS";
    case SettingsPage::STORAGE:   return "android.settings.INTERNAL_STORAGE_SETTINGS";
    case SettingsPage::WIFI:      return "android.settings.WIFI_SETTINGS";
    case SettingsPage::BLUETOOTH: return "android.settings.BLUETOOTH_SETTINGS";
    case SettingsPage::APPS:      return "android.settings.APPLICATION_SETTINGS";
    case SettingsPage::THIS_APP:  return "android.settings.APPLICATION_DETAILS_SETTINGS";
    case SettingsPage::DATE_TIME: return "android.settings.DATE_SETTINGS";
    case SettingsPage::BATTERY:   return "android.settings.BATTERY_SAVER_SETTINGS";
    case SettingsPage::WRITE_SYSTEM_SETTINGS:
        return "android.settings.action.MANAGE_WRITE_SETTINGS";
    }
    return nullptr;
}

/**
 * @brief Reads a system property through the native Android property interface.
 * @param name Name of the object looked up by the operation.
 * @return The parsed FBX property value.
 */
std::optional<std::string> Property(const char* name) {
    char       value[PROP_VALUE_MAX]{};
    const auto size = __system_property_get(name, value);
    return size > 0 ? std::optional<std::string>(std::in_place, value, size) : std::nullopt;
}

constexpr char ViewAction[] = "android.intent.action.VIEW";

/**
 * @brief Passes an intent request or availability probe to the Android host through JNI.
 * @param action System action requested by the caller.
 * @param url Validated destination URL supplied by the caller.
 * @param thisApp Whether the request targets the current application.
 * @param probe Whether to check availability without performing the action.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult DispatchIntent(const char* action, const std::string& url, bool thisApp, bool probe) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto java_action = env->NewStringUTF(action);
    if (!java_action) {
        env->ExceptionClear();
        return Unavailable("Android could not prepare the action");
    }
    const auto java_url = env->NewStringUTF(url.c_str());
    if (!java_url) {
        env->ExceptionClear();
        return Unavailable("Android could not prepare the URL");
    }
    const auto status = env->CallStaticIntMethod(
        current.provider_,
        current.intent_,
        current.context_,
        java_action,
        java_url,
        static_cast<jboolean>(thisApp),
        static_cast<jboolean>(probe));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return Error{ErrorCode::SYSTEM_ERROR, "The Android activity request failed"};
    }
    if (status == 0) {
        return std::monostate{};
    }
    if (status == 2) {
        return Error{ErrorCode::PERMISSION_DENIED, "Android denied access to the activity"};
    }
    return Unavailable("Android has no available activity for this request");
}

/**
 * @brief Translates the host’s intent probe into portable availability.
 * @param action System action requested by the caller.
 * @param url Validated destination URL supplied by the caller.
 * @param thisApp Whether the request targets the current application.
 * @return Current service availability, including permission or support limits.
 */
Availability IntentAvailability(const char* action, const std::string& url, bool thisApp) {
    const auto result = DispatchIntent(action, url, thisApp, true);
    if (const auto* error = std::get_if<Error>(&result)) {
        return error->code_ == ErrorCode::PERMISSION_DENIED ? Availability::AUTHORIZATION_REQUIRED
                                                            : Availability::UNAVAILABLE;
    }
    return Availability::AVAILABLE;
}

/**
 * @brief Probes or opens a document through the Android host's read-only provider.
 * @param path Absolute app-private file, or null for a capability probe.
 * @param options Handler selection and the Android package name for a specific application.
 * @return The intent submission result or an error reported by the host.
 */
ActionResult DispatchFileOpen(const Path* path, const FileOpenOptions& options) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "openFile", "(Landroid/content/Context;[BLjava/lang/String;Z)I");
    if (!method) {
        env->ExceptionClear();
        return Unsupported();
    }
    jbyteArray filename = nullptr;
    if (path) {
        const auto& text = path->native();
        if (text.size() > static_cast<std::size_t>(std::numeric_limits<jsize>::max()) ||
            !ValidNativeText(text)) {
            return Error{ErrorCode::INVALID_ARGUMENT, "Android requires a valid UTF-8 file path"};
        }
        const auto size = static_cast<jsize>(text.size());
        filename        = env->NewByteArray(size);
        if (!filename) {
            env->ExceptionClear();
            return Error{
                ErrorCode::RESOURCE_EXHAUSTED, "Android could not prepare the document path"};
        }
        env->SetByteArrayRegion(filename, 0, size, reinterpret_cast<const jbyte*>(text.data()));
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return Error{ErrorCode::SYSTEM_ERROR, "Android could not encode the document path"};
        }
    }
    const auto package = env->NewStringUTF(options.application_id_.c_str());
    if (!package) {
        env->ExceptionClear();
        return Error{ErrorCode::RESOURCE_EXHAUSTED, "Android could not prepare the application ID"};
    }
    const auto result = env->CallStaticIntMethod(
        current.provider_,
        method,
        current.context_,
        filename,
        package,
        static_cast<jboolean>(options.mode_ == FileOpenMode::CHOOSE_APPLICATION));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return Error{ErrorCode::SYSTEM_ERROR, "The Android document request failed"};
    }
    switch (result) {
    case 0:  return std::monostate{};
    case 2:  return Error{ErrorCode::PERMISSION_DENIED, "Android denied access to the document"};
    case 3:  return Unsupported();
    default: return Unavailable("The Android host or a suitable document viewer is unavailable");
    }
}

class AndroidBackend final : public Backend {
public:

    /**
     * @brief Identifies this implementation’s operating-system target.
     * @return Operating-system identifier for the selected adapter.
     */
    OperatingSystem System() const noexcept override {
        return CurrentHost().watch_ ? OperatingSystem::WEAR_OS : OperatingSystem::ANDROID_OS;
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param capability Operation or permission to query.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(Capability capability) const override {
        switch (capability) {
        case Capability::SYSTEM_INFO:
        case Capability::MEMORY_INFO: return Availability::AVAILABLE;
        case Capability::OPEN_WEB_PAGE:
            return IntentAvailability(ViewAction, "https://example.invalid/", false);
        case Capability::OPEN_PATH: return QueryNativeFileOpen(FileOpenMode::DEFAULT_APPLICATION);
        default: return Backend::Query(capability);
        }
    }

    /**
     * @brief Checks the native service and falls back to the portable capability query.
     * @param page Native settings page requested by the caller.
     * @return Current service availability, including permission or support limits.
     */
    Availability Query(SettingsPage page) const override {
        const auto* action = SettingsAction(page);
        return action ? IntentAvailability(
                            action,
                            "",
                            (page == SettingsPage::THIS_APP ||
                             page == SettingsPage::WRITE_SYSTEM_SETTINGS))
                      : Availability::UNSUPPORTED;
    }

    /**
     * @brief Resolves the requested directory using the target’s filesystem conventions.
     * @param directory Directory kind or location to inspect.
     * @return The resolved absolute filesystem path or an error.
     */
    Result<Path> GetDirectory(Directory directory) const override {
        const bool home  = directory == Directory::HOME || directory == Directory::LOCAL_APP_DATA;
        const bool cache = directory == Directory::TEMPORARY || directory == Directory::CACHE;
        if (!home && !cache && directory != Directory::DATA &&
            directory != Directory::CONFIGURATION) {
            return Unsupported();
        }
        const auto     current = CurrentHost();
        const JniScope scope(current.vm_);
        auto*          env = scope.Local();
        if (!env) {
            return Unavailable("The Android host is not initialized");
        }
        const bool hasHomeMethod = home && current.home_;
        const auto bytes         = static_cast<jbyteArray>(
            hasHomeMethod
                ? env->CallStaticObjectMethod(current.provider_, current.home_, current.context_)
                : env->CallStaticObjectMethod(
                      current.provider_,
                      current.directory_,
                      current.context_,
                      static_cast<jboolean>(cache)));
        if (env->ExceptionCheck() || !bytes) {
            env->ExceptionClear();
            return Unavailable("The Android application directory is unavailable");
        }
        std::string native(env->GetArrayLength(bytes), '\0');
        env->GetByteArrayRegion(
            bytes, 0, static_cast<jsize>(native.size()), reinterpret_cast<jbyte*>(native.data()));
        if (env->ExceptionCheck() || native.find('\0') != native.npos) {
            env->ExceptionClear();
            return Unavailable("The Android directory path is unavailable");
        }
        auto path = Path(native);
        if (home && !hasHomeMethod && path.is_absolute()) {
            // The legacy bridge gives the internal files directory inside the same app container.
            path = path.parent_path();
            if (path == path.root_path()) {
                return Unavailable("The Android application home is unavailable");
            }
        }
        if (!path.is_absolute()) {
            return Unavailable("Android did not return an absolute directory path");
        }
        if (directory == Directory::CONFIGURATION) {
            path /= "config";
        }
        return path;
    }

    /**
     * @brief Reads the operating-system and processor snapshot from the target.
     * @return System information or an error obtaining it.
     */
    Result<SystemInfo> GetSystemInfo() const override {
        struct utsname kernel{};
        if (uname(&kernel) != 0) {
            return FileError({errno, std::generic_category()});
        }
        const auto cores = sysconf(_SC_NPROCESSORS_ONLN);
        SystemInfo result{
            System() == OperatingSystem::WEAR_OS ? "Wear OS" : "Android",
            Property("ro.build.version.release").value_or(kernel.release),
            kernel.machine,
            Property("ro.soc.model"),
            cores > 0 ? static_cast<unsigned int>(cores) : 0,
            std::nullopt};
        struct timespec uptime{};
        if (clock_gettime(CLOCK_BOOTTIME, &uptime) == 0) {
            result.uptime_ = std::chrono::seconds(uptime.tv_sec);
        }
        return result;
    }

    /**
     * @brief Reports the physical memory information available on this target.
     * @return Physical memory information or an error obtaining it.
     */
    Result<MemoryInfo> GetMemoryInfo() const override {
        auto result = ProcMemoryInfo();
        if (auto* error = std::get_if<Error>(&result)) {
            return PosixMemoryCapacity(std::move(*error));
        }
        return result;
    }

    /**
     * @brief Dispatches a supported settings destination through the native desktop or app.
     * @param page Native settings page requested by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenSettings(SettingsPage page) const override {
        const auto* action = SettingsAction(page);
        return action ? DispatchIntent(
                            action,
                            "",
                            (page == SettingsPage::THIS_APP ||
                             page == SettingsPage::WRITE_SYSTEM_SETTINGS),
                            false)
                      : ActionResult(Unsupported());
    }

private:

    /**
     * @brief Submits a validated URL through the target’s native open mechanism.
     * @param url Validated destination URL supplied by the caller.
     * @return Success if the requested operation was accepted, or an error describing why it
     * failed.
     */
    ActionResult OpenWebPageImpl(std::string_view url) const override {
        return DispatchIntent(ViewAction, AsciiUrl(url), false, false);
    }

    /**
     * @brief Opens an app-private file using Android's normal intent resolution.
     * @param path Existing absolute path supplied by the shared backend.
     * @param reveal Whether to locate the file in a file manager instead.
     * @return Submission success or a portable host or access error.
     */
    ActionResult OpenPathImpl(const Path& path, bool reveal) const override {
        return reveal ? ActionResult(Unsupported()) : DispatchFileOpen(&path, {});
    }
};

/**
 * @brief Maps the Android bridge error code to a portable system error.
 * @param code Error or result code reported by the native provider.
 * @return A portable error with the relevant category and diagnostic.
 */
Error AndroidStatusError(jlong code) {
    switch (code) {
    case 2:  return {ErrorCode::PERMISSION_DENIED, "Android system access is restricted"};
    case 3:  return Unsupported();
    default: return Unavailable("The Android system service is unavailable");
    }
}

/**
 * @brief Probes, reads or requests a launcher shortcut through the application host.
 * @param name Validated UTF-8 name, or an empty string for a read-only probe.
 * @param lookup Whether to read the current launcher records instead of requesting a shortcut.
 * @return Presence for a lookup, true for an accepted request or probe, or its failure.
 */
Result<bool> AndroidDesktopShortcut(std::string_view name, bool lookup) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "desktopShortcut", "(Landroid/content/Context;[BZ)I");
    if (!method) {
        env->ExceptionClear();
        return Unavailable("The installed Android host does not provide desktop shortcuts");
    }
    jbyteArray bytes = nullptr;
    if (!name.empty()) {
        bytes = env->NewByteArray(static_cast<jsize>(name.size()));
        if (bytes) {
            env->SetByteArrayRegion(
                bytes,
                0,
                static_cast<jsize>(name.size()),
                reinterpret_cast<const jbyte*>(name.data()));
        }
        if (!bytes || env->ExceptionCheck()) {
            env->ExceptionClear();
            return Error{ErrorCode::SYSTEM_ERROR, "Android could not encode the shortcut name"};
        }
    }
    const auto status = env->CallStaticIntMethod(
        current.provider_, method, current.context_, bytes, static_cast<jboolean>(lookup));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return Error{ErrorCode::SYSTEM_ERROR, "The Android launcher shortcut request failed"};
    }
    switch (status) {
    case 0: return true;
    case 1:
        return Unavailable(
            lookup ? "Android shortcut records are unavailable"
                   : "Android requires an available launcher and foreground app");
    case 4:  return Error{ErrorCode::CONFLICT, "The Android launcher already has this shortcut"};
    case 5:  return Error{ErrorCode::INVALID_ARGUMENT, "The Android launcher rejected the shortcut"};
    case 6:  return false;
    default: return AndroidStatusError(status);
    }
}

/**
 * @brief Identifies the Android Java device status query.
 */
enum class AndroidSensor : jint {
    TRASH,
    POWER,
    BLUETOOTH,
    AUDIO,
    WIFI,
    DISPLAY,
    API,
    CLIPBOARD,
    USB,
    AUDIO_DEVICES,
    BLUETOOTH_PRESENT,
};
/**
 * @brief Identifies the Android Java device control operation.
 */
enum class AndroidControl : jint {
    BLUETOOTH_ON,
    BLUETOOTH_OFF,
    BLUETOOTH_ACCESS,
    VOLUME,
    MUTE,
    BRIGHTNESS,
};

/**
 * @brief Calls the Java reader and validates the shape of its returned status record.
 * @param topic System status topic to inspect or observe.
 * @param fields Fixed field count after the operation status, or empty for an inventory.
 * @return The validated status fields or a Java bridge error.
 */
Result<std::vector<jlong>> AndroidSnapshot(AndroidSensor topic, std::optional<std::size_t> fields) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    auto method =
        env->GetStaticMethodID(current.provider_, "snapshot", "(Landroid/content/Context;I)[J");
    if (!method) {
        env->ExceptionClear();
        return Unavailable("The Android status bridge is unavailable");
    }
    auto values = static_cast<jlongArray>(env->CallStaticObjectMethod(
        current.provider_, method, current.context_, static_cast<jint>(topic)));
    if (env->ExceptionCheck() || !values) {
        env->ExceptionClear();
        return Unavailable("Unable to read Android system status");
    }
    const auto size = env->GetArrayLength(values);
    if (size <= 0 || size > 16384) {
        return Unavailable("Android returned an invalid status record size");
    }
    std::vector<jlong> result(size);
    env->GetLongArrayRegion(values, 0, size, result.data());
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return Unavailable("Unable to read Android system status fields");
    }
    if (result[0] != 0) {
        return AndroidStatusError(result[0]);
    }
    if (fields && result.size() != *fields + 1) {
        return Error{ErrorCode::SYSTEM_ERROR, "Android status bridge field mismatch"};
    }
    return result;
}

/**
 * @brief Reads non-content Android clipboard revision metadata.
 * @return Current revision or a host service error.
 */
Result<ClipboardStatus> AndroidClipboardStatus() {
    const auto result = AndroidSnapshot(AndroidSensor::CLIPBOARD, 1);
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    return ClipboardStatus{static_cast<std::uint64_t>(std::get<std::vector<jlong>>(result)[1])};
}

/**
 * @brief Reads an explicitly requested clipboard text packet from the Java clipboard service.
 * @return UTF-8 text, an empty optional when Android exposes no plain text, or an access error.
 */
Result<std::optional<std::string>> AndroidReadClipboard() {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method =
        env->GetStaticMethodID(current.provider_, "readClipboard", "(Landroid/content/Context;)[B");
    if (!method) {
        env->ExceptionClear();
        return Unavailable("The Android clipboard bridge is unavailable");
    }
    const auto response = static_cast<jbyteArray>(
        env->CallStaticObjectMethod(current.provider_, method, current.context_));
    if (env->ExceptionCheck() || !response) {
        env->ExceptionClear();
        return Unavailable("The Android clipboard is unavailable");
    }
    const auto size = env->GetArrayLength(response);
    if (size < 1 || size > static_cast<jsize>(kClipboardTextLimit + 1)) {
        return Unavailable("Android returned an invalid clipboard text packet");
    }
    jbyte status = 0;
    env->GetByteArrayRegion(response, 0, 1, &status);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return Unavailable("The Android clipboard could not be read");
    }
    if (status != 0) {
        return status == 4 ? Result<std::optional<std::string>>(std::nullopt)
                           : Result<std::optional<std::string>>(AndroidStatusError(status));
    }
    std::string text(size - 1, '\0');
    if (size > 1) {
        env->GetByteArrayRegion(response, 1, size - 1, reinterpret_cast<jbyte*>(text.data()));
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return Unavailable("The Android clipboard text could not be copied");
    }
    return std::optional<std::string>(std::move(text));
}

/**
 * @brief Sends validated UTF-8 text to the Android clipboard service.
 * @param text Validated and bounded clipboard contents.
 * @return Success when the Java service accepts the write, or an access error.
 */
ActionResult AndroidWriteClipboard(std::string_view text) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "writeClipboard", "(Landroid/content/Context;[B)I");
    if (!method) {
        env->ExceptionClear();
        return Unavailable("The Android clipboard bridge is unavailable");
    }
    const auto bytes = env->NewByteArray(static_cast<jsize>(text.size()));
    if (bytes && !text.empty()) {
        env->SetByteArrayRegion(
            bytes, 0, static_cast<jsize>(text.size()), reinterpret_cast<const jbyte*>(text.data()));
    }
    if (env->ExceptionCheck() || !bytes) {
        env->ExceptionClear();
        return Unavailable("Could not prepare the Android clipboard text");
    }
    const auto status =
        env->CallStaticIntMethod(current.provider_, method, current.context_, bytes);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return Unavailable("The Android clipboard write failed");
    }
    return status == 0 ? ActionResult(std::monostate{}) : ActionResult(AndroidStatusError(status));
}

/**
 * @brief Reads the variable-length USB descriptor inventory from the Java host.
 * @return Visible host-mode USB devices or a system service error.
 */
Result<UsbStatus> AndroidUsbStatus() {
    const auto result = AndroidSnapshot(AndroidSensor::USB, std::nullopt);
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& values = std::get<std::vector<jlong>>(result);
    if ((values.size() - 1) % 3 != 0) {
        return Unavailable("Android returned an invalid USB inventory");
    }
    UsbStatus snapshot;
    for (std::size_t index = 1; index < values.size(); index += 3) {
        const auto vendor  = values[index + 1];
        const auto product = values[index + 2];
        if (vendor >= 0 && vendor <= 65535 && product >= 0 && product <= 65535) {
            snapshot.devices_.push_back(
                {std::to_string(values[index]),
                 static_cast<std::uint16_t>(vendor),
                 static_cast<std::uint16_t>(product)});
        }
    }
    return snapshot;
}

/**
 * @brief Reads connected Android headphone and microphone endpoints.
 * @return Audio endpoint inventory or a host service error.
 */
Result<AudioDevicesStatus> AndroidAudioDevices() {
    const auto result = AndroidSnapshot(AndroidSensor::AUDIO_DEVICES, std::nullopt);
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& values = std::get<std::vector<jlong>>(result);
    if ((values.size() - 1) % 3 != 0) {
        return Unavailable("Android returned an invalid audio endpoint inventory");
    }
    AudioDevicesStatus snapshot;
    for (std::size_t index = 1; index < values.size(); index += 3) {
        const bool microphone = values[index + 1] == 1;
        const bool speaker = values[index + 1] == 2;
        snapshot.devices_.push_back(
            {.id_        = std::to_string(values[index]) + (microphone ? ":in" : ":out"),
             .kind_      = microphone ? AudioDeviceKind::MICROPHONE
                                      : speaker ? AudioDeviceKind::SPEAKER : AudioDeviceKind::HEADPHONES,
             .connected_ = true,
             .active_    = std::nullopt,
             .built_in_  = values[index + 2] == 1});
    }
    return snapshot;
}

/**
 * @brief Copies and validates a status-prefixed array of UTF-8 inventory fields.
 * @param env JNI environment holding a local frame.
 * @param rows Java byte arrays owned by that frame.
 * @return Decoded fields or a bridge or service error.
 */
Result<std::vector<std::string>> DecodeAndroidInventory(JNIEnv* env, jobjectArray rows) {
    if (!rows || env->ExceptionCheck()) {
        env->ExceptionClear();
        return Unavailable("Could not read the Android device inventory");
    }
    const auto count = env->GetArrayLength(rows);
    if (count < 1 || count > 16384) {
        return Unavailable("Invalid Android device inventory size");
    }
    std::vector<std::string> fields;
    fields.reserve(count);
    for (jsize index = 0; index < count; ++index) {
        const auto row = static_cast<jbyteArray>(env->GetObjectArrayElement(rows, index));
        if (!row || env->ExceptionCheck()) {
            env->ExceptionClear();
            return Unavailable("Missing Android device inventory field");
        }
        const auto  length = env->GetArrayLength(row);
        std::string value(length, char{});
        env->GetByteArrayRegion(row, 0, length, reinterpret_cast<jbyte*>(value.data()));
        env->DeleteLocalRef(row);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return Unavailable("Invalid Android device inventory field");
        }
        fields.push_back(std::move(value));
    }
    if (fields.front() != "0") {
        return AndroidStatusError(fields.front() == "2" ? 2 : 1);
    }
    fields.erase(fields.begin());
    return fields;
}

/**
 * @brief Reads the selected input method component through the application's JNI host.
 * @return Current input method identity or a bridge or permission error.
 */
Result<InputMethodStatus> AndroidInputMethod() {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "inputMethod", "(Landroid/content/Context;)[[B");
    if (!method) {
        env->ExceptionClear();
        return Unsupported();
    }
    auto result = DecodeAndroidInventory(env, static_cast<jobjectArray>(env->CallStaticObjectMethod(
        current.provider_, method, current.context_)));
    if (auto* fields = std::get_if<std::vector<std::string>>(&result)) {
        if (fields->size() == 1 && !fields->front().empty()) {
            return InputMethodStatus{.id_ = std::move(fields->front())};
        }
        return Unavailable("The Android host returned an invalid input method identifier");
    }
    return std::get<Error>(std::move(result));
}

/**
 * @brief Reads UTF-8 hardware inventory fields supplied by the initialized JNI host.
 * @param cameras True to read cameras, false to read attached input devices.
 * @return Validated fields or a bridge or service error.
 */
Result<std::vector<std::string>> AndroidHardwareInventory(bool cameras) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "hardwareInventory", "(Landroid/content/Context;Z)[[B");
    if (!method) {
        env->ExceptionClear();
        return Unsupported();
    }
    const auto rows = static_cast<jobjectArray>(env->CallStaticObjectMethod(
        current.provider_, method, current.context_, static_cast<jboolean>(cameras)));
    return DecodeAndroidInventory(env, rows);
}

/**
 * @brief Reads camera IDs through Android CameraManager.
 * @return Application-visible cameras or a provider error.
 */
Result<CameraStatus> AndroidCameras() {
    auto result = AndroidHardwareInventory(true);
    if (auto* ids = std::get_if<std::vector<std::string>>(&result)) {
        return CameraStatus{std::move(*ids)};
    }
    return std::get<Error>(std::move(result));
}

/**
 * @brief Reads physical input devices exposed by Android InputManager.
 * @return Device roles, names and identities, or an Android service error.
 */
Result<InputDevicesStatus> AndroidInputDevices() {
    auto result = AndroidHardwareInventory(false);
    auto* fields = std::get_if<std::vector<std::string>>(&result);
    if (!fields) {
        return std::get<Error>(std::move(result));
    }
    if (fields->size() % 3 != 0) {
        return Unavailable("Invalid Android input device inventory");
    }
    InputDevicesStatus snapshot{
        .supported_kinds_ = {InputDeviceKind::KEYBOARD, InputDeviceKind::MOUSE,
                             InputDeviceKind::TOUCHPAD, InputDeviceKind::GAMEPAD}};
    for (std::size_t index = 0; index < fields->size(); index += 3) {
        const auto& kind = (*fields)[index + 2];
        if (kind.size() != 1 || kind[0] < '0' || kind[0] > '3') {
            return Unavailable("Invalid Android input device role");
        }
        snapshot.devices_.push_back(
            {std::move((*fields)[index]), std::move((*fields)[index + 1]),
             snapshot.supported_kinds_[kind[0] - '0']});
    }
    return snapshot;
}

/**
 * @brief Parses an optional unsigned numeric field reported by the Java inventory.
 * @param text Decimal field, possibly empty if Android did not supply the value.
 * @return Parsed number or an empty value.
 */
std::optional<std::uint32_t> ReadInventoryNumber(std::string_view text) {
    std::uint32_t number = 0;
    const auto    result = std::from_chars(text.data(), text.data() + text.size(), number);
    if (result.ec == std::errc{} && result.ptr == text.data() + text.size()) {
        return number;
    }
    return std::nullopt;
}

/**
 * @brief Decodes a nullable Android interface state flag.
 * @param field Encoded true, false or absent field.
 * @return System-provided flag, if known.
 */
std::optional<bool> ReadInventoryFlag(std::string_view field) {
    return field == "0" || field == "1" ? std::optional(field == "1") : std::nullopt;
}

/**
 * @brief Reads the app-visible Android network interface and local address inventory.
 * @return Interfaces and their assignments or a system or host bridge error.
 */
Result<NetworkInterfacesStatus> AndroidNetworkInterfaces() {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method =
        env->GetStaticMethodID(current.provider_, "networkInterfaceInventory", "()[[B");
    if (!method) {
        env->ExceptionClear();
        return Unsupported();
    }
    auto result = DecodeAndroidInventory(
        env, static_cast<jobjectArray>(env->CallStaticObjectMethod(current.provider_, method)));
    auto* fields = std::get_if<std::vector<std::string>>(&result);
    if (!fields) {
        return std::get<Error>(std::move(result));
    }
    constexpr std::size_t   kHeaderFields  = 7;
    constexpr std::size_t   kAddressFields = 4;
    NetworkInterfacesStatus snapshot;
    std::size_t             offset = 0;
    while (offset < fields->size()) {
        if (fields->size() - offset < kHeaderFields || (*fields)[offset].empty()) {
            return Unavailable("Invalid Android network interface record");
        }
        const auto count = ReadInventoryNumber((*fields)[offset + 6]);
        if (!count || *count > (fields->size() - offset - kHeaderFields) / kAddressFields) {
            return Unavailable("Invalid Android network interface address count");
        }
        auto&            mac = (*fields)[offset + 3];
        NetworkInterface entry{
            .id_          = std::move((*fields)[offset]),
            .name_        = std::move((*fields)[offset + 1]),
            .index_       = ReadInventoryNumber((*fields)[offset + 2]),
            .mac_address_ = mac.empty() ? std::nullopt : std::optional(std::move(mac)),
            .up_          = ReadInventoryFlag((*fields)[offset + 4]),
            .loopback_    = ReadInventoryFlag((*fields)[offset + 5])};
        offset += kHeaderFields;
        for (std::uint32_t i = 0; i < *count; ++i, offset += kAddressFields) {
            const auto& family = (*fields)[offset];
            const auto  prefix = ReadInventoryNumber((*fields)[offset + 2]);
            if ((family != "4" && family != "6") || (*fields)[offset + 1].empty() ||
                (prefix && *prefix > (family == "4" ? 32u : 128u))) {
                return Unavailable("Invalid Android IP address record");
            }
            entry.addresses_.push_back(
                {.family_  = family == "4" ? IpAddressFamily::IPV4 : IpAddressFamily::IPV6,
                 .address_ = std::move((*fields)[offset + 1]),
                 .prefix_length_ =
                     prefix ? std::optional(static_cast<std::uint8_t>(*prefix)) : std::nullopt,
                 .scope_id_ = ReadInventoryNumber((*fields)[offset + 3])});
        }
        snapshot.interfaces_.push_back(std::move(entry));
    }
    return snapshot;
}

/**
 * @brief Validates the Java result after requesting a native status control.
 * @param operation Provider operation to dispatch.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 * @param value Requested boolean state or percentage encoded for the Java operation.
 */
ActionResult RunAndroidControl(AndroidControl operation, int value = 0) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    auto method =
        env->GetStaticMethodID(current.provider_, "control", "(Landroid/content/Context;II)I");
    if (!method) {
        env->ExceptionClear();
        return Unavailable("The Android control bridge is unavailable");
    }
    const auto status = env->CallStaticIntMethod(
        current.provider_,
        method,
        current.context_,
        static_cast<jint>(operation),
        static_cast<jint>(value));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return Unavailable("The Android control request failed");
    }
    return status == 0 ? ActionResult(std::monostate{}) : ActionResult(AndroidStatusError(status));
}

/**
 * @brief Decodes a tri-state Android status field.
 * @return Decoded boolean value, absent when the host reports unknown.
 * @param value Tri-state value returned by the Android status bridge.
 */
std::optional<bool> AndroidBoolean(jlong value) {
    return value == 0 || value == 1 ? std::optional<bool>(value != 0) : std::nullopt;
}

/**
 * @brief Decodes the media trash visible to the application.
 * @return Trash status for the visible scope or an error obtaining it.
 */
Result<TrashStatus> AndroidTrashStatus() {
    auto result = AndroidSnapshot(AndroidSensor::TRASH, 1);
    if (auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto count = static_cast<std::uint64_t>(std::get<std::vector<jlong>>(result)[1]);
    return TrashStatus{
        count ? TrashState::NON_EMPTY : TrashState::EMPTY,
        TrashScope::VISIBLE_MEDIA,
        count,
        std::nullopt};
}

/**
 * @brief Decodes battery, external supply and power saver information.
 * @return The battery and power snapshot or the provider error.
 */
Result<PowerStatus> AndroidPowerStatus() {
    auto result = AndroidSnapshot(AndroidSensor::POWER, 5);
    if (auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& data = std::get<std::vector<jlong>>(result);
    PowerStatus power;
    power.battery_present_ = AndroidBoolean(data[1]);
    if (data[2] >= 0 && data[2] <= 100) {
        power.battery_percent_ = static_cast<int>(data[2]);
    }
    if (data[3] >= 0) {
        power.external_power_ = data[3] != 0;
    }
    switch (data[3]) {
    case 0:  power.source_ = PowerSource::BATTERY; break;
    case 1:  power.source_ = PowerSource::AC; break;
    case 2:  power.source_ = PowerSource::USB; break;
    case 4:  power.source_ = PowerSource::WIRELESS; break;
    case 8:  power.source_ = PowerSource::OTHER; break;
    default: break;
    }
    switch (data[4]) {
    case 2:  power.charging_ = ChargeState::CHARGING; break;
    case 3:  power.charging_ = ChargeState::DISCHARGING; break;
    case 4:  power.charging_ = ChargeState::NOT_CHARGING; break;
    case 5:  power.charging_ = ChargeState::FULL; break;
    default: break;
    }
    power.battery_saver_ = AndroidBoolean(data[5]);
    return power;
}

/**
 * @brief Reads the Bluetooth adapter state returned by the Java host.
 * @return Bluetooth status or an error obtaining it.
 */
Result<BluetoothStatus> AndroidBluetoothStatus() {
    auto result = AndroidSnapshot(AndroidSensor::BLUETOOTH, 1);
    if (auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    BluetoothStatus bluetooth;
    switch (std::get<std::vector<jlong>>(result)[1]) {
    case -2: bluetooth.state_ = BluetoothState::NOT_PRESENT; break;
    case -1: bluetooth.state_ = BluetoothState::UNAVAILABLE; break;
    case 10: bluetooth.state_ = BluetoothState::OFF; break;
    case 11: bluetooth.state_ = BluetoothState::TURNING_ON; break;
    case 12: bluetooth.state_ = BluetoothState::ON; break;
    case 13: bluetooth.state_ = BluetoothState::TURNING_OFF; break;
    default: break;
    }
    return bluetooth;
}

/**
 * @brief Checks the Android system feature independently of switch or runtime permission state.
 * @return Adapter presence or an error from the host bridge.
 */
Result<bool> AndroidHasBluetooth() {
    auto result = AndroidSnapshot(AndroidSensor::BLUETOOTH_PRESENT, 1);
    if (auto* error = std::get_if<Error>(&result)) {
        if (error->code_ != ErrorCode::UNSUPPORTED) {
            return std::move(*error);
        }
        // Older host packages predate the hardware-only selector.
        auto status = AndroidBluetoothStatus();
        if (auto* failure = std::get_if<Error>(&status)) {
            return std::move(*failure);
        }
        const auto state = std::get<BluetoothStatus>(status).state_;
        if (state == BluetoothState::UNAVAILABLE || state == BluetoothState::UNKNOWN) {
            return Unavailable("Android did not report an available Bluetooth adapter");
        }
        return state != BluetoothState::NOT_PRESENT;
    }
    return std::get<std::vector<jlong>>(result)[1] == 1;
}

/**
 * @brief Reads stream volume and mute data from the Android media service.
 * @return Output audio state or an error obtaining it.
 */
Result<AudioStatus> AndroidAudioStatus() {
    auto result = AndroidSnapshot(AndroidSensor::AUDIO, 3);
    if (auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& data = std::get<std::vector<jlong>>(result);
    AudioStatus audio;
    if (data[1] >= 0 && data[1] <= 100) {
        audio.volume_percent_ = static_cast<int>(data[1]);
    }
    audio.muted_ = AndroidBoolean(data[2]);
    return audio;
}

/**
 * @brief Reads locally visible Wi-Fi link status and signal data.
 * @return Local Wi-Fi link information or an error obtaining it.
 */
Result<WifiStatus> AndroidWifiStatus() {
    auto result = AndroidSnapshot(AndroidSensor::WIFI, 5);
    if (auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& data = std::get<std::vector<jlong>>(result);
    WifiStatus  wifi;
    wifi.enabled_   = AndroidBoolean(data[1]);
    wifi.connected_ = AndroidBoolean(data[2]);
    if (wifi.connected_ == true && data[3] >= -126 && data[3] < 0) {
        wifi.rssi_dbm_ = static_cast<int>(data[3]);
    }
    if (data[4] > 0) {
        wifi.frequency_mhz_ = static_cast<int>(data[4]);
    }
    if (data[5] >= 0) {
        wifi.tx_rate_mbps_ = static_cast<double>(data[5]);
    }
    return wifi;
}

/**
 * @brief Reads the screen brightness value and whether settings writes are allowed.
 * @return Display state or an error obtaining it.
 */
Result<DisplayStatus> AndroidDisplayStatus() {
    auto result = AndroidSnapshot(AndroidSensor::DISPLAY, 2);
    if (auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    const auto& data = std::get<std::vector<jlong>>(result);
    return DisplayStatus{ValidPercent(data[1]), std::nullopt, false};
}

/**
 * @brief Checks platform level and access for the selected system control.
 * @param control Native system control to check or invoke.
 * @return Current service availability, including permission or support limits.
 */
Availability AndroidSystemControl(SystemControl control) {
    switch (control) {
    case SystemControl::CLIPBOARD_TEXT:
    case SystemControl::REQUEST_POINTER_ACCESS: return Availability::UNSUPPORTED;
    case SystemControl::REQUEST_BLUETOOTH_ACCESS:
        return CurrentHost().context_ ? Availability::AVAILABLE : Availability::UNAVAILABLE;
    case SystemControl::ENABLE_BLUETOOTH:
    case SystemControl::DISABLE_BLUETOOTH: {
        if (control == SystemControl::DISABLE_BLUETOOTH) {
            const auto api = AndroidSnapshot(AndroidSensor::API, 1);
            if (const auto* error = std::get_if<Error>(&api)) {
                return ErrorAvailability(*error);
            }
            if (std::get<std::vector<jlong>>(api)[1] >= 33) {
                return Availability::UNSUPPORTED;
            }
        }
        const auto result = AndroidBluetoothStatus();
        if (const auto* error = std::get_if<Error>(&result)) {
            return ErrorAvailability(*error);
        }
        const auto state = std::get<BluetoothStatus>(result).state_;
        if (state == BluetoothState::UNAVAILABLE || state == BluetoothState::NOT_PRESENT) {
            return Availability::UNAVAILABLE;
        }
        return control == SystemControl::ENABLE_BLUETOOTH ? Availability::AUTHORIZATION_REQUIRED
                                                          : Availability::AVAILABLE;
    }
    case SystemControl::OUTPUT_VOLUME:
    case SystemControl::OUTPUT_MUTE:   {
        const auto result = AndroidSnapshot(AndroidSensor::AUDIO, 3);
        if (const auto* error = std::get_if<Error>(&result)) {
            return ErrorAvailability(*error);
        }
        const auto& fields = std::get<std::vector<jlong>>(result);
        return fields[3] == 0 ||
                       (control == SystemControl::OUTPUT_MUTE && !AndroidBoolean(fields[2]))
                   ? Availability::UNSUPPORTED
                   : Availability::AVAILABLE;
    }
    case SystemControl::BRIGHTNESS: {
        const auto result = AndroidSnapshot(AndroidSensor::DISPLAY, 2);
        if (const auto* error = std::get_if<Error>(&result)) {
            return ErrorAvailability(*error);
        }
        return std::get<std::vector<jlong>>(result)[2] == 1 ? Availability::AVAILABLE
                                                            : Availability::AUTHORIZATION_REQUIRED;
    }
    }
    return Availability::UNSUPPORTED;
}

/**
 * @brief Selects the appropriate Android Bluetooth power request.
 * @param enabled Whether the requested setting should be enabled.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidSetBluetooth(bool enabled) {
    return RunAndroidControl(
        enabled ? AndroidControl::BLUETOOTH_ON : AndroidControl::BLUETOOTH_OFF);
}

/**
 * @brief Requests Android Bluetooth permission through the host application.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidRequestBluetooth() {
    return RunAndroidControl(AndroidControl::BLUETOOTH_ACCESS);
}

/**
 * @brief Applies a validated percentage to the Android media stream.
 * @param percent Requested level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidSetVolume(int percent) {
    return RunAndroidControl(AndroidControl::VOLUME, percent);
}

/**
 * @brief Applies the mute request to the Android media stream.
 * @param muted Whether the output should be muted.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidSetMute(bool muted) {
    return RunAndroidControl(AndroidControl::MUTE, muted);
}

/**
 * @brief Writes the system brightness setting through the host.
 * @param percent Requested level in the inclusive range 0 through 100.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidSetBrightness(int percent) {
    return RunAndroidControl(AndroidControl::BRIGHTNESS, percent);
}

/**
 * @brief Converts a pending Java scheduling exception into a portable error.
 * @param env JNI environment borrowed from the attached thread.
 * @return A portable error with the relevant category and diagnostic.
 */
Error AndroidScheduleException(JNIEnv* env) {
    const auto exception = env->ExceptionOccurred();
    env->ExceptionClear();
    if (exception) {
        const auto security = env->FindClass("java/lang/SecurityException");
        if (security && env->IsInstanceOf(exception, security)) {
            return {
                ErrorCode::PERMISSION_DENIED, "Enable this capability in Android app permissions"};
        }
        env->ExceptionClear();
    }
    return Unavailable("The Android scheduling service could not complete the request");
}

/**
 * @brief Copies scheduling arguments into a Java string array.
 * @param env JNI environment borrowed from the attached thread.
 * @return JNI local reference to the encoded arguments, or null if allocation failed.
 */
jobjectArray AndroidStringFields(JNIEnv* env, const std::vector<std::string_view>& fields) {
    const auto array_class = env->FindClass("[B");
    if (!array_class) {
        return nullptr;
    }
    const auto size  = static_cast<jsize>(fields.size());
    const auto array = env->NewObjectArray(size, array_class, nullptr);
    if (!array) {
        return nullptr;
    }
    for (jsize i = 0; i < size; ++i) {
        const auto field = fields[i];
        if (field.size() > static_cast<std::size_t>(std::numeric_limits<jsize>::max())) {
            return nullptr;
        }
        const auto length = static_cast<jsize>(field.size());
        const auto bytes  = env->NewByteArray(length);
        if (!bytes) {
            return nullptr;
        }
        if (length > 0) {
            env->SetByteArrayRegion(bytes, 0, length, reinterpret_cast<const jbyte*>(field.data()));
        }
        if (!env->ExceptionCheck()) {
            env->SetObjectArrayElement(array, i, bytes);
        }
        env->DeleteLocalRef(bytes);
        if (env->ExceptionCheck()) {
            return nullptr;
        }
    }
    return array;
}

/**
 * @brief Identifies the Android Java calendar request.
 */
enum class CalendarOperation : jint {
    CALENDARS,
    EVENTS,
    ADD_EVENT,
};

/**
 * @brief Fetches and copies a scheduling record from the Android host.
 * @param operation Provider operation to dispatch.
 * @param start Starting boundary of the absolute time window.
 * @param end Ending boundary of the window or range.
 * @param alarm Offset in minutes before the calendar event.
 * @return The copied provider fields or a Java bridge error.
 */
Result<std::vector<std::string>> AndroidScheduleData(
    CalendarOperation                    operation,
    jlong                                start  = 0,
    jlong                                end    = 0,
    const std::vector<std::string_view>& fields = {},
    jlong                                alarm  = -1) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "scheduleData", "(Landroid/content/Context;IJJ[[BJ)[[B");
    if (!method) {
        return AndroidScheduleException(env);
    }
    jobjectArray arguments = nullptr;
    if (!fields.empty()) {
        arguments = AndroidStringFields(env, fields);
        if (!arguments) {
            return AndroidScheduleException(env);
        }
    }
    const auto rows = static_cast<jobjectArray>(env->CallStaticObjectMethod(
        current.provider_,
        method,
        current.context_,
        static_cast<jint>(operation),
        start,
        end,
        arguments,
        alarm));
    if (env->ExceptionCheck() || !rows) {
        return AndroidScheduleException(env);
    }
    const auto               size = env->GetArrayLength(rows);
    std::vector<std::string> output;
    output.reserve(size);
    for (jsize i = 0; i < size; ++i) {
        const auto bytes = static_cast<jbyteArray>(env->GetObjectArrayElement(rows, i));
        if (env->ExceptionCheck() || !bytes) {
            return AndroidScheduleException(env);
        }
        std::string value(env->GetArrayLength(bytes), '\0');
        env->GetByteArrayRegion(
            bytes, 0, static_cast<jsize>(value.size()), reinterpret_cast<jbyte*>(value.data()));
        env->DeleteLocalRef(bytes);
        if (env->ExceptionCheck()) {
            return AndroidScheduleException(env);
        }
        output.push_back(std::move(value));
    }
    return output;
}

/**
 * @brief Checks the scheduling permission and native provider exposed by the host.
 * @param capability Operation or permission to query.
 * @return Current service availability, including permission or support limits.
 */
Availability AndroidScheduleCapability(ScheduleCapability capability) {
    if (capability == ScheduleCapability::SYSTEM_REMINDER) {
        return Availability::UNSUPPORTED;
    }
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Availability::UNAVAILABLE;
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "scheduleAccess", "(Landroid/content/Context;I)I");
    if (!method) {
        return ErrorAvailability(AndroidScheduleException(env));
    }
    const auto status = env->CallStaticIntMethod(
        current.provider_, method, current.context_, static_cast<jint>(capability));
    if (env->ExceptionCheck()) {
        return ErrorAvailability(AndroidScheduleException(env));
    }
    return status == 0 ? Availability::AVAILABLE : ErrorAvailability(AndroidStatusError(status));
}

/**
 * @brief Reports permission already granted by the host or its required settings flow.
 * @param capability Operation or permission to query.
 * @param completion Callback that receives the native operation outcome.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidRequestScheduleAccess(
    ScheduleCapability capability,
    ScheduleCompletion completion) {
    switch (AndroidScheduleCapability(capability)) {
    case Availability::AVAILABLE:
        NotifyScheduleCompletion(completion, std::monostate{});
        return std::monostate{};
    case Availability::AUTHORIZATION_REQUIRED:
        return Error{ErrorCode::PERMISSION_DENIED, "Grant access through OpenSettings(ThisApp)"};
    case Availability::UNSUPPORTED: return Unsupported();
    default:                        return Unavailable("The Android scheduling service is unavailable");
    }
}

/**
 * @brief Decodes the authorized calendars reported by CalendarContract.
 * @return The visible calendar list or a scheduling error.
 */
Result<std::vector<CalendarInfo>> AndroidCalendars() {
    auto result = AndroidScheduleData(CalendarOperation::CALENDARS);
    if (auto* error = std::get_if<Error>(&result)) {
        return std::move(*error);
    }
    auto& fields = std::get<std::vector<std::string>>(result);
    if (fields.size() % 3 != 0) {
        return Error{ErrorCode::SYSTEM_ERROR, "The Android calendar record is incomplete"};
    }
    std::vector<CalendarInfo> calendars;
    for (std::size_t i = 0; i < fields.size(); i += 3) {
        calendars.push_back({std::move(fields[i]), std::move(fields[i + 1]), fields[i + 2] == "1"});
    }
    return calendars;
}

/**
 * @brief Converts a provider timestamp into an absolute system-clock instant.
 * @return Decoded absolute time, absent when the provider value is invalid.
 */
std::optional<ScheduleTime> ParseAndroidTime(std::string_view value) {
    const auto limit =
        std::chrono::duration_cast<std::chrono::milliseconds>(ScheduleTime::duration::max())
            .count();
    std::int64_t time   = 0;
    const auto   result = std::from_chars(value.data(), value.data() + value.size(), time);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size() || time > limit ||
        time < -limit) {
        return std::nullopt;
    }
    return ScheduleTime(
        std::chrono::duration_cast<ScheduleTime::duration>(std::chrono::milliseconds(time)));
}

/**
 * @brief Converts an absolute schedule instant into Android epoch milliseconds.
 * @return Equivalent epoch time in milliseconds.
 */
jlong AndroidTime(ScheduleTime time) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
}

/**
 * @brief Decodes the event rows for the requested calendar interval.
 * @param start Starting boundary of the absolute time window.
 * @param end Ending boundary of the window or range.
 * @return The events returned by the calendar provider or an error.
 */
Result<std::vector<CalendarEvent>> AndroidEvents(ScheduleTime start, ScheduleTime end) {
    auto result =
        AndroidScheduleData(CalendarOperation::EVENTS, AndroidTime(start), AndroidTime(end));
    if (auto* error = std::get_if<Error>(&result)) {
        return std::move(*error);
    }
    auto& fields = std::get<std::vector<std::string>>(result);
    if (fields.size() % 6 != 0) {
        return Error{ErrorCode::SYSTEM_ERROR, "The Android event record is incomplete"};
    }
    std::vector<CalendarEvent> events;
    for (std::size_t i = 0; i < fields.size(); i += 6) {
        const auto begin  = ParseAndroidTime(fields[i + 2]);
        const auto finish = ParseAndroidTime(fields[i + 3]);
        if (!begin || !finish) {
            return Error{ErrorCode::SYSTEM_ERROR, "The Android event dates are invalid"};
        }
        events.push_back(
            {std::move(fields[i + 1]),
             *begin,
             *finish,
             std::move(fields[i + 4]),
             std::move(fields[i + 5]),
             std::nullopt,
             std::move(fields[i])});
    }
    return events;
}

/**
 * @brief Writes a calendar event through the Android CalendarContract bridge.
 * @param event Event data supplied by the backend or operating system.
 * @return The calendar provider’s event identifier or a bridge error.
 */
Result<std::string> AndroidAddEvent(const CalendarEvent& event) {
    auto result = AndroidScheduleData(
        CalendarOperation::ADD_EVENT,
        AndroidTime(event.start_),
        AndroidTime(event.end_),
        {event.title_,
         event.notes_,
         event.calendar_id_ ? std::string_view(*event.calendar_id_) : std::string_view{}},
        event.alarm_before_ ? event.alarm_before_->count() : -1);
    if (auto* error = std::get_if<Error>(&result)) {
        return std::move(*error);
    }
    auto& fields = std::get<std::vector<std::string>>(result);
    if (fields.size() != 1 || fields.front().empty()) {
        return Unavailable("Android did not return a calendar event identifier");
    }
    return std::move(fields.front());
}

/**
 * @brief Submits serialized alarm data to the Android host.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidLocalReminder(jlong time, const std::vector<std::string_view>& fields) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return Unavailable("The Android host is not initialized");
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "localReminder", "(Landroid/content/Context;J[[B)I");
    if (!method) {
        return AndroidScheduleException(env);
    }
    const auto arguments = AndroidStringFields(env, fields);
    if (!arguments) {
        return AndroidScheduleException(env);
    }
    const auto status =
        env->CallStaticIntMethod(current.provider_, method, current.context_, time, arguments);
    if (env->ExceptionCheck()) {
        return AndroidScheduleException(env);
    }
    return status == 0 ? ActionResult(std::monostate{}) : ActionResult(AndroidStatusError(status));
}

/**
 * @brief Submits a local reminder and reports host acceptance on success.
 * @param reminder Reminder description and requested scheduling time.
 * @param completion Callback that receives the native operation outcome.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidScheduleReminder(const LocalReminder& reminder, ScheduleCompletion completion) {
    auto result = AndroidLocalReminder(
        AndroidTime(reminder.time_), {reminder.id_, reminder.title_, reminder.text_});
    if (auto* error = std::get_if<Error>(&result)) {
        return std::move(*error);
    }
    NotifyScheduleCompletion(completion, std::monostate{});
    return std::monostate{};
}

/**
 * @brief Cancels the scheduled alarm identified by the application.
 * @param id Application or provider identifier for the resource.
 * @return Success if the requested operation was accepted, or an error describing why it failed.
 */
ActionResult AndroidCancelReminder(std::string_view id) {
    return AndroidLocalReminder(0, {id});
}

/**
 * @brief Adds the Java runtime time-zone identifier to the POSIX clock snapshot.
 * @param clock Clock snapshot to receive the Android time-zone identifier.
 */
void AndroidClockStatus(ClockStatus& clock) {
    PosixClockStatus(clock);
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return;
    }
    const auto method = env->GetStaticMethodID(current.provider_, "timeZone", "()[B");
    if (!method) {
        env->ExceptionClear();
        return;
    }
    const auto bytes =
        static_cast<jbyteArray>(env->CallStaticObjectMethod(current.provider_, method));
    if (env->ExceptionCheck() || !bytes) {
        env->ExceptionClear();
        return;
    }
    std::string zone(env->GetArrayLength(bytes), '\0');
    env->GetByteArrayRegion(
        bytes, 0, static_cast<jsize>(zone.size()), reinterpret_cast<jbyte*>(zone.data()));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    } else if (!zone.empty()) {
        clock.time_zone_ = std::move(zone);
    }
}

/**
 * @brief Reports access to calendars and distinguishes unsupported reminder stores.
 * @return The calendar access snapshot or a provider error.
 */
Result<CalendarStatus> AndroidCalendarStatus() {
    return CalendarStatus{
        AndroidScheduleCapability(ScheduleCapability::READ_CALENDAR), Availability::UNSUPPORTED};
}

/**
 * @brief Releases the Java observer lease before its native listener is destroyed.
 * @param host Current Android application and JNI bridge references.
 * @param topic System status topic to inspect or observe.
 */
void StopAndroidObserver(const AndroidHost& host, StatusTopic topic) {
    const JniScope scope(host.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return;
    }
    const auto method = env->GetStaticMethodID(host.provider_, "stopStatusObserver", "(I)V");
    if (method) {
        env->CallStaticVoidMethod(host.provider_, method, static_cast<jint>(topic));
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
    }
}

/**
 * @brief Identifies topics that can receive host notifications when JNI is initialized.
 * @param topic System status topic to inspect or observe.
 * @return The preferred event source before native registration.
 */
ObservationSource AndroidObservationSource(StatusTopic topic) {
    if (!CurrentHost().context_) {
        return ObservationSource::SAMPLED;
    }
    switch (topic) {
    case StatusTopic::TRASH:
    case StatusTopic::POWER:
    case StatusTopic::CLOCK:
    case StatusTopic::BLUETOOTH:
    case StatusTopic::AUDIO:
    case StatusTopic::WIFI:
    case StatusTopic::DISPLAY:
    case StatusTopic::CLIPBOARD:
    case StatusTopic::USB:
    case StatusTopic::AUDIO_DEVICES:
    case StatusTopic::CAMERAS:
    case StatusTopic::INPUT_DEVICES:
    case StatusTopic::NETWORK_INTERFACES:
    case StatusTopic::INPUT_METHOD:
    case StatusTopic::CALENDAR:      return ObservationSource::NATIVE_AND_SAMPLED;
    case StatusTopic::POINTER:       return ObservationSource::SAMPLED;
    }
    return ObservationSource::SAMPLED;
}

/**
 * @brief Detects unsupported OS versions and missing hardware before starting a subscription.
 * @param topic Status topic to inspect.
 * @return False only when the Java host identifies an absent capability.
 */
bool AndroidSupportsStatus(StatusTopic topic) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        // An uninitialized host is an availability issue and may subsequently attach.
        return true;
    }
    if ((topic == StatusTopic::CAMERAS || topic == StatusTopic::INPUT_DEVICES) &&
        !env->GetStaticMethodID(
            current.provider_, "hardwareInventory", "(Landroid/content/Context;Z)[[B")) {
        env->ExceptionClear();
        return false;
    }
    if (topic == StatusTopic::NETWORK_INTERFACES &&
        !env->GetStaticMethodID(current.provider_, "networkInterfaceInventory", "()[[B")) {
        env->ExceptionClear();
        return false;
    }
    if (topic == StatusTopic::INPUT_METHOD && !env->GetStaticMethodID(
            current.provider_, "inputMethod", "(Landroid/content/Context;)[[B")) {
        env->ExceptionClear();
        return false;
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "supportsStatus", "(Landroid/content/Context;I)Z");
    if (!method) {
        env->ExceptionClear();
        return true;
    }
    const auto supported = env->CallStaticBooleanMethod(
        current.provider_, method, current.context_, static_cast<jint>(topic));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        return true;
    }
    return supported == JNI_TRUE;
}

/**
 * @brief Starts the matching Java observer and retains its native notification listener.
 * @param topic System status topic to inspect or observe.
 * @param signal Callback that wakes the owning event worker.
 * @return Native registration with its owning lifetime token, or an empty token.
 */
NativeObservation AndroidObserve(StatusTopic topic, SignalStatus signal) {
    const auto     current = CurrentHost();
    const JniScope scope(current.vm_);
    auto*          env = scope.Local();
    if (!env) {
        return {};
    }
    const auto method = env->GetStaticMethodID(
        current.provider_, "startStatusObserver", "(Landroid/content/Context;I)Z");
    if (!method) {
        env->ExceptionClear();
        return {};
    }
    auto       listener = ListenForStatusSignals(topic, std::move(signal));
    const auto started  = env->CallStaticBooleanMethod(
        current.provider_, method, current.context_, static_cast<jint>(topic));
    if (env->ExceptionCheck() || started != JNI_TRUE) {
        env->ExceptionClear();
        return {};
    }
    auto* registration = listener.get();
    return {
        ObservationSource::NATIVE_AND_SAMPLED,
        std::shared_ptr<void>(
            registration, [current, topic, listener = std::move(listener)](void*) {
                (void)listener;  // Keep the relay alive until native observers are unregistered.
                StopAndroidObserver(current, topic);
            })};
}

}  // namespace

/**
 * @brief Returns the target platform’s immutable adapter.
 * @return Process-lifetime adapter with null slots for unsupported operations.
 */
const Internal::StatusAdapter& Internal::NativeStatusAdapter() {
    static const StatusAdapter adapter{
        .trash_                    = AndroidTrashStatus,
        .power_                    = AndroidPowerStatus,
        .clock_                    = AndroidClockStatus,
        .bluetooth_                = AndroidBluetoothStatus,
        .audio_                    = AndroidAudioStatus,
        .wifi_                     = AndroidWifiStatus,
        .display_                  = AndroidDisplayStatus,
        .control_                  = AndroidSystemControl,
        .set_bluetooth_            = AndroidSetBluetooth,
        .request_bluetooth_access_ = AndroidRequestBluetooth,
        .set_volume_               = AndroidSetVolume,
        .set_mute_                 = AndroidSetMute,
        .set_brightness_           = AndroidSetBrightness,
        .calendar_                 = AndroidCalendarStatus,
        .status_source_            = AndroidObservationSource,
        .observe_                  = AndroidObserve,
        .clipboard_                = AndroidClipboardStatus,
        .read_clipboard_           = AndroidReadClipboard,
        .write_clipboard_          = AndroidWriteClipboard,
        .usb_                      = AndroidUsbStatus,
        .audio_devices_            = AndroidAudioDevices,
        .supports_status_          = AndroidSupportsStatus,
        .cameras_                  = AndroidCameras,
        .input_devices_            = AndroidInputDevices,
        .network_interfaces_       = AndroidNetworkInterfaces,
        .input_method_             = AndroidInputMethod,
        .has_bluetooth_            = AndroidHasBluetooth};
    return adapter;
}

/**
 * @brief Returns the immutable set of scheduling operations implemented by this target.
 */
const Internal::ScheduleAdapter& Internal::NativeScheduleAdapter() {
    static const ScheduleAdapter adapter{
        .query_     = AndroidScheduleCapability,
        .access_    = AndroidRequestScheduleAccess,
        .calendars_ = AndroidCalendars,
        .events_    = AndroidEvents,
        .add_event_ = AndroidAddEvent,
        .schedule_  = AndroidScheduleReminder,
        .cancel_    = AndroidCancelReminder};
    return adapter;
}

/**
 * @brief Creates an independent adapter for the current operating system.
 * @return The caller-owned backend.
 */
std::unique_ptr<Backend> CreateBackend(BackendOptions) {
    return std::make_unique<AndroidBackend>();
}

/**
 * @brief Reports whether the installed Android host provides document intent dispatch.
 * @param mode Requested handler selection strategy.
 * @return Availability of the host bridge, independent of the individual document.
 */
Availability Internal::QueryNativeFileOpen(FileOpenMode mode) {
    const auto  result = DispatchFileOpen(nullptr, {mode, {}});
    const auto* error  = std::get_if<Error>(&result);
    return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
}

/**
 * @brief Sends a native open request for one app-private file.
 * @param path Validated absolute path to a regular file.
 * @param options Handler mode and optional installed package name.
 * @return Result of submitting the system intent.
 */
ActionResult Internal::OpenNativeFile(const Path& path, const FileOpenOptions& options) {
    return DispatchFileOpen(&path, options);
}

/**
 * @brief Checks whether the Android launcher supports pinning for the current application.
 * @return Current support and service availability.
 */
Availability Internal::QueryNativeDesktopShortcut(const Backend&) {
    const auto  result = AndroidDesktopShortcut({}, false);
    const auto* error  = std::get_if<Error>(&result);
    return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
}

/**
 * @brief Checks whether the app can read Android launcher records.
 * @return Current lookup availability.
 */
Availability Internal::QueryNativeDesktopShortcutPresence(const Backend&) {
    const auto  result = AndroidDesktopShortcut({}, true);
    const auto* error  = std::get_if<Error>(&result);
    return error ? ErrorAvailability(*error) : Availability::AVAILABLE;
}

/**
 * @brief Reads whether the app's launcher shortcut ID is pinned.
 * @param name Shortcut name supplied at creation.
 * @return Pinned state or an Android service error.
 */
Result<bool> Internal::ReadNativeDesktopShortcut(const Backend&, std::string_view name) {
    return AndroidDesktopShortcut(name, true);
}

/**
 * @brief Requests an Android home screen shortcut for the current application.
 * @param options Validated name and optional target.
 * @return Launcher request state or a support or availability error.
 */
Result<DesktopShortcutResult> Internal::CreateNativeDesktopShortcut(
    const Backend&,
    const DesktopShortcutOptions& options) {
    if (!options.target_.empty()) {
        return Error{
            ErrorCode::UNSUPPORTED,
            "Android launcher shortcuts require the current application as target"};
    }
    const auto result = AndroidDesktopShortcut(options.name_, false);
    if (const auto* error = std::get_if<Error>(&result)) {
        return *error;
    }
    return DesktopShortcutResult{DesktopShortcutState::REQUESTED, std::nullopt};
}

/**
 * @brief Installs global JNI references used by attached native workers.
 * @param env JNI environment borrowed from the attached thread.
 * @param provider Java class exposing the native bridge methods.
 * @param context Context associated with the current platform callback.
 * @return JNI true when the host references were installed successfully.
 */
extern "C" JNIEXPORT jboolean JNICALL
Java_com_nxr_platform_PlatformBackendProvider_nativeInitialize(
    JNIEnv* env,
    jclass  provider,
    jobject context) {
    if (!context) {
        return JNI_FALSE;
    }
    std::lock_guard lock(host_mutex);
    if (host.context_) {
        return JNI_TRUE;
    }

    AndroidHost initial;
    if (env->GetJavaVM(&initial.vm_) != JNI_OK) {
        return JNI_FALSE;
    }
    initial.directory_ =
        env->GetStaticMethodID(provider, "directory", "(Landroid/content/Context;Z)[B");
    if (!initial.directory_) {
        env->ExceptionClear();
        return JNI_FALSE;
    }
    initial.home_ =
        env->GetStaticMethodID(provider, "homeDirectory", "(Landroid/content/Context;)[B");
    if (env->ExceptionCheck()) {
        // Keep the directory resolver compatible with the original Android host provider.
        env->ExceptionClear();
    }
    initial.intent_ = env->GetStaticMethodID(
        provider, "intent", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;ZZ)I");
    if (!initial.intent_) {
        env->ExceptionClear();
        return JNI_FALSE;
    }

    initial.provider_ = static_cast<jclass>(env->NewGlobalRef(provider));
    if (!initial.provider_) {
        env->ExceptionClear();
        return JNI_FALSE;
    }
    initial.context_ = env->NewGlobalRef(context);
    if (!initial.context_) {
        env->ExceptionClear();
        env->DeleteGlobalRef(initial.provider_);
        return JNI_FALSE;
    }
    const auto watch = env->GetStaticMethodID(provider, "isWearDevice", "(Landroid/content/Context;)Z");
    if (watch) {
        initial.watch_ = env->CallStaticBooleanMethod(provider, watch, context) == JNI_TRUE;
    }
    if (env->ExceptionCheck()) {
        // Older Android host bridges continue to identify as Android.
        env->ExceptionClear();
        initial.watch_ = false;
    }
    host = initial;
    return JNI_TRUE;
}

/**
 * @brief Checks bridge message IDs before waking the matching status workers.
 * @param topic System status topic to inspect or observe.
 * @param reason Native notification cause passed to the status worker.
 */
extern "C" JNIEXPORT void JNICALL Java_com_nxr_platform_PlatformBackendProvider_nativeStatusChanged(
    JNIEnv*,
    jclass,
    jint topic,
    jint reason) {
    if (topic < static_cast<jint>(StatusTopic::TRASH) ||
        topic == static_cast<jint>(StatusTopic::POINTER) ||
        topic > static_cast<jint>(StatusTopic::INPUT_METHOD)) {
        return;
    }
    const auto signal = reason == 1   ? Internal::StatusSignal::CLOCK_ADJUSTED
                        : reason == 2 ? Internal::StatusSignal::INVALIDATED
                                      : Internal::StatusSignal::REFRESH;
    Internal::PublishStatusSignal(static_cast<StatusTopic>(topic), signal);
}

/**
 * @brief Releases the Android host references owned by the unloaded native module.
 * @param vm Java virtual machine owning the current environment.
 */
extern "C" JNIEXPORT void JNICALL JNI_OnUnload(JavaVM* vm, void*) {
    std::lock_guard lock(host_mutex);
    if (host.vm_ == vm && host.context_) {
        const JniScope scope(vm);
        if (auto* env = scope.Env()) {
            env->DeleteGlobalRef(host.context_);
            env->DeleteGlobalRef(host.provider_);
        }
        host = {};
    }
}

}  // namespace XOS::Platform
