/**
 * @file os-tests.cc
 * @brief Exercises native system operations and fallback behavior.
 */

#include <os/os.h>

#include <common/files/temporary-directory.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <future>
#include <iostream>
#include <thread>

#include <fcntl.h>

namespace {

namespace Os = XOS::OS;

/**
 * @brief Stop the test on a failed expectation even in release builds.
 * @param passed Whether the expectation holds.
 * @param message Diagnostic shown when the expectation fails.
 */
void Check(bool passed, std::string_view message) {
    if (!passed) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

/**
 * @brief Compare an operation failure to the portable unsupported condition.
 * @tparam T Result payload.
 * @param result Operation result to check.
 * @return True if the operation returned unsupported.
 */
template <class T>
bool Unsupported(const Os::Result<T>& result) {
    return !result && Os::IsUnsupported(result.GetError());
}

/**
 * @brief Verify live environment semantics and capability reporting.
 */
void CheckEnvironment() {
    constexpr std::string_view kName = "NXR_OS_TEST_5A816493_\xe7\x8e\xaf\xe5\xa2\x83";
    if (!Os::Supports("os.environ")) {
        Check(Unsupported(Os::GetEnvironment()), "Fallback environment snapshot");
        Check(Unsupported(Os::GetEnv(kName)), "Fallback environment lookup");
        Check(Unsupported(Os::PutEnv(kName, "test")), "Fallback environment assignment");
        Check(Unsupported(Os::UnsetEnv(kName)), "Fallback environment deletion");
        return;
    }

    Check(static_cast<bool>(Os::UnsetEnv(kName)), "Clear test environment");
    const auto absent = Os::GetEnv(kName);
    Check(absent && !absent.GetValue(), "Absent environment variable");
    Check(static_cast<bool>(Os::PutEnv(kName, "")), "Set an empty value");
    const auto empty = Os::GetEnv(kName);
    Check(empty && empty.GetValue() == "", "Empty value remains present");

    constexpr std::string_view kValue = "  value=\xe6\xb5\x8b\xe8\xaf\x95  ";
    Check(static_cast<bool>(Os::PutEnv(kName, kValue)), "Set a non-empty UTF-8 value");
    const auto snapshot = Os::GetEnvironment();
    Check(static_cast<bool>(snapshot), "Read live environment snapshot");
    const auto entry = snapshot.GetValue().find(kName);
    Check(entry != snapshot.GetValue().end() && entry->second == kValue, "Snapshot contents");
#ifdef _WIN32
    const auto lowercase = Os::GetEnv("nxr_os_test_5a816493_\xe7\x8e\xaf\xe5\xa2\x83");
    Check(lowercase && lowercase.GetValue() == kValue, "Case-insensitive Windows lookup");
#endif
    const auto invalid = Os::GetEnv(std::string_view("key\0suffix", 10));
    Check(!invalid && invalid.GetError() == std::errc::invalid_argument, "Embedded NUL rejected");
    Check(static_cast<bool>(Os::UnsetEnv(kName)), "Delete test entry");
    const auto after = Os::GetEnv(kName);
    Check(after && !after.GetValue() && entry->second == kValue, "Snapshot owns prior value");

    Check(Os::SupportsBytesEnviron() == Os::Supports("os.environb"), "Byte environment capability");
    if (Os::SupportsBytesEnviron()) {
        Check(static_cast<bool>(Os::GetEnvironmentBytes()), "Read byte environment");
    } else {
        Check(Unsupported(Os::GetEnvBytes(kName)), "Unavailable byte environment");
    }

    // Read a live variable and an owned snapshot while another caller replaces it.
    std::atomic<bool> complete{true};
    std::thread       writer([&] {
        for (unsigned count = 0; count < 120; ++count) {
            if (!Os::PutEnv(kName, count % 2 ? "longer=entry" : "short")) {
                complete = false;
            }
        }
    });
    for (unsigned count = 0; count < 120; ++count) {
        const auto current = Os::GetEnv(kName);
        const auto entries = Os::GetEnvironment();
        if (!current || !entries ||
            (current.GetValue() && current.GetValue() != "short" &&
             current.GetValue() != "longer=entry")) {
            complete = false;
        }
    }
    writer.join();
    Check(complete && Os::UnsetEnv(kName), "Concurrent environment access preserves owned values");
}

/**
 * @brief Verify that search paths retain leading, trailing and repeated separators.
 */
void CheckExecPath() {
#ifdef _WIN32
    const Os::Environment environment{
        {"Path", ";first;;second;"}
    };
#else
    const Os::Environment environment{
        {"PATH", ":first::second:"}
    };
#endif
    const auto paths = Os::GetExecPath(&environment);
    Check(
        paths && paths.GetValue() == std::vector<std::string>{"", "first", "", "second", ""},
        "Executable search path preserves empty segments");
}

/**
 * @brief Verify basic filesystem operations and fail-closed behavior for the unknown backend.
 */
void CheckFiles() {
    if (!Os::Supports("mkdir")) {
        Check(Unsupported(Os::MkDir(".")), "Fallback mkdir");
        Check(Unsupported(Os::GetCwd()), "Fallback getcwd");
        Check(Unsupported(Os::Open(".", 0)), "Fallback open");
        Check(Unsupported(Os::GetPid()), "Fallback getpid");
        return;
    }
    const auto temporary = XOS::Common::TemporaryDirectory::Create();
    Check(static_cast<bool>(temporary), "Create temporary directory");
    const auto& root  = temporary.GetValue().Path();
    const auto  child = root / "directory";

    Check(static_cast<bool>(Os::MkDir(child, 0700)), "Create a child directory");
    {
        auto scan = Os::ScanDir(root);
        Check(static_cast<bool>(scan), "Start directory scan");
        const auto entry = scan.GetValue().Next();
        Check(
            entry && entry.GetValue() && entry.GetValue()->filename() == "directory",
            "Scan directory entries");
        const auto end = scan.GetValue().Next();
        Check(end && !end.GetValue(), "Reach end of directory scan");
    }
    const auto entries = Os::ListDir(root);
    Check(entries && entries.GetValue() == std::vector<std::string>{"directory"}, "List names");
    const auto empty = Os::ListDir(child);
    Check(empty && empty.GetValue().empty(), "Skip dot entries in an empty directory");
    const auto badPath = Os::ListDir(std::string("path\0suffix", 11));
    Check(!badPath && badPath.GetError() == std::errc::invalid_argument, "Reject embedded NUL");
    const auto nested = child / std::filesystem::path(u8"\u76ee\u5f55");
    Check(static_cast<bool>(Os::MkDir(nested)), "Create a Unicode directory");
    const auto nestedNames = Os::ListDir(child);
    Check(
        nestedNames &&
            nestedNames.GetValue() == std::vector<std::string>{"\xE7\x9B\xAE\xE5\xBD\x95"},
        "List only the nested entry name in UTF-8");
    Check(static_cast<bool>(Os::RmDir(nested)), "Remove the nested directory");
    Check(!Os::Unlink(child) && Os::Path::IsDir(child), "Unlink must reject a directory");
    Check(static_cast<bool>(Os::Rename(child, root / "renamed")), "Rename a directory");
    Check(static_cast<bool>(Os::RmDir(root / "renamed")), "Remove the empty directory");
    Check(!Os::RmDir(root / "missing"), "Remove must report missing target");

    if (!Os::Supports("os.open")) {
        Check(Unsupported(Os::Open(root / "file", 0)), "Unavailable native descriptor");
        return;
    }
#ifdef _WIN32
    constexpr int kFlags    = _O_CREAT | _O_EXCL | _O_RDWR;
    constexpr int kReadOnly = _O_RDONLY;
#else
    constexpr int kFlags    = O_CREAT | O_EXCL | O_RDWR;
    constexpr int kReadOnly = O_RDONLY;
#endif
    const auto file = Os::Open(root / "file", kFlags, 0600);
    Check(static_cast<bool>(file), "Open a new file");
    const int  fd          = file.GetValue();
    const auto inheritable = Os::GetInheritable(fd);
    Check(inheritable && !inheritable.GetValue(), "New file descriptor is non-inheritable");
    constexpr std::array kBytes{std::byte{0x61}, std::byte{0}, std::byte{0x62}};
    const auto           written = Os::Write(fd, kBytes);
    Check(written && written.GetValue() == kBytes.size(), "Write binary bytes");
    if (Os::Supports("os.stat")) {
        const auto stats  = Os::Stat(root / "file");
        const auto opened = Os::FStat(fd);
        Check(
            stats && opened && stats.GetValue().size_ == 3 &&
                stats.GetValue().inode_ == opened.GetValue().inode_,
            "Descriptor and path status agree");
    }

    const auto seek = Os::LSeek(fd, 0, SEEK_SET);
    Check(seek && seek.GetValue() == 0, "Seek to the start");
    const auto read = Os::Read(fd, kBytes.size() + 5);
    Check(read && std::ranges::equal(read.GetValue(), kBytes), "Short read preserves binary bytes");
#ifdef _WIN32
    const auto invalidSize = Os::FTruncate(fd, -1);
    Check(!invalidSize && invalidSize.GetError() == std::errc::invalid_argument,
          "Reject negative file lengths");
    Check(static_cast<bool>(Os::FTruncate(fd, 2)), "Truncate a writable Windows file");
    const auto shortened = Os::FStat(fd);
    Check(shortened && shortened.GetValue().size_ == 2, "Query the truncated length");
#endif
#if defined(__linux__) || defined(_WIN32)
    constexpr std::int64_t kLargeOffset = 5LL << 30;
    const auto             positioned   = Os::LSeek(fd, kLargeOffset, SEEK_SET);
    Check(positioned && positioned.GetValue() == kLargeOffset, "Seek beyond a 32-bit file offset");
#endif
    Check(static_cast<bool>(Os::Close(fd)), "Close the descriptor");
    Check(!Os::Read(fd, 1), "Closed descriptor fails");
    Check(!Os::RmDir(root / "file"), "rmdir rejects a file");
    Check(static_cast<bool>(Os::Remove(root / "file")), "Remove the file");

    if (Os::Supports("open", Os::Capability::DIRECTORY_DESCRIPTOR)) {
        const auto directory = Os::Open(root, kReadOnly);
        Check(static_cast<bool>(directory), "Open directory descriptor");
        const auto relative = Os::OpenAt(directory.GetValue(), "relative", kFlags, 0600);
        Check(static_cast<bool>(relative), "Open a directory-relative file");
        if (Os::Supports("stat", Os::Capability::DIRECTORY_DESCRIPTOR)) {
            const auto info = Os::StatAt(directory.GetValue(), "relative");
            Check(info && info.GetValue().size_ == 0, "Read directory-relative metadata");
        }
        Check(static_cast<bool>(Os::Close(relative.GetValue())), "Close relative file");
        Check(
            static_cast<bool>(Os::UnlinkAt(directory.GetValue(), "relative")), "Unlink file at fd");
        Check(static_cast<bool>(Os::Close(directory.GetValue())), "Close directory");
    } else {
        Check(Unsupported(Os::OpenAt(-1, "relative", kFlags, 0600)), "Unavailable directory fd");
    }
}

/**
 * @brief Verify that pipe data and ownership are exposed through native descriptors.
 */
void CheckPipes() {
    const auto ends = Os::Pipe();
    if (!Os::Supports("pipe")) {
        Check(Unsupported(ends), "Fallback pipe");
        return;
    }
    Check(static_cast<bool>(ends), "Create a pipe");
    const auto [reader, writer] = ends.GetValue();
    Check(static_cast<bool>(Os::CloseRange(reader, reader)), "Empty descriptor range is a no-op");
#if defined(_WIN32) && (defined(_MSC_VER) || defined(_UCRT))
    Check(static_cast<bool>(Os::CloseRange(8192, INT_MAX)), "Ignore ranges beyond UCRT descriptors");
#endif
    const auto inheritable      = Os::GetInheritable(reader);
    Check(inheritable && !inheritable.GetValue(), "Pipe reader is non-inheritable");
    constexpr std::array kData{std::byte{0x41}, std::byte{0}, std::byte{0x42}};
    const auto           written = Os::Write(writer, kData);
    Check(written && written.GetValue() == kData.size(), "Write to pipe");
    Check(static_cast<bool>(Os::CloseRange(writer, writer + 1)), "Close just the pipe writer");
    Check(!Os::GetInheritable(writer), "The first descriptor in the range was closed");
    std::array<std::byte, kData.size()> output{};
    const auto                          count = Os::ReadInto(reader, output);
    Check(count && count.GetValue() == output.size() && output == kData, "Read pipe into buffer");
    Check(static_cast<bool>(Os::Close(reader)), "Close pipe reader");
    const auto broken = Os::Pipe();
    Check(static_cast<bool>(broken), "Create pipe to test failed writes");
    const auto [unusedRead, brokenWriter] = broken.GetValue();
    Check(static_cast<bool>(Os::Close(unusedRead)), "Close all readers before writing");
    const auto rejected = Os::Write(brokenWriter, kData);
    Check(!rejected, "Broken pipe returns an error without terminating the process");
    Check(static_cast<bool>(Os::Close(brokenWriter)), "Close remaining pipe writer");
}

/**
 * @brief Verify native spawn options, child waiting, and the raw fork result.
 */
void CheckProcesses() {
    const std::array<std::string_view, 3> arguments{"sh", "-c", "exit ${NXR_OS_CODE:-1}"};
    const Os::Environment                 environment{
                        {"NXR_OS_CODE", "7"}
    };
    const auto launched = Os::PosixSpawn("/bin/sh", arguments, &environment);
    if (!Os::Supports("posix_spawn")) {
        Check(Unsupported(launched), "Fallback spawn");
        return;
    }
    Check(static_cast<bool>(launched), "Spawn a process with an explicit environment");
    const auto waited = Os::WaitPid(launched.GetValue());
    Check(waited && waited.GetValue().first == launched.GetValue(), "Reap spawned child");
    const auto code = Os::WaitStatusToExitCode(waited.GetValue().second);
    Check(code && code.GetValue() == 7, "Decode child exit code");

    if (Os::Supports("fork")) {
        const auto forked = Os::Fork();
        if (forked && forked.GetValue() == 0) {
            Os::Exit(19);
        }
        Check(static_cast<bool>(forked), "Fork child");
        const auto result = Os::WaitPid(forked.GetValue());
        Check(static_cast<bool>(result), "Reap forked child");
        const auto status = Os::WaitStatusToExitCode(result.GetValue().second);
        Check(status && status.GetValue() == 19, "Observe forked child exit code");
    }
}

/**
 * @brief Verify preference snapshots, change delivery, and explicit or scoped cancellation.
 */
void CheckSystemPreferences() {
    const auto name    = Os::GetSystemName();
    const auto version = Os::GetSystemVersion();
    Check(
        Os::Supports("get_system_name") ? name && !name.GetValue().empty() : Unsupported(name),
        "System name matches the backend capability");
    Check(
        Os::Supports("get_system_version") ? version && !version.GetValue().empty()
                                          : Unsupported(version),
        "System version matches the backend capability");

    Os::UpdateSystemLanguage("en-US");
    Os::UpdateSystemTheme(Os::SystemTheme::LIGHT);
    unsigned themes = 0;
    auto theme = Os::SubscribeSystemTheme([&](Os::SystemTheme value) {
        Check(value == Os::SystemTheme::DARK, "Theme callback delivers the new value");
        ++themes;
    });
    Check(theme && themes == 0, "Theme subscription starts without an initial callback");
    {
        std::vector<std::string> languages;
        auto language = Os::SubscribeSystemLanguage(
            [&](const std::string& value) { languages.push_back(value); });
        Check(language && languages.empty(), "Language subscription establishes its baseline");
        Os::UpdateSystemLanguage("zh-Hans");
        Os::UpdateSystemLanguage("zh-Hans");
        Check(
            languages == std::vector<std::string>{"zh-Hans"} &&
                Os::GetSystemLanguage().GetValue() == "zh-Hans",
            "A language change is delivered once and is visible to readers");
    }
    Os::UpdateSystemLanguage("fr-FR");
    Os::UpdateSystemTheme(Os::SystemTheme::DARK);
    Os::UpdateSystemTheme(Os::SystemTheme::DARK);
    Check(
        Os::GetSystemTheme().GetValue() == Os::SystemTheme::DARK && themes == 1,
        "A theme change is delivered once and is visible to readers");
    theme.GetValue().Unsubscribe();
    theme.GetValue().Unsubscribe();
    Os::UpdateSystemTheme(Os::SystemTheme::LIGHT);
    Check(themes == 1, "Explicit cancellation prevents further callbacks");
    Os::UpdateSystemLanguage(std::nullopt);
    Os::UpdateSystemTheme(std::nullopt);

    if (Unsupported(Os::GetSystemTheme())) {
        unsigned observed = 0;
        auto first = Os::SubscribeSystemTheme([&](Os::SystemTheme) { ++observed; });
        Check(static_cast<bool>(first), "Subscribe before a theme provider supplies a value");
        Os::UpdateSystemTheme(Os::SystemTheme::DARK);
        Check(observed == 1, "Deliver the first available theme");
        first.GetValue().Unsubscribe();
        Os::UpdateSystemTheme(std::nullopt);
    }
}

/**
 * @brief Verify that callbacks leave preference access and unrelated cancellation available.
 */
void CheckPreferenceCallbackConcurrency() {
    Os::UpdateSystemLanguage("en-US");
    Os::UpdateSystemTheme(Os::SystemTheme::LIGHT);
    auto language = Os::SubscribeSystemLanguage([](const std::string&) {});
    Check(static_cast<bool>(language), "Subscribe to the independent language preference");

    std::promise<void> request;
    auto readRequest = request.get_future();
    std::promise<bool> completed;
    auto readResult = completed.get_future();
    std::thread reader([&] {
        readRequest.wait();
        const auto theme = Os::GetSystemTheme();
        language.GetValue().Unsubscribe();
        completed.set_value(theme && theme.GetValue() == Os::SystemTheme::DARK);
    });
    bool accessible = false;
    auto theme = Os::SubscribeSystemTheme([&](Os::SystemTheme) {
        request.set_value();
        accessible = readResult.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
    });
    Check(static_cast<bool>(theme), "Subscribe to the theme before changing it");
    Os::UpdateSystemTheme(Os::SystemTheme::DARK);
    reader.join();
    Check(accessible && readResult.get(), "Read and cancel independently of a running callback");
    theme.GetValue().Unsubscribe();

    std::optional<Os::SystemPreferenceSubscription> self;
    unsigned deliveries = 0;
    auto selfSubscription = Os::SubscribeSystemTheme([&](Os::SystemTheme) {
        ++deliveries;
        self->Unsubscribe();
        Os::UpdateSystemTheme(Os::SystemTheme::DARK);
    });
    Check(static_cast<bool>(selfSubscription), "Create a self-cancelling theme subscription");
    self.emplace(std::move(selfSubscription).GetValue());
    Os::UpdateSystemTheme(Os::SystemTheme::LIGHT);
    Check(
        deliveries == 1 && Os::GetSystemTheme().GetValue() == Os::SystemTheme::DARK,
        "Cancel and update the theme from within a callback");

    Os::UpdateSystemLanguage(std::nullopt);
    Os::UpdateSystemTheme(std::nullopt);
}

/**
 * @brief Verify that the Linux watcher notices locale changes from the native provider.
 */
void CheckNativeLanguageChanges() {
    if (Os::GetBackend() != "linux") {
        return;
    }
    const auto original = Os::GetEnv("LC_ALL");
    const auto originalLanguages = Os::GetEnv("LANGUAGE");
    Check(original && originalLanguages, "Save the process message locale");
    Check(
        Os::PutEnv("LC_ALL", "en_US.UTF-8") && Os::PutEnv("LANGUAGE", "!::zh_TW:fr"),
        "Set a locale and a language priority list");
    const auto preferred = Os::GetSystemLanguage();
    Check(preferred && preferred.GetValue() == "zh-TW", "Use the first valid preferred language");
    Check(
        Os::PutEnv("LC_ALL", "C.UTF-8") && Unsupported(Os::GetSystemLanguage()),
        "Neutral locale disables language priority");
    Check(static_cast<bool>(Os::UnsetEnv("LANGUAGE")), "Use native locale without a priority list");

    // Clearing an override has to wake polling for a subscription that started dormant.
    Check(
        static_cast<bool>(Os::PutEnv("LC_ALL", "en_US.UTF-8")),
        "Set native locale before override");
    Os::UpdateSystemLanguage("fr-FR");
    std::promise<void> observedNative;
    auto               nativeChange = observedNative.get_future();
    auto               overridden   = Os::SubscribeSystemLanguage([&](const std::string& language) {
        if (language == "zh-CN") {
            observedNative.set_value();
        }
    });
    Check(static_cast<bool>(overridden), "Subscribe while a host language override is active");
    Os::UpdateSystemLanguage(std::nullopt);
    Check(
        static_cast<bool>(Os::PutEnv("LC_ALL", "zh_CN.UTF-8")),
        "Change the restored native locale");
    const auto resumed = nativeChange.wait_for(std::chrono::seconds(3));
    overridden.GetValue().Unsubscribe();
    Check(
        resumed == std::future_status::ready,
        "Resume automatic polling after clearing an override");

    // Returning to the last published value must still reach a subscriber with a new baseline.
    for (int round = 0; round < 2; ++round) {
        Check(static_cast<bool>(Os::PutEnv("LC_ALL", "en_US.UTF-8")), "Set test locale baseline");
        std::atomic<bool> notified{false};
        auto subscription = Os::SubscribeSystemLanguage(
            [&](const std::string& language) { notified = language == "zh-CN"; });
        Check(subscription && Os::PutEnv("LC_ALL", "zh_CN.UTF-8"), "Change native locale");
        for (int attempt = 0; attempt < 120 && !notified; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        subscription.GetValue().Unsubscribe();
        Check(notified, "Observe native language without a host update");
    }
    const auto restored = original.GetValue() ? Os::PutEnv("LC_ALL", *original.GetValue())
                                              : Os::UnsetEnv("LC_ALL");
    const auto restoredLanguages = originalLanguages.GetValue()
                                       ? Os::PutEnv("LANGUAGE", *originalLanguages.GetValue())
                                       : Os::UnsetEnv("LANGUAGE");
    Check(restored && restoredLanguages, "Restore the original locale and priority list");
}

/**
 * @brief Verify the current account provider against the process credentials.
 */
void CheckCurrentUser() {
    const auto user = Os::GetCurrentUser();
    const auto uid  = Os::GetUid();
    if (!Os::Supports("os.get_current_user")) {
        Check(!user && Os::IsUnsupported(user.GetError()), "Unsupported current account");
    } else if (uid) {
        Check(user && user.GetValue().uid_ == uid.GetValue(), "Read the real POSIX user ID");
        const auto euid   = Os::GetEuid();
        const auto gid    = Os::GetGid();
        const auto egid   = Os::GetEgid();
        const auto groups = Os::GetGroups();
        Check(
            euid && gid && egid && user.GetValue().effective_uid_ == euid.GetValue() &&
                user.GetValue().gid_ == gid.GetValue() &&
                user.GetValue().effective_gid_ == egid.GetValue(),
            "Read real and effective POSIX credentials");
        Check(
            !groups || user.GetValue().supplementary_groups_ == groups.GetValue(),
            "Read POSIX supplementary groups");
    } else {
        Check(
            user && user.GetValue().sid_ && user.GetValue().sid_->starts_with("S-"),
            "Read the Windows process token SID");
    }
}

}  // namespace

/**
 * @brief Validate the configured backend contract.
 * @return Zero when the checks pass.
 */
int main() {
    Check(!Os::GetBackend().empty(), "Backend identifies the target");
    Check(Os::Supports("os.path.join"), "Path capability");
    Check(Os::Path::BaseName("parent/child") == "child", "Shared path implementation");
    Check(!Os::Supports("os.no_such_function"), "Unknown native capability");
    CheckEnvironment();
    CheckCurrentUser();
    CheckExecPath();
    CheckFiles();
    CheckPipes();
    CheckProcesses();
    CheckSystemPreferences();
    CheckPreferenceCallbackConcurrency();
    CheckNativeLanguageChanges();
    if (Os::Supports("os.urandom")) {
        const auto random = Os::Urandom(17);
        Check(random && random.GetValue().size() == 17, "Read system entropy");
    }
    return 0;
}
