/**
 * @file main.cc
 * @brief Checks that an installed OS SDK can link and run in a separate program.
 */

#include <os/os.h>

#include <iostream>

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
    std::cout << "NXR OS SDK PASS (" << Os::GetBackend() << ")\n";
    return 0;
}
