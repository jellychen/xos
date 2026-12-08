/**
 * @file bridge.cc
 * @brief Checks support and launcher requests through the installed Android platform SDK.
 */

#include <platform/adapter.h>

#include <jni.h>

namespace {

/** @brief Stable label for the fixture's launch shortcut. */
constexpr auto kName = "NXR Shortcut \xE7\xA4\xBA\xE4\xBE\x8B";

}  // namespace

/**
 * @brief Verifies support, target validation and the launcher request state.
 * @param pinningExpected Whether the emulator has the native pinned-shortcut API.
 * @return Zero on success or the stage number of a failed check.
 */
extern "C" JNIEXPORT jint JNICALL Java_org_nxr_platform_shortcutprobe_ShortcutProbe_verify(
    JNIEnv*,
    jclass,
    jboolean pinningExpected) {
    using namespace XOS::Platform;
    const auto backend  = CreateBackend();
    const auto expected = pinningExpected ? Availability::AVAILABLE : Availability::UNSUPPORTED;
    if (backend->Query(Capability::DESKTOP_SHORTCUT) != expected) {
        return 1;
    }
    if (backend->Query(Capability::DESKTOP_SHORTCUT_QUERY) != expected) {
        return 6;
    }
    if (const auto invalid = backend->CreateDesktopShortcut({.name_ = "../Invalid"});
        !std::holds_alternative<Error>(invalid) ||
        std::get<Error>(invalid).code_ != ErrorCode::INVALID_ARGUMENT) {
        return 2;
    }
    if (const auto local = backend->CreateDesktopShortcut({.name_ = "Local", .target_ = "/data"});
        !std::holds_alternative<Error>(local) ||
        std::get<Error>(local).code_ != ErrorCode::UNSUPPORTED) {
        return 3;
    }
    int        completions = 0;
    bool       absent      = false;
    const auto observe     = [&](Result<bool> found) {
        ++completions;
        const auto* value = std::get_if<bool>(&found);
        absent            = value && !*value;
    };
    const auto before  = backend->HasDesktopShortcut(kName, observe);
    const auto request = backend->CreateDesktopShortcut({.name_ = kName});
    if (!pinningExpected) {
        const auto* error      = std::get_if<Error>(&request);
        const auto* probeError = std::get_if<Error>(&before);
        return error && error->code_ == ErrorCode::UNSUPPORTED && probeError &&
                       probeError->code_ == ErrorCode::UNSUPPORTED && completions == 0
                   ? 0
                   : 4;
    }
    if (!std::holds_alternative<std::monostate>(before) || completions != 1 || !absent) {
        return 7;
    }
    const auto* shortcut = std::get_if<DesktopShortcutResult>(&request);
    if (!shortcut || shortcut->state_ != DesktopShortcutState::REQUESTED || shortcut->path_) {
        return 5;
    }
    const auto pending = backend->HasDesktopShortcut(kName, observe);
    return std::holds_alternative<std::monostate>(pending) && completions == 2 && absent ? 0 : 8;
}

/**
 * @brief Confirms a launcher-pinned shortcut via the same API used before confirmation.
 * @return JNI true only after a confirmed pin is visible to the app.
 */
extern "C" JNIEXPORT jboolean JNICALL
Java_org_nxr_platform_shortcutprobe_ShortcutProbe_isPinned(JNIEnv*, jclass) {
    using namespace XOS::Platform;
    const auto backend = CreateBackend();
    bool       present = false;
    const auto lookup  = backend->HasDesktopShortcut(kName, [&](Result<bool> result) {
        const auto* value = std::get_if<bool>(&result);
        present           = value && *value;
    });
    return std::holds_alternative<std::monostate>(lookup) && present ? JNI_TRUE : JNI_FALSE;
}
