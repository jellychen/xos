/**
 * @file main.cc
 * @brief Checks that an installed OS SDK can link and run in a separate program.
 */

#include <os/os.h>

#ifdef __APPLE__
#include <os/apple-preferences.h>
#include <TargetConditionals.h>
#endif

#include <iostream>

#if defined(__ANDROID__) || (defined(__APPLE__) && !TARGET_OS_OSX)
#include <algorithm>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

/**
 * @brief Check local attribution without requiring permission to inspect other apps.
 * @param protocol Transport to bind on a loopback address.
 * @return True when the current process appears in the visible owner list.
 */
bool CheckLocalOwner(XOS::OS::PortProtocol protocol) {
    namespace Os    = XOS::OS;
    const auto type = protocol == Os::PortProtocol::TCP ? SOCK_STREAM : SOCK_DGRAM;
    const auto fd   = socket(AF_INET, type, 0);
    if (fd < 0) {
        return false;
    }
    sockaddr_in address{};
    address.sin_family      = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    auto*     local         = reinterpret_cast<sockaddr*>(&address);
    socklen_t size          = sizeof(address);
    if (bind(fd, local, size) != 0 || getsockname(fd, local, &size) != 0) {
        close(fd);
        return false;
    }
    const auto usage = Os::GetPortUsage(ntohs(address.sin_port), protocol);
    close(fd);
    return usage && usage.GetValue().occupied_ &&
           std::ranges::binary_search(usage.GetValue().process_ids_, getpid());
}

}  // namespace
#endif

/**
 * @brief Verify the link, backend dispatch, path operations and environment lifetime.
 * @return Zero when the installed target works.
 */
int main() {
    namespace Os = XOS::OS;
    if (Os::GetBackend().empty() || !Os::Supports("os.path.join") ||
        Os::Path::BaseName("root/leaf") != "leaf") {
        return 1;
    }
    const auto cwd = Os::GetCwd();
    if (Os::Supports("getcwd") ? (!cwd || cwd.GetValue().empty())
                               : (cwd || !Os::IsUnsupported(cwd.GetError()))) {
        return 2;
    }
    // Both WebAssembly runtimes expose the environment and mapped directory entries.
    const bool wasm = Os::GetBackend() == "wasi" || Os::GetBackend() == "emscripten";
    if (wasm && (!Os::Supports("getenv") || !Os::Supports("scandir") ||
                 !Os::SupportsBytesEnviron() || Os::Supports("fork"))) {
        return 3;
    }
    if (Os::Supports("getenv")) {
        if (!Os::PutEnv("NXR_OS_SDK_SMOKE", "live")) {
            return 4;
        }
        const auto env      = Os::GetEnv("NXR_OS_SDK_SMOKE");
        const auto snapshot = Os::GetEnvironment();
        if (!env || env.GetValue() != "live" || !snapshot ||
            !snapshot.GetValue().contains("NXR_OS_SDK_SMOKE") ||
            !Os::UnsetEnv("NXR_OS_SDK_SMOKE")) {
            return 5;
        }
    } else {
        const auto env = Os::GetEnvironment();
        if (env || !Os::IsUnsupported(env.GetError())) {
            return 5;
        }
    }
    if (Os::Supports("scandir")) {
        auto scan = Os::ScanDir(Os::Supports("getcwd") ? "." : "/");
        if (!scan || !scan.GetValue().Next()) {
            return 6;
        }
    }
    // Exercise the public subscription API using settings supplied by a host application.
    Os::UpdateSystemLanguage("en-US");
    std::string language;
    auto        subscription =
        Os::SubscribeSystemLanguage([&](const std::string& value) { language = value; });
    if (!subscription) {
        return 7;
    }
    Os::UpdateSystemLanguage("zh-Hans");
    subscription.GetValue().Unsubscribe();
    Os::UpdateSystemLanguage("fr-FR");
    if (language != "zh-Hans") {
        return 8;
    }
    const auto port   = Os::GetPortUsage(0);
    const auto parent = Os::GetParentProcessInfo(0);
    if (port || port.GetError() != std::errc::invalid_argument || parent ||
        parent.GetError() != std::errc::invalid_argument) {
        return 9;
    }
    if (!Os::Supports("list_processes")) {
        const auto processes = Os::ListProcesses();
        if (processes || !Os::IsUnsupported(processes.GetError())) {
            return 10;
        }
    }
    const auto user = Os::GetCurrentUser();
    if (Os::Supports("get_current_user")
            ? (!user || (!user.GetValue().uid_ && !user.GetValue().sid_))
            : (user || !Os::IsUnsupported(user.GetError()))) {
        return 11;
    }
#if defined(__ANDROID__) || (defined(__APPLE__) && !TARGET_OS_OSX)
    const auto name    = Os::GetSystemName();
    const auto version = Os::GetSystemVersion();
    const auto pid     = Os::GetPid();
    if (!name || name.GetValue().empty() || !version || version.GetValue().empty() || !pid) {
        return 12;
    }
    const auto current = Os::GetProcessInfo(pid.GetValue());
    if (!current || current.GetValue().pid_ != pid.GetValue()) {
        return 13;
    }
    Os::UpdateSystemLanguage(std::nullopt);
#ifdef __APPLE__
    if (!current.GetValue().name_ || !current.GetValue().executable_ ||
        !current.GetValue().resident_memory_bytes_ || !current.GetValue().virtual_memory_bytes_ ||
        !Os::GetSystemLanguage()) {
        return 14;
    }
    XOSUpdateSystemDarkMode(false);
#else
    Os::UpdateSystemTheme(Os::SystemTheme::LIGHT);
#endif
    int  changes = 0;
    auto latest  = Os::SystemTheme::LIGHT;
    auto theme   = Os::SubscribeSystemTheme([&](Os::SystemTheme value) {
        latest = value;
        ++changes;
    });
    if (!theme) {
        return 15;
    }
#ifdef __APPLE__
    XOSUpdateSystemDarkMode(true);
#else
    Os::UpdateSystemTheme(Os::SystemTheme::DARK);
#endif
    Os::UpdateSystemTheme(Os::SystemTheme::DARK);
    theme.GetValue().Unsubscribe();
    Os::UpdateSystemTheme(Os::SystemTheme::LIGHT);
#ifdef __APPLE__
    XOSResetSystemDarkMode();
#else
    Os::UpdateSystemTheme(std::nullopt);
#endif
    if (changes != 1 || latest != Os::SystemTheme::DARK) {
        return 16;
    }
    if (!Os::Supports("get_port_owners") || !CheckLocalOwner(Os::PortProtocol::TCP) ||
        !CheckLocalOwner(Os::PortProtocol::UDP)) {
        return 17;
    }
    std::cout << name.GetValue() << " " << version.GetValue() << "\n";
#endif
    std::cout << "NXR OS SDK PASS (" << Os::GetBackend() << ")\n";
    return 0;
}
