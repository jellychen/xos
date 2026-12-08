/**
 * @file input-method.cc
 * @brief Resolves the selected Linux input method through local desktop services.
 */

#include "input-method.h"
#include "../../status-internal.h"
#include "commands.h"

#include <chrono>
#include <cstdlib>

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Bounds individual local daemon queries when the desktop service stalls.
 */
constexpr auto kHelperTimeout = std::chrono::milliseconds(400);

/**
 * @brief Selects the input framework advertised by the desktop environment.
 */
enum class Framework {
    AUTOMATIC,
    IBUS,
    FCITX
};

/**
 * @brief Reads a desktop input framework selector from the process environment.
 * @param name Environment variable to read.
 * @return Current value or an empty view when unset.
 */
std::string_view FrameworkEnvironment(const char* name) {
    const auto* value = std::getenv(name);
    return value ? value : "";
}

/**
 * @brief Resolves the desktop's explicit toolkit or XIM framework selection.
 * @return The configured provider or discovery when the session supplies no single preference.
 */
Framework PreferredFramework() {
    const auto xmodifiers = FrameworkEnvironment("XMODIFIERS");
    const auto gtk        = FrameworkEnvironment("GTK_IM_MODULE");
    const auto qt         = FrameworkEnvironment("QT_IM_MODULE");
    const auto isFcitx    = [](std::string_view value) {
        return value == "fcitx" || value == "fcitx5";
    };

    // Toolkit selectors may differ. Use an explicit XIM choice when the session supplies one.
    if (xmodifiers == "@im=ibus" ||
        (xmodifiers.empty() && (gtk == "ibus" || qt == "ibus") && !isFcitx(gtk) && !isFcitx(qt))) {
        return Framework::IBUS;
    }
    if (xmodifiers == "@im=fcitx" || xmodifiers == "@im=fcitx5" ||
        (xmodifiers.empty() && (isFcitx(gtk) || isFcitx(qt)) && gtk != "ibus" && qt != "ibus")) {
        return Framework::FCITX;
    }
    return Framework::AUTOMATIC;
}

/**
 * @brief Resolves one engine name while excluding diagnostic and multiline command output.
 * @param command Installed desktop framework helper.
 * @param arguments Query arguments passed without shell expansion.
 * @param prefix Qualifier that distinguishes the two provider namespaces.
 * @return Selected engine or an error from the helper or the provider.
 */
Result<InputMethodStatus> ReadEngine(
    std::string_view                command,
    const std::vector<std::string>& arguments,
    std::string_view                prefix) {
    if (!HasLinuxCommand(command)) {
        return Unsupported();
    }
    auto        result = RunLinuxCommand(command, arguments, kHelperTimeout);
    const auto* output = std::get_if<std::string>(&result);
    if (output) {
        const auto end = output->find_last_not_of("\r\n");
        const auto id = std::string_view(*output).substr(0, end == std::string::npos ? 0 : end + 1);
        constexpr std::string_view kIdCharacters =
            "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-+.:@";
        if (!id.empty() && id.size() <= 256 && id.find_first_not_of(kIdCharacters) == id.npos) {
            return InputMethodStatus{.id_ = std::string(prefix).append(id)};
        }
    }
    return Unavailable("The desktop input method service did not report an active engine");
}

}  // namespace

/**
 * @brief Checks for the local helper without opening any input method service.
 * @return False when the configured backend cannot expose the selection.
 */
bool HasLinuxInputMethodProvider() {
    switch (PreferredFramework()) {
    case Framework::IBUS:      return HasLinuxCommand("ibus");
    case Framework::FCITX:     return HasLinuxCommand("fcitx5-remote");
    case Framework::AUTOMATIC: return HasLinuxCommand("ibus") || HasLinuxCommand("fcitx5-remote");
    }
    return false;
}

/**
 * @brief Reads a configured framework or accepts an unambiguous active provider.
 * @return Selected input method, unsupported, or unavailable when no provider can be identified.
 */
Result<InputMethodStatus> ReadLinuxInputMethod() {
    switch (PreferredFramework()) {
    case Framework::IBUS:      return ReadEngine("ibus", {"engine"}, "ibus:");
    case Framework::FCITX:     return ReadEngine("fcitx5-remote", {"-n"}, "fcitx5:");
    case Framework::AUTOMATIC: break;
    }

    auto ibus  = ReadEngine("ibus", {"engine"}, "ibus:");
    auto fcitx = ReadEngine("fcitx5-remote", {"-n"}, "fcitx5:");
    if (std::holds_alternative<InputMethodStatus>(ibus)) {
        return std::holds_alternative<InputMethodStatus>(fcitx)
                   ? Result<InputMethodStatus>(
                         Unavailable("Multiple input method services are active"))
                   : std::move(ibus);
    }
    if (std::get<Error>(ibus).code_ == ErrorCode::UNSUPPORTED ||
        std::holds_alternative<InputMethodStatus>(fcitx)) {
        return fcitx;
    }
    return ibus;
}

/**
 * @brief Finds the IBus server for native engine-change notifications on a Unix socket.
 * @return A validated local address or no usable notification endpoint.
 */
std::optional<std::string> LinuxIbusMonitoringAddress() {
    if (!HasLinuxCommand("gdbus")) {
        return std::nullopt;
    }
    const auto  selected = ReadLinuxInputMethod();
    const auto* status   = std::get_if<InputMethodStatus>(&selected);
    if (!status || !status->id_.starts_with("ibus:")) {
        return std::nullopt;
    }
    auto  result  = RunLinuxCommand("ibus", {"address"}, kHelperTimeout);
    auto* address = std::get_if<std::string>(&result);
    if (!address) {
        return std::nullopt;
    }
    const auto end = address->find_last_not_of("\r\n");
    if (end == std::string::npos) {
        return std::nullopt;
    }
    address->erase(end + 1);
    if ((!address->starts_with("unix:path=") && !address->starts_with("unix:abstract=")) ||
        address->find_first_of(";\r\n") != std::string::npos) {
        return std::nullopt;
    }
    return std::move(*address);
}

}  // namespace XOS::Platform::Internal
