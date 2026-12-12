/**
 * @file xdg.cc
 * @brief Exercises the installed Unix SDK in an isolated home and desktop directory.
 */

#include <platform/adapter.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/stat.h>

namespace {

using namespace XOS::Platform;
namespace fs = std::filesystem;

/**
 * @brief Confirms that an application lock is exclusive and reusable after release.
 * @param backend Backend bound to the test application.
 * @return True when the expected lock lifecycle or unsupported contract holds.
 */
bool CheckLock(const Backend& backend) {
    auto first = backend.AcquireSingleInstance();
#if defined(__sun)
    const auto* error = std::get_if<Error>(&first);
    return backend.Query(Capability::SINGLE_INSTANCE) == Availability::UNSUPPORTED && error &&
           error->code_ == ErrorCode::UNSUPPORTED;
#else
    auto* lock = std::get_if<SingleInstanceLock>(&first);
    if (!lock || !lock->Active()) {
        return false;
    }
    const auto  second   = backend.AcquireSingleInstance();
    const auto* conflict = std::get_if<Error>(&second);
    lock->Release();
    return !lock->Active() && conflict && conflict->code_ == ErrorCode::CONFLICT &&
           std::holds_alternative<SingleInstanceLock>(backend.AcquireSingleInstance());
#endif
}

/**
 * @brief Checks shortcut publication, conflicts and bounded reads through the public API.
 * @param home Temporary test home used exclusively by this process.
 * @return True when XDG settings and file operations honor the portable contracts.
 */
bool CheckDesktop(const fs::path& home) {
    const auto desktop    = home / "My Desktop";
    const auto config     = home / "user-dirs.dirs";
    const auto executable = home / "target";
    fs::create_directory(desktop);
    std::ofstream(config) << "XDG_DESKTOP_DIR=\"$HOME/My Desktop\"\n";
    std::ofstream(executable) << "#!/bin/sh\nexit 0\n";
    fs::permissions(executable, fs::perms::owner_exec, fs::perm_options::add);
    const auto  backend  = CreateBackend({.application_id_ = "org.nxr.xdg-test"});
    const auto  resolved = backend->GetDirectory(Directory::DESKTOP);
    const auto* path     = std::get_if<fs::path>(&resolved);
    if (!path || *path != desktop || !CheckLock(*backend)) {
        return false;
    }
    const DesktopShortcutOptions options{.name_ = "Probe", .target_ = executable};
    const auto                   created  = backend->CreateDesktopShortcut(options);
    const auto*                  launcher = std::get_if<DesktopShortcutResult>(&created);
    if (!launcher || launcher->path_ != desktop / "Probe.desktop") {
        return false;
    }
    const auto  duplicate = backend->CreateDesktopShortcut(options);
    const auto* conflict  = std::get_if<Error>(&duplicate);
    bool        present   = false;
    const auto  lookup    = backend->HasDesktopShortcut("Probe", [&](Result<bool> found) {
        const auto* value = std::get_if<bool>(&found);
        present           = value && *value;
    });
    if (!conflict || conflict->code_ != ErrorCode::CONFLICT || !present ||
        !std::holds_alternative<std::monostate>(lookup)) {
        return false;
    }
    for (const auto& entry : fs::directory_iterator(desktop)) {
        if (entry.path() != launcher->path_) {
            return false;
        }
    }
    /*
     * Oversized settings must fail before parsing. Opening a FIFO in place of the config
     * must never wait for a writer, including in a background process.
     */
    std::ofstream(config) << std::string(65537, 'x');
    if (!std::holds_alternative<Error>(backend->GetDirectory(Directory::DESKTOP))) {
        return false;
    }
    fs::remove(config);
    return mkfifo(config.c_str(), 0600) == 0 &&
           std::holds_alternative<Error>(backend->GetDirectory(Directory::DESKTOP));
}

}  // namespace

/**
 * @brief Runs in a separate process so environment overrides cannot affect other SDK tests.
 * @return Zero on success, including cleanup of the disposable home.
 */
int main() {
    auto pattern = (fs::temp_directory_path() / "nxr-xdg-XXXXXX").string();
    if (!mkdtemp(pattern.data())) {
        return 1;
    }
    const fs::path home(pattern);
    const bool     passed = setenv("HOME", pattern.c_str(), 1) == 0 &&
                        setenv("XDG_CONFIG_HOME", pattern.c_str(), 1) == 0 &&
                        setenv("XDG_DATA_HOME", pattern.c_str(), 1) == 0 && CheckDesktop(home);
    std::error_code error;
    fs::remove_all(home, error);
    if (!passed || error) {
        std::cerr << "Unix SDK desktop or instance lock check failed\n";
        return 1;
    }
    return 0;
}
