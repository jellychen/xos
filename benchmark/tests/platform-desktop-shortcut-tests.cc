/**
 * @file platform-desktop-shortcut-tests.cc
 * @brief Verifies native desktop shortcut formats and exclusive creation in a temporary desktop.
 */

#include <platform/adapter.h>

#include "../../common/files/temporary-directory.h"

#if defined(_WIN32)
#include <shlobj.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

#include <fstream>
#include <iostream>
#include <iterator>
#include <thread>

namespace {

using namespace XOS::Platform;
using Path = std::filesystem::path;

/**
 * @brief Resolves the desktop directory inside a disposable fixture.
 */
class FixtureBackend final : public Backend {
public:

    /**
     * @brief Uses a caller-owned desktop directory without touching the user's desktop.
     * @param desktop Test desktop directory.
     */
    explicit FixtureBackend(Path desktop) : desktop_(std::move(desktop)) {
    }

    /**
     * @brief Supplies the configured test desktop path.
     * @param directory Requested directory kind.
     * @return Test desktop path or the base result.
     */
    Result<Path> GetDirectory(Directory directory) const override {
        return directory == Directory::DESKTOP ? Result<Path>(desktop_)
                                               : Backend::GetDirectory(directory);
    }

private:

    /**
     * @brief Isolated desktop path.
     */
    Path desktop_;
};

/**
 * @brief Matches a portable error without relying on diagnostic text.
 * @param result Shortcut operation result.
 * @param code Expected category.
 * @return True when the operation failed with the requested category.
 */
bool HasError(const Result<DesktopShortcutResult>& result, ErrorCode code) {
    const auto* error = std::get_if<Error>(&result);
    return error && error->code_ == code;
}

/**
 * @brief Reads presence and verifies a desktop result is delivered once.
 * @param backend Isolated desktop backend.
 * @param name Name to look up.
 * @param expected Expected presence.
 * @return True when the query was accepted and matched the expected value.
 */
bool HasPresence(const Backend& backend, std::string_view name, bool expected) {
    int        completions = 0;
    bool       present     = !expected;
    const auto result      = backend.HasDesktopShortcut(name, [&](Result<bool> found) {
        ++completions;
        if (const auto* value = std::get_if<bool>(&found)) {
            present = *value;
        }
    });
    return std::holds_alternative<std::monostate>(result) && completions == 1 &&
           present == expected;
}

/**
 * @brief Reads the test artifact for comparison across a conflict.
 * @param path Stored test artifact.
 * @return File bytes.
 */
std::string ReadFile(const Path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

/**
 * @brief Resolves a desktop file through its platform's normal shortcut format.
 * @param shortcut Result published by the backend.
 * @param target Expected target.
 * @return True when the native shortcut points at that target.
 */
bool HasTarget(const Path& shortcut, const Path& target) {
#if defined(_WIN32)
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        return false;
    }
    IShellLinkW*  link = nullptr;
    IPersistFile* file = nullptr;
    wchar_t       output[MAX_PATH]{};
    auto          status = CoCreateInstance(
        CLSID_ShellLink,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IShellLinkW,
        reinterpret_cast<void**>(&link));
    if (SUCCEEDED(status)) {
        status = link->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&file));
    }
    if (SUCCEEDED(status)) {
        status = file->Load(shortcut.c_str(), STGM_READ);
    }
    if (SUCCEEDED(status)) {
        PIDLIST_ABSOLUTE items      = nullptr;
        const auto       itemStatus = link->GetIDList(&items);
        const bool       found = itemStatus == S_OK && items && SHGetPathFromIDListW(items, output);
        CoTaskMemFree(items);
        status = found ? S_OK : link->GetPath(output, MAX_PATH, nullptr, 0);
    }
    if (file) {
        file->Release();
    }
    if (link) {
        link->Release();
    }
    CoUninitialize();
    std::error_code error;
    const bool equivalent = status == S_OK && std::filesystem::equivalent(output, target, error);
    if (!equivalent) {
        const auto outputText = Path(output).u8string();
        const auto targetText = target.u8string();
        std::cerr << "Shell Link lookup " << status << " returned "
                  << std::string(outputText.begin(), outputText.end()) << " instead of "
                  << std::string(targetText.begin(), targetText.end()) << " (" << error.message()
                  << ")\n";
    }
    return equivalent && shortcut.extension() == L".lnk";
#elif defined(__APPLE__)
    const auto url = CFURLCreateFromFileSystemRepresentation(
        nullptr, reinterpret_cast<const UInt8*>(shortcut.c_str()), shortcut.native().size(), false);
    if (!url) {
        return false;
    }
    CFTypeRef  isAlias = nullptr;
    const auto alias =
        CFURLCopyResourcePropertyForKey(url, kCFURLIsAliasFileKey, &isAlias, nullptr) &&
        isAlias == kCFBooleanTrue;
    if (isAlias) {
        CFRelease(isAlias);
    }
    const auto bookmark = alias ? CFURLCreateBookmarkDataFromFile(nullptr, url, nullptr) : nullptr;
    const auto resolved = bookmark ? CFURLCreateByResolvingBookmarkData(
                                         nullptr,
                                         bookmark,
                                         kCFURLBookmarkResolutionWithoutUIMask,
                                         nullptr,
                                         nullptr,
                                         nullptr,
                                         nullptr)
                                   : nullptr;
    UInt8      output[4096]{};
    const bool ok =
        resolved && CFURLGetFileSystemRepresentation(resolved, true, output, sizeof(output));
    if (resolved) {
        CFRelease(resolved);
    }
    if (bookmark) {
        CFRelease(bookmark);
    }
    CFRelease(url);
    std::error_code error;
    return ok && std::filesystem::equivalent(reinterpret_cast<const char*>(output), target, error);
#else
    return std::filesystem::is_symlink(std::filesystem::symlink_status(shortcut)) &&
           std::filesystem::read_symlink(shortcut) == target;
#endif
}

/**
 * @brief Exercises creation and collision handling through the public backend API.
 * @return Zero when shortcut behavior matches the platform contract.
 */
int Run() {
    auto temporary = XOS::Common::TemporaryDirectory::Create();
    if (!temporary) {
        return 1;
    }
    const auto&          root    = temporary.GetValue().Path();
    const auto           desktop = root / "Desktop";
    const FixtureBackend backend(desktop);
    if (backend.Query(Capability::DESKTOP_SHORTCUT) != Availability::UNAVAILABLE ||
        !HasError(backend.CreateDesktopShortcut({.name_ = "Missing"}), ErrorCode::UNAVAILABLE)) {
        return 2;
    }
    std::filesystem::create_directory(desktop);
    if (backend.Query(Capability::DESKTOP_SHORTCUT) != Availability::AVAILABLE) {
        return 3;
    }
    if (backend.Query(Capability::DESKTOP_SHORTCUT_QUERY) != Availability::AVAILABLE ||
        !HasPresence(backend, "Missing", false)) {
        return 13;
    }
    int        invalidCompletions = 0;
    const auto invalidQuery =
        backend.HasDesktopShortcut("../Invalid", [&](Result<bool>) { ++invalidCompletions; });
    const auto* queryError = std::get_if<Error>(&invalidQuery);
    if (!queryError || queryError->code_ != ErrorCode::INVALID_ARGUMENT ||
        invalidCompletions != 0) {
        return 14;
    }
    for (const std::string name :
         {"", "../outside", "nested/entry", "bad\nName", "AUX.txt", "bad."}) {
        if (!HasError(
                backend.CreateDesktopShortcut({.name_ = name}), ErrorCode::INVALID_ARGUMENT)) {
            return 4;
        }
    }
    if (!HasError(
            backend.CreateDesktopShortcut({.name_ = "Relative", .target_ = "local"}),
            ErrorCode::INVALID_ARGUMENT) ||
        !HasError(
            backend.CreateDesktopShortcut({.name_ = "Missing", .target_ = root / "missing"}),
            ErrorCode::UNAVAILABLE)) {
        return 5;
    }
    const auto target = root / Path(u8"Local 目标.txt");
    std::ofstream(target) << "Keep this target";
    const DesktopShortcutOptions options{
        .name_ = "Pet \xE7\xA4\xBA\xE4\xBE\x8B", .target_ = target};
    auto        created = backend.CreateDesktopShortcut(options);
    const auto* result  = std::get_if<DesktopShortcutResult>(&created);
    if (!result || result->state_ != DesktopShortcutState::CREATED || !result->path_ ||
        result->path_->parent_path() != desktop || !HasTarget(*result->path_, target)) {
        if (const auto* error = std::get_if<Error>(&created)) {
            std::cerr << error->message_ << '\n';
        }
        return 6;
    }
    if (!HasPresence(backend, options.name_, true)) {
        return 15;
    }
    auto ordinary = desktop / "Ordinary";
    ordinary += result->path_->extension();
    std::ofstream(ordinary) << "This is a regular file";
    if (!HasPresence(backend, "Ordinary", false)) {
        return 16;
    }
    const auto bytes = ReadFile(*result->path_);
    if (bytes.empty() || !HasError(backend.CreateDesktopShortcut(options), ErrorCode::CONFLICT) ||
        ReadFile(*result->path_) != bytes || ReadFile(target) != "Keep this target") {
        return 7;
    }
    const DesktopShortcutOptions  race{.name_ = "Concurrent", .target_ = root};
    Result<DesktopShortcutResult> first;
    Result<DesktopShortcutResult> second;
    std::thread                   one([&] { first = backend.CreateDesktopShortcut(race); });
    std::thread                   two([&] { second = backend.CreateDesktopShortcut(race); });
    one.join();
    two.join();
    if (HasError(first, ErrorCode::CONFLICT)) {
        first.swap(second);
    }
    const auto* winner = std::get_if<DesktopShortcutResult>(&first);
    if (!winner || !winner->path_ || !HasTarget(*winner->path_, root) ||
        !HasError(second, ErrorCode::CONFLICT)) {
        return 8;
    }

    const auto  application = backend.CreateDesktopShortcut({.name_ = "This Application"});
    const auto* launcher    = std::get_if<DesktopShortcutResult>(&application);
    if (!launcher || !launcher->path_ || !std::filesystem::is_regular_file(*launcher->path_)) {
        return 9;
    }
#if defined(__linux__)
    const auto executable = root / "Executable %f \"quoted\" $cash \\name";
    std::ofstream(executable) << "#!/bin/sh\nexit 0\n";
    std::filesystem::permissions(
        executable, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
    const auto custom =
        backend.CreateDesktopShortcut({.name_ = "Executable", .target_ = executable});
    const auto* entry = std::get_if<DesktopShortcutResult>(&custom);
    if (!entry || !entry->path_ || entry->path_->extension() != ".desktop") {
        return 10;
    }
    const auto body = ReadFile(*entry->path_);
    const auto expected =
        "Exec=\"" + root.string() + "/Executable %%f \\\\\"quoted\\\\\" \\\\$cash \\\\\\\\name\"\n";
    if (body.find("Type=Application\nTerminal=false\nName=Executable\n") == body.npos ||
        body.find(expected) == body.npos ||
        (std::filesystem::status(*entry->path_).permissions() &
         std::filesystem::perms::owner_exec) == std::filesystem::perms::none) {
        return 11;
    }
    std::ofstream(desktop / "Fake.desktop") << "This is a regular file";
    if (!HasPresence(backend, "Executable", true) || !HasPresence(backend, "Fake", false)) {
        return 17;
    }
#endif
    for (const auto& entry : std::filesystem::directory_iterator(desktop)) {
        if (entry.path().filename().u8string().starts_with(u8".nxr-tmp-")) {
            return 12;
        }
    }
    std::filesystem::remove(*result->path_);
    if (!HasPresence(backend, options.name_, false) || !HasPresence(backend, "Concurrent", true)) {
        return 18;
    }
    return 0;
}

}  // namespace

/**
 * @brief Runs the desktop shortcut integration test.
 * @return Process exit status.
 */
int main() {
    const int status = Run();
    if (status != 0) {
        std::cerr << "Desktop shortcut check failed at step " << status << '\n';
    }
    return status;
}
