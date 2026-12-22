/**
 * @file platform_tests.cc
 * @brief Exercises the portable system backend and its platform integrations.
 */

#include "platform/adapter.h"
#include "platform/backend/impls/generic/kernel.h"
#include "platform/backend/system-event-worker.h"
#include "../../common/files/temporary-directory.h"
#include "../../common/functional/scope-exit.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <fstream>
#include <iostream>
#include <latch>
#include <memory>
#include <optional>
#include <string_view>
#include <thread>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#else
#include <unistd.h>
#endif

#ifdef __linux__
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>

#include <array>
#include <cerrno>
#endif

#ifdef __APPLE__
#include "platform/backend/apple-notification-queue.h"

/**
 * @brief Posts the Foundation clock-change notification consumed by the macOS backend test.
 */
void PostTestClockChange();

/**
 * @brief Checks that the current application bundle is dedicated to login item testing.
 * @return True when the process has a test-only bundle identity.
 */
bool IsLoginStartupTestBundle();
#endif

namespace {

using namespace XOS::Platform;

/*
 * Validate the kernel spellings on every desktop build. The installed SDK tests also check
 * the selected backend against the target compiler on the native systems.
 */
static_assert(OperatingSystem::IPADOS == OperatingSystem::IOS);
static_assert(OperatingSystem::OPENHARMONY == OperatingSystem::HARMONYOS);
static_assert(Internal::IdentifyKernel("Linux") == OperatingSystem::LINUX);
static_assert(Internal::IdentifyKernel("FreeBSD") == OperatingSystem::FREEBSD);
static_assert(Internal::IdentifyKernel("OpenBSD") == OperatingSystem::OPENBSD);
static_assert(Internal::IdentifyKernel("NetBSD") == OperatingSystem::NETBSD);
static_assert(Internal::IdentifyKernel("DragonFly") == OperatingSystem::DRAGONFLY_BSD);
static_assert(Internal::IdentifyKernel("DragonFly BSD") == OperatingSystem::DRAGONFLY_BSD);
static_assert(Internal::IdentifyKernel("BSD") == OperatingSystem::BSD_OS);
static_assert(Internal::IdentifyKernel("4.4BSD") == OperatingSystem::BSD_OS);
static_assert(Internal::IdentifyKernel("SunOS") == OperatingSystem::SOLARIS);
static_assert(Internal::IdentifyKernel("Solaris") == OperatingSystem::SUNOS);
static_assert(Internal::IdentifyKernel("AIX") == OperatingSystem::AIX);
static_assert(Internal::IdentifyKernel("Haiku") == OperatingSystem::HAIKU);
static_assert(Internal::IdentifyKernel("QNX") == OperatingSystem::QNX);
static_assert(Internal::IdentifyKernel("CYGWIN_NT-10.0-22631") == OperatingSystem::CYGWIN_OS);
static_assert(Internal::IdentifyKernel("CYGWIN_NT") == OperatingSystem::GENERIC);
static_assert(Internal::IdentifyKernel("NotBSD") == OperatingSystem::GENERIC);
static_assert(Internal::IdentifyKernel("") == OperatingSystem::GENERIC);

/**
 * @brief Fails the test when a prescribed condition does not hold.
 * @param condition Condition the test requires to hold.
 * @param message Diagnostic text or message delivered by the underlying subsystem.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Extracts a successful result or fails the test with the backend diagnostic.
 * @return The successful value extracted from the result.
 */
template <class T>
T Value(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) {
        throw std::runtime_error(error->message_);
    }
    return std::get<T>(std::move(result));
}

/**
 * @brief Verifies the failure category returned by the operation under test.
 */
template <class T>
void ExpectError(const Result<T>& result, ErrorCode code) {
    const auto* error = std::get_if<Error>(&result);
    Require(error && error->code_ == code, "Unexpected operation result");
}

/**
 * @brief Checks native lookup, empty and missing values, and owned environment snapshots.
 * @param platform Backend used by this dedicated test process.
 */
void CheckEnvironment(const Backend& platform) {
    const auto name    = "NXR_PLATFORM_TEST_ENV_VALUE";
    const auto empty   = "NXR_PLATFORM_TEST_ENV_EMPTY";
    const auto missing = "NXR_PLATFORM_TEST_ENV_MISSING";
    // Include a non-ASCII value, embedded delimiters, and enough bytes for a Win32 buffer retry.
    const auto value = std::string(512, 'x') + "=a=b \xe7\x8e\xaf\xe5\xa2\x83\n";
#ifdef _WIN32
    const auto wideValue = std::wstring(512, L'x') + L"=a=b \u73af\u5883\n";
    Require(
        SetEnvironmentVariableW(L"NXR_PLATFORM_TEST_ENV_VALUE", wideValue.c_str()) &&
            SetEnvironmentVariableW(L"NXR_PLATFORM_TEST_ENV_EMPTY", L""),
        "Could not set process environment fixtures");
    SetEnvironmentVariableW(L"NXR_PLATFORM_TEST_ENV_MISSING", nullptr);
#else
    Require(
        setenv(name, value.c_str(), 1) == 0 && setenv(empty, "", 1) == 0 && unsetenv(missing) == 0,
        "Could not set process environment fixtures");
#endif
    Require(
        platform.Query(Capability::ENVIRONMENT_VARIABLES) == Availability::AVAILABLE,
        "Process environment must be available");
    Require(Value(platform.GetEnvironmentValue(name)) == value, "Environment value changed");
    Require(Value(platform.GetEnvironmentValue(empty)) == "", "Present empty value was lost");
    Require(!Value(platform.GetEnvironmentValue(missing)), "Missing value was reported present");
    ExpectError(platform.GetEnvironmentValue(""), ErrorCode::INVALID_ARGUMENT);
    ExpectError(platform.GetEnvironmentValue("KEY=VALUE"), ErrorCode::INVALID_ARGUMENT);
    ExpectError(
        platform.GetEnvironmentValue(std::string_view("KEY\0VALUE", 9)),
        ErrorCode::INVALID_ARGUMENT);
#ifdef _WIN32
    Require(
        Value(platform.GetEnvironmentValue("nxr_platform_test_env_value")) == value,
        "Windows environment lookup must ignore case");
    ExpectError(platform.GetEnvironmentValue("\xff"), ErrorCode::INVALID_ARGUMENT);
#else
    Require(
        unsetenv("nxr_platform_test_env_value") == 0 &&
            !Value(platform.GetEnvironmentValue("nxr_platform_test_env_value")),
        "POSIX environment lookup must match case");
#endif

    const auto snapshot = Value(platform.ListEnvironmentVariables());
    const auto stored   = std::ranges::find(snapshot, name, &EnvironmentVariable::name_);
    const auto blank    = std::ranges::find(snapshot, empty, &EnvironmentVariable::name_);
    Require(stored != snapshot.end() && blank != snapshot.end(), "Missing environment entries");
    Require(blank->value_.empty(), "Empty environment entry was not preserved");
#ifdef _WIN32
    Require(
        SetEnvironmentVariableW(L"NXR_PLATFORM_TEST_ENV_VALUE", L"updated"),
        "Could not update the test value");
#else
    Require(setenv(name, "updated", 1) == 0, "Could not update the test value");
#endif
    Require(stored->value_ == value, "Environment snapshot did not own its value");
    Require(Value(platform.GetEnvironmentValue(name)) == "updated", "Environment lookup was stale");
}

/**
 * @brief Checks that directory discovery honors platform settings without creating data paths.
 * @param platform Backend of the dedicated directory test process.
 */
void CheckDirectories(const Backend& platform) {
    ExpectError(platform.GetDirectory(static_cast<Directory>(999)), ErrorCode::UNSUPPORTED);
    Require(
        platform.Query(static_cast<Directory>(999)) == Availability::UNSUPPORTED,
        "Unknown directory must report unsupported");
#ifdef __linux__
    auto isolated = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(isolated), "Could not create directory fixtures");
    const auto root     = isolated.GetValue().Path();
    const auto config   = root / "configuration";
    const auto runtime  = root / "runtime";
    const auto data     = root / "local-data";
    const auto absolute = root / "Personal notes";
    std::filesystem::create_directory(config);
    std::filesystem::create_directory(runtime);
    std::filesystem::create_directory(root / "Music");
    std::filesystem::permissions(runtime, std::filesystem::perms::owner_all);
    Require(
        setenv("HOME", root.c_str(), 1) == 0 && setenv("XDG_CONFIG_HOME", config.c_str(), 1) == 0 &&
            setenv("XDG_DATA_HOME", data.c_str(), 1) == 0 &&
            setenv("XDG_RUNTIME_DIR", runtime.c_str(), 1) == 0 &&
            setenv("XDG_STATE_HOME", "relative", 1) == 0,
        "Could not configure the isolated XDG fixture");
    std::ofstream(config / "user-dirs.dirs")
        << "XDG_DOWNLOAD_DIR=\"$HOME/Incoming files\"\n"
        << "XDG_DESKTOP_DIR=\"$HOME/\"\n"
        << "XDG_PICTURES_DIR=\"$UNRECOGNIZED/Photos\"\n"
        << "XDG_DOCUMENTS_DIR=\"" << absolute.native() << "\"\n";
    Require(Value(platform.GetDirectory(Directory::HOME)) == root, "Configured home was ignored");
    const auto downloads = Value(platform.GetDirectory(Directory::DOWNLOADS));
    Require(
        downloads == root / "Incoming files" && !std::filesystem::exists(downloads),
        "The XDG downloads path was ignored or created by discovery");
    Require(
        Value(platform.GetDirectory(Directory::DOCUMENTS)) == absolute,
        "Absolute XDG documents path was ignored");
    ExpectError(platform.GetDirectory(Directory::DESKTOP), ErrorCode::UNSUPPORTED);
    ExpectError(platform.GetDirectory(Directory::PICTURES), ErrorCode::UNAVAILABLE);
    Require(
        Value(platform.GetDirectory(Directory::MUSIC)) == root / "Music",
        "Existing fallback music directory was ignored");
    Require(
        Value(platform.GetDirectory(Directory::LOCAL_APP_DATA)) == data &&
            Value(platform.GetDirectory(Directory::DATA)) == data / "org.nxr.test",
        "XDG app data base and scoped data paths were not distinct");
    Require(
        Value(platform.GetDirectory(Directory::STATE)) == root / ".local/state/org.nxr.test",
        "A relative state base must be ignored");
    Require(
        Value(platform.GetDirectory(Directory::RUNTIME)) == runtime, "Private runtime was ignored");
    std::filesystem::permissions(runtime, std::filesystem::perms::all);
    ExpectError(platform.GetDirectory(Directory::RUNTIME), ErrorCode::UNAVAILABLE);
#else
    for (const auto directory : {Directory::DOWNLOADS, Directory::DESKTOP, Directory::DOCUMENTS}) {
        Require(
            Value(platform.GetDirectory(directory)).is_absolute(),
            "Expected desktop folder unavailable");
    }
#endif
    for (const auto directory :
         {Directory::HOME,
          Directory::TEMPORARY,
          Directory::LOCAL_APP_DATA,
          Directory::DATA,
          Directory::CONFIGURATION,
          Directory::CACHE}) {
        const auto path = Value(platform.GetDirectory(directory));
        Require(path.is_absolute(), "A required desktop storage directory was relative");
        Require(platform.Query(directory) == Availability::AVAILABLE,
                "Directory query disagreed with successful resolution");
    }
}

/**
 * @brief Verifies relationships in the reported memory and volume snapshots.
 * @param platform Backend that provides the snapshots.
 */
void CheckResourceInventory(const Backend& platform) {
    const auto memory = Value(platform.GetMemoryInfo());
    Require(memory.total_bytes_ > 0, "Physical memory total was unavailable");
    Require(memory.page_size_bytes_.value_or(0) > 0, "Invalid native memory page size");
    if (memory.used_bytes_) {
        Require(
            memory.available_bytes_ &&
                *memory.used_bytes_ + *memory.available_bytes_ == memory.total_bytes_,
            "Estimated used memory did not match physical capacity");
    }
    if (memory.swap_total_bytes_ && memory.swap_free_bytes_) {
        Require(*memory.swap_free_bytes_ <= *memory.swap_total_bytes_, "Invalid swap capacity");
    }

    Require(
        platform.Query(Capability::STORAGE_VOLUMES) == Availability::AVAILABLE,
        "Volume inventory is missing on a desktop backend");
    const auto volumes = Value(platform.GetStorageVolumes());
    Require(!volumes.empty(), "No volumes were reported");
    for (const auto& volume : volumes) {
        Require(!volume.id_.empty() && !volume.source_.empty(), "Missing volume identity");
        Require(
            std::ranges::all_of(volume.mount_points_, &std::filesystem::path::is_absolute),
            "Volume mount paths must be absolute");
    }
    const auto temp  = Value(platform.GetDirectory(Directory::TEMPORARY));
    const auto space = Value(platform.GetStorageInfo(temp));
    if (space.used_bytes_) {
        Require(
            space.free_bytes_ && *space.used_bytes_ + *space.free_bytes_ == space.total_bytes_,
            "Used and free volume capacity did not reconcile");
    }
}

/**
 * @brief Verifies invalid inputs, availability mapping and cancellation of the read-only listener.
 * @param platform Backend that owns the desktop input provider.
 */
void CheckGlobalInputRegistration(const Backend& platform) {
    ExpectError(
        platform.SubscribeGlobalInput(GlobalInputDevice::MOUSE, {}), ErrorCode::INVALID_ARGUMENT);
    ExpectError(
        platform.SubscribeGlobalInput(static_cast<GlobalInputDevice>(-1), [](const auto&) {}),
        ErrorCode::INVALID_ARGUMENT);
    const auto availability = platform.Query(Capability::GLOBAL_INPUT);
    auto       watch = platform.SubscribeGlobalInput(GlobalInputDevice::MOUSE, [](const auto&) {});
    switch (availability) {
    case Availability::UNSUPPORTED: ExpectError(watch, ErrorCode::UNSUPPORTED); break;
    case Availability::AUTHORIZATION_REQUIRED:
        ExpectError(watch, ErrorCode::PERMISSION_DENIED);
        break;
    case Availability::UNAVAILABLE: ExpectError(watch, ErrorCode::UNAVAILABLE); break;
    case Availability::AVAILABLE:   {
        auto subscription = Value(std::move(watch));
        subscription.Cancel();
        subscription.Cancel();
        break;
    }
    }
}

/**
 * @brief Captures validated calls and supplies controlled directory errors without opening apps.
 */
class ContractBackend final : public Backend {
public:

    using Backend::Query;

    /**
     * @brief Exposes the simulated path handler and preserves other capability probes.
     * @param capability Portable operation to inspect.
     * @return Availability matching the test backend's handler.
     */
    Availability Query(Capability capability) const override {
        return capability == Capability::OPEN_PATH ? Availability::AVAILABLE
                                                   : Backend::Query(capability);
    }

    /**
     * @brief Resolves one directory or returns a controlled failure for an availability check.
     * @param directory Directory kind to inspect.
     * @return A temporary path or the expected portable error category.
     */
    Result<std::filesystem::path> GetDirectory(Directory directory) const override {
        switch (directory) {
        case Directory::CONFIGURATION:
            return Error{ErrorCode::PERMISSION_DENIED, "Restricted directory"};
        case Directory::DATA:
            return data_.empty() ? Result<std::filesystem::path>(
                                       Error{ErrorCode::UNAVAILABLE, "Missing app directory"})
                                 : data_;
        default: return Backend::GetDirectory(directory);
        }
    }

    /**
     * @brief Last URL passed to the native-launch hook by the shared validator.
     */
    mutable std::string url_;
    /**
     * @brief Last local path passed to the simulated system handler.
     */
    mutable std::filesystem::path opened_path_;
    /**
     * @brief Optional isolated data directory used by tests that exercise application locks.
     */
    std::filesystem::path data_;

protected:

    /**
     * @brief Records a browser request without dispatching an operating-system action.
     * @param url Validated destination received from the shared adapter.
     * @return A successful request.
     */
    ActionResult OpenWebPageImpl(std::string_view url) const override {
        url_ = url;
        return std::monostate{};
    }

    /**
     * @brief Captures a valid path without launching a desktop application.
     * @param path Absolute path supplied by the shared validator.
     * @param reveal Whether the request is for file manager selection.
     * @return Successful dispatch to the test handler.
     */
    ActionResult OpenPathImpl(const std::filesystem::path& path, bool reveal) const override {
        Require(!reveal, "A file open was dispatched as a reveal operation");
        opened_path_ = path;
        return std::monostate{};
    }
};

/**
 * @brief Verifies argument validation, file-only scope and safe missing-handler failure.
 * @param platform Native backend selected for this test process.
 */
void CheckFileOpen(const Backend& platform) {
    auto directory = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(directory), "Could not create file-open fixtures");
    const auto& root = directory.GetValue().Path();
    const auto  path = root / "document with spaces.txt";
    Require(static_cast<bool>(std::ofstream(path) << "file-open fixture"), "Could not create file");

    ContractBackend intercepted;
    ExpectError(intercepted.OpenFile({}), ErrorCode::INVALID_ARGUMENT);
    ExpectError(intercepted.OpenFile(root), ErrorCode::INVALID_ARGUMENT);
    ExpectError(intercepted.OpenFile(root / "missing.txt"), ErrorCode::UNAVAILABLE);
    Value(intercepted.OpenPath(root));
    Require(intercepted.opened_path_ == root, "Directory opening changed through OpenPath");
    Value(intercepted.OpenFile(path));
    Require(intercepted.opened_path_ == path, "Default opening did not keep the full path");

    for (const auto id : {"", "../Viewer", "Viewer/1", "Viewer;argument", "-option"}) {
        ExpectError(
            platform.OpenFile(path, {FileOpenMode::SPECIFIC_APPLICATION, id}),
            ErrorCode::INVALID_ARGUMENT);
    }
    ExpectError(
        platform.OpenFile(path, {FileOpenMode::CHOOSE_APPLICATION, "unexpected"}),
        ErrorCode::INVALID_ARGUMENT);
    ExpectError(
        platform.OpenFile(path, {FileOpenMode::DEFAULT_APPLICATION, "unexpected"}),
        ErrorCode::INVALID_ARGUMENT);
    ExpectError(
        platform.OpenFile(path, {static_cast<FileOpenMode>(999), {}}), ErrorCode::INVALID_ARGUMENT);

    const auto availability = platform.Query(Capability::OPEN_FILE_WITH_APPLICATION);
    const auto attempt      = platform.OpenFile(
        path, {FileOpenMode::SPECIFIC_APPLICATION, "org.nxr.MissingFileHandler.138957.desktop"});
    ExpectError(
        attempt,
        availability == Availability::UNSUPPORTED ? ErrorCode::UNSUPPORTED
                                                  : ErrorCode::UNAVAILABLE);
    if (platform.Query(Capability::CHOOSE_FILE_APPLICATION) == Availability::UNSUPPORTED) {
        ExpectError(
            platform.OpenFile(path, {FileOpenMode::CHOOSE_APPLICATION, {}}),
            ErrorCode::UNSUPPORTED);
    }
}

#if defined(__linux__)
/**
 * @brief Verifies GIO passes an exact file path to a private registered application.
 * @param platform Linux backend selected for this dedicated test process.
 */
void CheckLinuxFileOpenHandler(const Backend& platform) {
    using namespace std::chrono_literals;

    Require(setenv("DISPLAY", ":987", 1) == 0, "Could not configure a test display address");
    if (platform.Query(Capability::OPEN_FILE_WITH_APPLICATION) == Availability::UNSUPPORTED) {
        std::cout << "Linux file handler integration requires GIO\n";
        return;
    }
    auto fixture = XOS::Common::TemporaryDirectory::Create("/tmp");
    Require(static_cast<bool>(fixture), "Could not create the test desktop registry");
    const auto& root         = fixture.GetValue().Path();
    const auto  path         = root / "document with spaces.txt";
    const auto  marker       = root / "received";
    const auto  handler      = root / "handler.sh";
    const auto  applications = root / "applications";
    Require(
        setenv("XDG_DATA_HOME", root.c_str(), 1) == 0 &&
            setenv("NXR_FILE_OPEN_MARKER", marker.c_str(), 1) == 0,
        "Could not configure the private desktop registry");
    std::filesystem::create_directories(applications);
    std::ofstream(path) << "Private desktop handler fixture";
    // GIO supplies the filename as an argument to the fixed fixture script.
    std::ofstream(handler) << "printf '%s' \"$1\" > \"$NXR_FILE_OPEN_MARKER\"\n";
    std::ofstream(applications / "org.nxr.OpenFileTest.desktop")
        << "[Desktop Entry]\nType=Application\nName=NXR File Open Test\nExec=/bin/sh "
        << handler.native() << " %f\n";
    Value(platform.OpenFile(
        path, {FileOpenMode::SPECIFIC_APPLICATION, "org.nxr.OpenFileTest.desktop"}));
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    do {
        std::ifstream     received(marker);
        const std::string value(std::istreambuf_iterator<char>(received), {});
        if (value == path.native()) {
            return;
        }
        std::this_thread::sleep_for(10ms);
    } while (std::chrono::steady_clock::now() < deadline);
    Require(false, "The registered Linux handler did not receive the original path");
}
#endif

/**
 * @brief Verifies common capability mapping and rejects malformed browser URLs before dispatch.
 * @param platform Native backend selected for this test executable.
 */
void CheckCapabilityContracts(const Backend& platform) {
    const auto unknown = static_cast<Directory>(999);
    Require(platform.Query(unknown) == Availability::UNSUPPORTED, "Unknown directory is supported");
    ExpectError(platform.GetDirectory(unknown), ErrorCode::UNSUPPORTED);

    ContractBackend probe;
    Require(
        probe.Query(Directory::TEMPORARY) == Availability::AVAILABLE &&
            probe.Query(Directory::CACHE) == Availability::UNSUPPORTED &&
            probe.Query(Directory::CONFIGURATION) == Availability::AUTHORIZATION_REQUIRED &&
            probe.Query(Directory::DATA) == Availability::UNAVAILABLE,
        "The directory capability does not match its underlying result");
    Require(
        probe.Query(Capability::LOGIN_STARTUP) == Availability::UNSUPPORTED,
        "A backend without login registration advertised the capability");
    ExpectError(probe.GetLoginStartup(), ErrorCode::UNSUPPORTED);
    ExpectError(probe.SetLoginStartup(true), ErrorCode::UNSUPPORTED);

    for (const auto url :
         {"https://user@",
          "https://:443",
          "https://[]/",
          "https://[::1",
          "https://host:invalid",
          "http://host:99999",
          "https://host/\xff"}) {
        ExpectError(probe.OpenWebPage(url), ErrorCode::INVALID_ARGUMENT);
    }
    Require(probe.url_.empty(), "Malformed URLs reached the native adapter");
    Value(probe.OpenWebPage("HTTPS://[::1]:8443/path"));
    Require(probe.url_ == "https://[::1]:8443/path", "A valid bracketed host did not dispatch");
}

#ifdef __linux__
/**
 * @brief Verifies a procfs snapshot reports exhaustion after opening its root directory.
 * @param platform Linux backend running in the dedicated test process.
 */
void CheckProcessDescriptorExhaustion(const Backend& platform) {
    rlimit original{};
    Require(getrlimit(RLIMIT_NOFILE, &original) == 0, "Could not read the descriptor limit");
    std::array<int, 64> descriptors;
    const rlimit        limited{
        std::min<rlim_t>(original.rlim_cur, descriptors.size()), original.rlim_max};
    Require(setrlimit(RLIMIT_NOFILE, &limited) == 0, "Could not lower the descriptor limit");
    std::size_t                  count = 0;
    const XOS::Common::ScopeExit restoreDescriptors([&]() noexcept {
        for (std::size_t i = 0; i < count; ++i) {
            close(descriptors[i]);
        }
        (void)setrlimit(RLIMIT_NOFILE, &original);
    });
    // Leave one slot for /proc. The next attempt to open a PID directory must fail.
    for (;;) {
        const int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            Require(errno == EMFILE && count > 0, "Could not fill the limited descriptor table");
            break;
        }
        descriptors[count++] = fd;
    }
    close(descriptors[--count]);
    ExpectError(platform.GetProcesses(), ErrorCode::RESOURCE_EXHAUSTED);
}
#endif

/**
 * @brief Verifies that native process enumeration includes this test and that direct lookup agrees.
 * @param platform Native desktop backend under test.
 */
void CheckProcessInventory(const Backend& platform) {
    Require(
        platform.Query(Capability::PROCESS_LIST) == Availability::AVAILABLE,
        "The native process inventory should be available");
#ifdef _WIN32
    const auto pid = static_cast<std::uint32_t>(GetCurrentProcessId());
#else
    const auto pid = static_cast<std::uint32_t>(getpid());
#endif
    const auto snapshot = Value(platform.GetProcesses());
    Require(
        std::ranges::is_sorted(snapshot, {}, &ProcessInfo::pid_),
        "The process inventory is out of PID order");
    const auto match = std::ranges::find(snapshot, pid, &ProcessInfo::pid_);
    Require(match != snapshot.end(), "The process inventory missed the current process");
    const auto process = Value(platform.GetProcessInfo(pid));
    Require(
        process.pid_ == pid && process.name_ && process.executable_ && process.parent_pid_ &&
            process.started_at_ && process.thread_count_ > 0,
        "Current process identity or metadata is incomplete");
    Require(
        match->started_at_ == process.started_at_, "The process identity changed between reads");
    ExpectError(platform.GetProcessInfo(0), ErrorCode::INVALID_ARGUMENT);
#ifndef _WIN32
    ExpectError(platform.GetProcessInfo(UINT32_MAX), ErrorCode::INVALID_ARGUMENT);
#endif
#ifdef __linux__
    CheckProcessDescriptorExhaustion(platform);
#endif
}

/**
 * @brief Checks exclusive acquisition, move ownership and reopening an existing lock file.
 * @param temp Absolute system temporary directory.
 */
void CheckSingleInstance(const std::filesystem::path& temp) {
    auto root = XOS::Common::TemporaryDirectory::Create(temp);
    Require(static_cast<bool>(root), "Could not create an isolated single-instance directory");
    ContractBackend first;
    ContractBackend second;
    first.data_          = root.GetValue().Path() / "application";
    second.data_         = first.data_;
    const auto truncated = root.GetValue().Path() / "truncated";
    auto       invalid   = truncated.native();
    invalid.push_back(std::filesystem::path::value_type{});
    invalid += std::filesystem::path("suffix").native();
    ExpectError(
        first.AcquireSingleInstance(std::filesystem::path(invalid)), ErrorCode::INVALID_ARGUMENT);
    Require(!std::filesystem::exists(truncated), "Invalid lock path created a truncated directory");
    auto lock = Value(first.AcquireSingleInstance());
    Require(lock.Active(), "The first application instance did not acquire its lock");
    ExpectError(second.AcquireSingleInstance(), ErrorCode::CONFLICT);
    auto moved = std::move(lock);
    Require(!lock.Active() && moved.Active(), "Moving the lock did not transfer ownership");
    ExpectError(second.AcquireSingleInstance(), ErrorCode::CONFLICT);
    moved.Release();
    Require(Value(second.AcquireSingleInstance()).Active(), "The application lock did not release");
    Require(
        Value(first.AcquireSingleInstance()).Active(), "An existing lock file prevented startup");
}

/**
 * @brief Verifies initial snapshots, clock tick filtering and input validation.
 * @param platform Backend under test.
 */
void CheckStatusSubscription(const Backend& platform) {
    const auto capability = platform.Query(StatusTopic::CLOCK, StatusOperation::SUBSCRIBE);
    Require(
        capability.availability_ == Availability::AVAILABLE && capability.observation_.has_value(),
        "Missing clock observation");

    const auto clock = platform.GetClockStatus();
    Require(
        clock.utc_ <= std::chrono::system_clock::now() + std::chrono::seconds(1),
        "Clock returned a future observation");

    std::atomic<unsigned>     callbacks{0};
    std::promise<StatusEvent> initial;
    auto                      first        = initial.get_future();
    auto                      subscription = Value(platform.Subscribe(
        StatusTopic::CLOCK,
        [&](const StatusEvent& event) {
            if (++callbacks == 1) {
                initial.set_value(event);
            }
        },
        {std::chrono::milliseconds(15), std::chrono::milliseconds::max()}));
    Require(
        first.wait_for(std::chrono::seconds(5)) == std::future_status::ready,
        "No initial system status snapshot");
    const auto event = first.get();
    Require(
        event.topic_ == StatusTopic::CLOCK && event.sequence_ == 1 && !event.previous_ &&
            std::holds_alternative<ClockStatus>(std::get<StatusValue>(event.current_)),
        "Invalid initial clock snapshot");
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    Require(callbacks == 1, "Normal clock ticks must not emit clock-jump events");
    subscription.Cancel();
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    Require(callbacks == 1, "Cancellation must stop new callbacks");

    auto                     capture   = std::make_shared<int>(0);
    const std::weak_ptr<int> lifetime  = capture;
    auto                     cancelled = Value(platform.Subscribe(
        StatusTopic::CLOCK, [capture = std::move(capture)](const StatusEvent&) { ++*capture; }));
    cancelled.Cancel();
    Require(lifetime.expired(), "A cancelled subscription held a small callback capture");

    ExpectError(platform.Subscribe(StatusTopic::CLOCK, {}), ErrorCode::INVALID_ARGUMENT);
    ExpectError(platform.SetBrightness(-1), ErrorCode::INVALID_ARGUMENT);
    ExpectError(platform.SetOutputVolume(101), ErrorCode::INVALID_ARGUMENT);
    ExpectError(platform.GetCalendarEvents(clock.utc_, clock.utc_), ErrorCode::INVALID_ARGUMENT);
    ExpectError(platform.AddCalendarEvent({}), ErrorCode::INVALID_ARGUMENT);
    ExpectError(platform.AddSystemReminder({}), ErrorCode::INVALID_ARGUMENT);
    ExpectError(
        platform.ScheduleLocalReminder({}, [](ActionResult) {}), ErrorCode::INVALID_ARGUMENT);

    CalendarEvent eventWithInvalidCalendar{
        .title_       = "Calendar test",
        .start_       = clock.utc_,
        .end_         = clock.utc_ + std::chrono::minutes(1),
        .calendar_id_ = "\xff"};
    ExpectError(platform.AddCalendarEvent(eventWithInvalidCalendar), ErrorCode::INVALID_ARGUMENT);
    SystemReminder reminderWithInvalidList{.title_ = "Reminder test", .list_id_ = ""};
    ExpectError(platform.AddSystemReminder(reminderWithInvalidList), ErrorCode::INVALID_ARGUMENT);
}

/**
 * @brief Checks that malformed desktop registrations fail before reaching a native service.
 * @param platform System backend under test.
 */
void CheckDesktopRegistrationInputs(const Backend& platform) {
    ExpectError(
        platform.SubscribeGlobalShortcut({ShortcutKey::A, ShortcutModifier::CONTROL}, {}),
        ErrorCode::INVALID_ARGUMENT);
    ExpectError(
        platform.SubscribeGlobalShortcut({static_cast<ShortcutKey>(255)}, [] {}),
        ErrorCode::INVALID_ARGUMENT);
    ExpectError(platform.SubscribePointerPosition({}), ErrorCode::INVALID_ARGUMENT);
    const auto pointer = platform.GetStatus(StatusTopic::POINTER);
    if (const auto* snapshot = std::get_if<StatusValue>(&pointer)) {
        Require(
            std::holds_alternative<PointerPosition>(*snapshot),
            "A pointer query must return a position");
    }
    TrayItemOptions tray;
    tray.menu_ = {
        {1,  "Open"},
        {1, "Close"}
    };
    ExpectError(platform.AddTrayItem(tray, [](const TrayEvent&) {}), ErrorCode::INVALID_ARGUMENT);
    tray.menu_.clear();
    tray.tooltip_ = "\xff";
    ExpectError(platform.AddTrayItem(tray, [](const TrayEvent&) {}), ErrorCode::INVALID_ARGUMENT);
    tray.tooltip_.clear();
    tray.icon_ = std::string("icon\0extra", 10);
    ExpectError(platform.AddTrayItem(tray, [](const TrayEvent&) {}), ErrorCode::INVALID_ARGUMENT);
}

/**
 * @brief Verifies a desktop callback can cancel itself while two callers remove the same item.
 */
void CheckDesktopEventCancellation() {
    using namespace std::chrono_literals;
    using Worker = Internal::SystemEventWorker<int>;

    std::promise<void>      active;
    auto                    callbackStarted = active.get_future();
    std::promise<void>      unblock;
    auto                    allowCancellation = unblock.get_future();
    std::atomic<int>        delivered{0};
    std::atomic<int>        released{0};
    std::shared_ptr<void>   registration(new int, [&](void* token) {
        delete static_cast<int*>(token);
        ++released;
      });
    std::shared_ptr<Worker> worker;
    worker = std::make_shared<Worker>([&](int) {
        if (++delivered == 1) {
            active.set_value();
            allowCancellation.get();
            worker->Stop(registration);
        }
    });
    worker->Start();
    worker->Send(1);
    if (callbackStarted.wait_for(5s) != std::future_status::ready) {
        unblock.set_value();
        worker->Stop(registration);
        throw std::runtime_error("The test event was never delivered");
    }

    worker->Send(2);
    const bool timedOut = !worker->StopAndWait(registration, 10ms);
    std::latch callers(2);
    const auto stop = [&] {
        callers.count_down();
        worker->Stop(registration);
    };
    auto first  = std::async(std::launch::async, stop);
    auto second = std::async(std::launch::async, stop);
    callers.wait();
    const bool waited = first.wait_for(20ms) == std::future_status::timeout &&
                        second.wait_for(0s) == std::future_status::timeout;
    unblock.set_value();
    first.get();
    second.get();

    worker->Send(3);
    Require(timedOut, "Timed cancellation did not report the blocked callback");
    Require(waited, "Cancelling while a callback runs must wait for its completion");
    Require(!registration && released == 1, "Concurrent stops must release one native token");
    Require(delivered == 1, "Cancellation must discard pending events");
}

/**
 * @brief Verifies that a busy consumer retains the first pending events and drops overflow.
 */
void CheckDesktopEventBacklog() {
    using namespace std::chrono_literals;
    using Worker                = Internal::SystemEventWorker<int>;
    constexpr int kPendingLimit = 256;
    constexpr int kSentinel     = 1000;

    std::promise<void>    active;
    auto                  started = active.get_future();
    std::promise<void>    release;
    auto                  allowDelivery = release.get_future();
    std::promise<void>    limit;
    auto                  drained = limit.get_future();
    std::promise<int>     sentinel;
    auto                  delivered = sentinel.get_future();
    int                   count     = 0;
    auto                  worker    = std::make_shared<Worker>([&](int event) {
        ++count;
        if (event == 0) {
            active.set_value();
            allowDelivery.get();
        } else if (event == kPendingLimit) {
            limit.set_value();
        } else if (event == kSentinel) {
            sentinel.set_value(count);
        }
    });
    std::shared_ptr<void> registration;
    worker->Start();
    worker->Send(0);
    if (started.wait_for(5s) != std::future_status::ready) {
        release.set_value();
        worker->Stop(registration);
        throw std::runtime_error("The test event did not reach the backlog worker");
    }
    for (int event = 1; event <= kPendingLimit + 32; ++event) {
        worker->Send(event);
    }
    release.set_value();
    const bool heldFirst = drained.wait_for(5s) == std::future_status::ready;
    worker->Send(kSentinel);
    const bool receivedSentinel = delivered.wait_for(5s) == std::future_status::ready;
    worker->Stop(registration);
    Require(
        heldFirst && receivedSentinel && delivered.get() == kPendingLimit + 2,
        "A busy desktop callback must preserve earlier events and drop overflow");
}

/**
 * @brief Verifies ordered input discontinuities, recovery and source loss under saturation.
 */
void CheckInputEventOverflow() {
    using namespace std::chrono_literals;
    using Kind   = GlobalInputEventKind;
    using Worker = Internal::SystemEventWorker<GlobalInputEvent>;

    // Fill the worker before starting it, then fill it again from a running callback.
    constexpr std::size_t   kPendingLimit = 256;
    std::vector<Kind>       delivered;
    std::promise<void>      terminal;
    auto                    finished = terminal.get_future();
    std::shared_ptr<Worker> worker;
    worker = std::make_shared<Worker>(
        [&](const GlobalInputEvent& event) {
            delivered.push_back(event.kind_);
            if (event.kind_ == Kind::EVENTS_DROPPED && delivered.size() == kPendingLimit + 1) {
                worker->Send({.kind_ = Kind::KEY_RELEASED});
            } else if (event.kind_ == Kind::KEY_RELEASED) {
                for (std::size_t index = 0; index < kPendingLimit + 2; ++index) {
                    worker->Send({.kind_ = Kind::KEY_PRESSED});
                }
                worker->End({.kind_ = Kind::SOURCE_LOST});
                worker->Send({.kind_ = Kind::KEY_RELEASED});
            } else if (event.kind_ == Kind::SOURCE_LOST) {
                terminal.set_value();
            }
        },
        GlobalInputEvent{.kind_ = Kind::EVENTS_DROPPED});

    for (std::size_t index = 0; index < kPendingLimit; ++index) {
        worker->Send({.kind_ = Kind::KEY_PRESSED});
    }
    worker->MarkDiscontinuity();
    std::shared_ptr<void> registration;
    worker->Start();
    const bool reachedTerminal = finished.wait_for(5s) == std::future_status::ready;
    worker->Stop(registration);

    std::vector<Kind> expected(kPendingLimit, Kind::KEY_PRESSED);
    expected.push_back(Kind::EVENTS_DROPPED);
    expected.push_back(Kind::KEY_RELEASED);
    expected.insert(expected.end(), kPendingLimit, Kind::KEY_PRESSED);
    expected.push_back(Kind::EVENTS_DROPPED);
    expected.push_back(Kind::SOURCE_LOST);
    Require(reachedTerminal && delivered == expected, "Input worker dropped a delivery marker");
}

/**
 * @brief Verifies that desktop cancellation releases captures and allows cleanup to reenter.
 */
void CheckDesktopResourceRelease() {
    using Worker                      = Internal::SystemEventWorker<int>;
    auto                     capture  = std::make_shared<int>(0);
    const std::weak_ptr<int> lifetime = capture;
    const auto               worker =
        std::make_shared<Worker>([capture = std::move(capture)](int) { ++*capture; });
    unsigned              cleaned = 0;
    std::shared_ptr<void> registration;
    registration = std::shared_ptr<int>(new int(0), [&](int* value) {
        delete value;
        worker->Stop(registration);
        ++cleaned;
    });
    worker->Start();
    worker->Stop(registration);
    Require(cleaned == 1 && !registration, "Reentrant teardown did not release the registration");
    Require(lifetime.expired(), "Closing the desktop worker retained callback captures");
}

/**
 * @brief Checks that a timed cancellation does not wait inside a blocked native destructor.
 */
void CheckDesktopTimedCleanup() {
    using namespace std::chrono_literals;
    using Worker = Internal::SystemEventWorker<int>;

    // Leases and callback captures have independent lifetimes and must both drain.
    std::promise<void>       releaseEntered;
    std::promise<void>       releaseNative;
    auto                     entered  = releaseEntered.get_future();
    const auto               release  = releaseNative.get_future().share();
    auto                     capture  = std::make_shared<int>(0);
    const std::weak_ptr<int> lifetime = capture;
    const auto            worker = std::make_shared<Worker>([capture = std::move(capture)](int) {});
    std::shared_ptr<void> registration(new int, [&](void* value) {
        delete static_cast<int*>(value);
        releaseEntered.set_value();
        release.wait();
    });
    worker->Start();
    auto caller =
        std::async(std::launch::async, [&] { return worker->StopAndWait(registration, 25ms); });
    const bool nativeCleanup = entered.wait_for(5s) == std::future_status::ready;
    const bool deadlineHeld  = caller.wait_for(2s) == std::future_status::ready;
    releaseNative.set_value();
    const bool reportedDrained = caller.get();
    Require(
        nativeCleanup && deadlineHeld && !reportedDrained,
        "Native cleanup blocked timed cancellation");
    Require(worker->StopAndWait(registration, 5s), "Native cleanup was not reported as complete");
    Require(!registration && lifetime.expired(), "Timed cancellation retained callback captures");
}

/**
 * @brief Verifies concurrent and callback-initiated status cancellation.
 * @param platform Backend under test.
 */
void CheckConcurrentStatusCancellation(const Backend& platform) {
    using namespace std::chrono_literals;
    std::promise<void>                active;
    auto                              started = active.get_future();
    std::promise<void>                unblock;
    auto                              allowCancellation = unblock.get_future();
    std::optional<StatusSubscription> subscription;
    auto                              capture  = std::make_shared<int>(0);
    const std::weak_ptr<int>          lifetime = capture;
    auto                              result   = platform.Subscribe(
        StatusTopic::CLOCK,
        [&, capture = std::move(capture)](const StatusEvent&) {
            ++*capture;
            active.set_value();
            allowCancellation.get();
            subscription->Cancel();
        },
        {1min, 1min});
    subscription.emplace(Value(std::move(result)));

    if (started.wait_for(5s) != std::future_status::ready) {
        unblock.set_value();
        subscription->Cancel();
        throw std::runtime_error("The test status callback was never delivered");
    }
    auto       cancel = std::async(std::launch::async, [&] { subscription->Cancel(); });
    const auto waited = cancel.wait_for(20ms) == std::future_status::timeout;
    unblock.set_value();
    cancel.get();
    Require(waited, "A status cancellation must wait for the active callback");
    Require(lifetime.expired(), "Status cancellation retained application captures");
}

#ifdef __APPLE__
/**
 * @brief Exercises initial login registration and cleanup in a disposable signed application.
 * @param platform Native macOS backend used by the test bundle.
 */
void CheckMacLoginStartup(const Backend& platform) {
    Require(IsLoginStartupTestBundle(), "Use a disposable macOS login startup test bundle");
    Require(
        Value(platform.GetLoginStartup()) == StartupState::DISABLED &&
            platform.Query(Capability::LOGIN_STARTUP) == Availability::AVAILABLE,
        "A new bundle must report disabled login startup and allow registration");
    Value(platform.SetLoginStartup(false));

    // Remove the test item before checking results, even if registration reported an error.
    const auto enabled      = platform.SetLoginStartup(true);
    const auto registration = platform.GetLoginStartup();
    const auto capability   = platform.Query(Capability::LOGIN_STARTUP);
    Value(platform.SetLoginStartup(false));
    Value(enabled);
    const auto state = Value(registration);
    Require(
        (state == StartupState::ENABLED && capability == Availability::AVAILABLE) ||
            (state == StartupState::AWAITING_APPROVAL &&
             capability == Availability::AUTHORIZATION_REQUIRED),
        "Registration must publish the native login status and approval requirement");
    Require(
        Value(platform.GetLoginStartup()) == StartupState::DISABLED,
        "The test login item must be disabled after cleanup");
    Value(platform.SetLoginStartup(false));
    std::cout << "macOS login startup registration and cleanup passed\n";
}

/**
 * @brief Verifies native delivery before the sampling interval and after a callback exception.
 * @param platform Backend instance exercised by the test.
 */
void CheckNativeClockNotifications(const Backend& platform) {
    std::promise<StatusEvent> first;
    std::promise<StatusEvent> second;
    auto                      initial = first.get_future();
    auto                      changed = second.get_future();
    std::atomic<unsigned>     count{0};
    auto                      subscription = Value(platform.Subscribe(
        StatusTopic::CLOCK,
        [&](const StatusEvent& event) {
            switch (++count) {
            case 1:
                first.set_value(event);
                throw std::runtime_error("Simulated subscriber failure");
            case 2:  second.set_value(event); break;
            default: break;
            }
        },
        {std::chrono::milliseconds::max(), std::chrono::milliseconds::max()}));
    Require(
        initial.wait_for(std::chrono::seconds(3)) == std::future_status::ready,
        "The native watcher must provide an initial status");
    const auto initial_event = initial.get();
    Require(
        initial_event.source_ != ObservationSource::SAMPLED &&
            initial_event.reason_ == StatusEventReason::INITIAL,
        "macOS clock observation should attach to Foundation notifications");

    PostTestClockChange();
    Require(
        changed.wait_for(std::chrono::seconds(3)) == std::future_status::ready,
        "The native notification must arrive before the sampling interval");
    const auto update = changed.get();
    Require(
        update.sequence_ == 2 && update.previous_ && update.reason_ == StatusEventReason::CHANGED &&
            update.source_ != ObservationSource::SAMPLED,
        "The native update must include source, prior status, and sequence");

    subscription.Cancel();
    PostTestClockChange();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    Require(count == 2, "Cancellation must suppress new native updates");
}

/**
 * @brief Simulates delayed native completions racing with replacement and cancellation.
 */
void CheckAppleNotificationOrdering() {
    Internal::AppleNotificationQueue            queue;
    Internal::AppleNotificationQueue::IsCurrent originalCurrent;
    ScheduleCompletion                          finishOriginal;
    ScheduleCompletion                          finishReplacement;
    std::optional<ActionResult>                 originalResult;
    std::optional<ActionResult>                 discardedResult;
    std::optional<ActionResult>                 replacementResult;
    std::vector<std::string>                    nativeCalls;
    unsigned                                    originalCompletions = 0;

    queue.Schedule(
        "same",
        [&](auto current, auto done) {
            nativeCalls.emplace_back("original add");
            originalCurrent = std::move(current);
            finishOriginal  = std::move(done);
        },
        [&](ActionResult result) {
            ++originalCompletions;
            originalResult = std::move(result);
            throw std::runtime_error("Simulated notification consumer failure");
        });
    Require(originalCurrent(), "A new reminder must begin as current");
    queue.Schedule(
        "same",
        [&](auto, auto done) {
            nativeCalls.emplace_back("discarded add");
            done(std::monostate{});
        },
        [&](ActionResult result) { discardedResult = std::move(result); });
    queue.Cancel("same", [&] { nativeCalls.emplace_back("remove"); });
    Require(!originalCurrent(), "Cancellation must invalidate an in-flight add");
    Require(discardedResult.has_value(), "Cancellation must complete the replaced queued add");
    ExpectError(*discardedResult, ErrorCode::CANCELLED);

    queue.Schedule(
        "same",
        [&](auto, auto done) {
            nativeCalls.emplace_back("replacement add");
            finishReplacement = std::move(done);
        },
        [&](ActionResult result) { replacementResult = std::move(result); });
    queue.Schedule(
        "independent",
        [&](auto, auto done) {
            nativeCalls.emplace_back("independent add");
            done(std::monostate{});
        },
        {});
    Require(
        nativeCalls == std::vector<std::string>{"original add", "independent add"},
        "An in-flight add must only block later changes to its own ID");

    finishOriginal(std::monostate{});
    Require(
        nativeCalls ==
            std::vector<std::string>{
                "original add", "independent add", "remove", "replacement add"},
        "A queued removal must run after the in-flight add and before the next add");
    Require(originalResult.has_value(), "A superseded in-flight add must complete");
    ExpectError(*originalResult, ErrorCode::CANCELLED);
    finishOriginal(std::monostate{});
    Require(originalCompletions == 1, "A duplicate native reply must not advance the queue");
    finishReplacement(std::monostate{});
    Require(
        replacementResult && std::holds_alternative<std::monostate>(*replacementResult),
        "The latest add must report the native success");
}

/**
 * @brief Verifies that inline replies and reentrant submissions preserve application ordering.
 */
void CheckAppleNotificationCompletionOrder() {
    Internal::AppleNotificationQueue queue;
    ScheduleCompletion               finishFirst;
    std::vector<int>                 callbacks;
    bool                             replacementStarted = false;
    bool                             firstCancelled     = false;
    bool                             nativeProgress     = false;
    queue.Schedule(
        "same",
        [&](auto, auto done) { finishFirst = std::move(done); },
        [&](ActionResult result) {
            const auto* error = std::get_if<Error>(&result);
            firstCancelled    = error && error->code_ == ErrorCode::CANCELLED;
            nativeProgress    = replacementStarted;
            callbacks.push_back(1);

            // A caller may enqueue another reminder or observe a duplicate reply here.
            finishFirst(std::monostate{});
            queue.Schedule(
                "same",
                [](auto, auto done) { done(std::monostate{}); },
                [&](ActionResult) { callbacks.push_back(3); });
        });
    queue.Schedule(
        "same",
        [&](auto, auto done) {
            replacementStarted = true;
            done(std::monostate{});
        },
        [&](ActionResult) { callbacks.push_back(2); });

    finishFirst(std::monostate{});
    Require(firstCancelled, "The original reply must reflect replacement");
    Require(nativeProgress, "The native queue must continue before delivering the first callback");
    Require(
        callbacks == std::vector<int>{1, 2, 3},
        "Inline and reentrant completions must follow native submission order");
}
#endif

#ifdef __linux__
/**
 * @brief Verifies login startup changes in an isolated XDG configuration directory.
 * @param temp Parent directory for the test's temporary configuration.
 */
void CheckLinuxLoginStartup(const std::filesystem::path& temp) {
    auto pattern = (temp / "nxr-platform-tests-XXXXXX").string();
    Require(mkdtemp(pattern.data()) != nullptr, "Could not create a private test directory");

    struct Cleanup {
        std::filesystem::path directory_;

        ~Cleanup() {
            std::error_code ignored;
            std::filesystem::remove_all(directory_, ignored);
        }
    } cleanup{pattern};

    Require(setenv("XDG_CONFIG_HOME", pattern.c_str(), 1) == 0, "Could not set test config path");
    const auto systemConfig = cleanup.directory_ / "system-config";
    Require(
        setenv("XDG_CONFIG_DIRS", systemConfig.c_str(), 1) == 0, "Could not isolate system config");
    const auto executable = cleanup.directory_ / "App with space and 50%";
    std::filesystem::create_symlink("/proc/self/exe", executable);
    auto platform = CreateBackend({"org.nxr.test", executable});
    Require(
        platform->Query(Capability::LOGIN_STARTUP) == Availability::AVAILABLE,
        "Isolated XDG login registration must be available");
    Require(
        Value(platform->GetLoginStartup()) == StartupState::DISABLED,
        "Login item exists before creation");
    Value(platform->SetLoginStartup(true));
    Require(
        Value(platform->GetLoginStartup()) == StartupState::REGISTERED,
        "Login item was not registered");
    const auto        entry = cleanup.directory_ / "autostart" / "org.nxr.test.platform.desktop";
    std::ifstream     input(entry);
    const std::string body(std::istreambuf_iterator<char>(input), {});
    Require(
        body.find("50%%\"") != std::string::npos, "Desktop Entry Exec must escape percent signs");
    std::ofstream(entry, std::ios::app) << "Hidden = true\n";
    Require(
        Value(platform->GetLoginStartup()) == StartupState::DISABLED,
        "Hidden entry must be disabled");
    Value(platform->SetLoginStartup(true));
    Require(
        Value(platform->GetLoginStartup()) == StartupState::REGISTERED,
        "Login item was not restored");
    Value(platform->SetLoginStartup(false));
    Value(platform->SetLoginStartup(false));
    Require(!std::filesystem::exists(entry), "Disabling did not remove the registration");

    const auto inherited = systemConfig / "autostart" / entry.filename();
    std::filesystem::create_directories(inherited.parent_path());
    const std::string inheritedBody = "[Desktop Entry]\nType=Application\nExec=/bin/true\n";
    std::ofstream(inherited) << inheritedBody;
    Require(
        Value(platform->GetLoginStartup()) == StartupState::REGISTERED,
        "The system-wide registration was not detected");
    Value(platform->SetLoginStartup(false));
    Value(platform->SetLoginStartup(false));
    Require(
        Value(platform->GetLoginStartup()) == StartupState::DISABLED,
        "Disabling should hide the inherited registration");
    std::ifstream systemEntry(inherited);
    Require(
        std::string(std::istreambuf_iterator<char>(systemEntry), {}) == inheritedBody,
        "Disabling changed the system-wide registration");
    systemEntry.close();
    Value(platform->SetLoginStartup(true));
    Require(
        Value(platform->GetLoginStartup()) == StartupState::REGISTERED,
        "Enabling should replace the personal override");
    std::filesystem::remove(inherited);
    Value(platform->SetLoginStartup(false));

    Require(mkfifo(entry.c_str(), 0600) == 0, "Could not create a login path conflict");
    ExpectError(platform->GetLoginStartup(), ErrorCode::CONFLICT);
    Require(std::filesystem::remove(entry), "Could not clean up the test FIFO");
    std::filesystem::create_directory(entry);
    ExpectError(platform->GetLoginStartup(), ErrorCode::CONFLICT);
    Require(
        std::holds_alternative<Error>(platform->SetLoginStartup(false)) &&
            std::filesystem::is_directory(entry),
        "Disabling login startup removed a directory at the configured path");
    std::filesystem::remove(entry);
    std::ofstream(entry) << std::string(65537, 'x');
    ExpectError(platform->GetLoginStartup(), ErrorCode::SYSTEM_ERROR);
}
#endif

#if defined(_WIN32)
/**
 * @brief Records the file handed to this executable by a disposable Shell handler.
 * @return Process success when the complete document was readable.
 */
int ReceiveWindowsFileOpen() {
    int                          count = 0;
    auto*                        args  = CommandLineToArgvW(GetCommandLineW(), &count);
    const XOS::Common::ScopeExit release([&]() noexcept { LocalFree(args); });
    if (!args || count != 3) {
        return 1;
    }
    const std::filesystem::path path(args[2]);
    std::ifstream               input(path);
    const std::string           content(std::istreambuf_iterator<char>(input), {});
    std::ofstream               observed(path.parent_path() / "received");
    observed << content;
    return input.bad() || !observed ? 1 : 0;
}

/**
 * @brief Opens a file in a disposable registered handler while the caller is COM MTA.
 * @param platform Windows backend running in this dedicated test process.
 */
void CheckWindowsMtaFileOpen(const Backend& platform) {
    using namespace std::chrono_literals;
    if (platform.Query(Capability::OPEN_FILE_WITH_APPLICATION) != Availability::AVAILABLE) {
        std::cout << "Windows Shell launch requires an interactive session\n";
        return;
    }
    auto fixture = XOS::Common::TemporaryDirectory::Create();
    Require(static_cast<bool>(fixture), "Could not create Windows file-open fixtures");
    const auto&    root     = fixture.GetValue().Path();
    const auto     path     = root / L"document with spaces \u00e9.txt";
    constexpr auto kPayload = "Windows file-open fixture";
    std::ofstream(path) << kPayload;

    const auto id = "NxrOpenTest." + std::to_string(GetCurrentProcessId()) + "." +
                    std::to_string(GetTickCount64());
    const auto key        = L"Software\\Classes\\" + std::wstring(id.begin(), id.end());
    const auto commandKey = key + L"\\shell\\open\\command";
    // Some Wine releases expose only the virtual machine classes through HKEY_CLASSES_ROOT.
    // Native Windows always registers this disposable handler in the user's classes.
    const auto registry = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version")
                              ? HKEY_LOCAL_MACHINE
                              : HKEY_CURRENT_USER;
    HKEY       entry    = nullptr;
    Require(
        RegCreateKeyExW(
            registry, commandKey.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &entry, nullptr) ==
            ERROR_SUCCESS,
        "Could not register the disposable Shell handler");
    const XOS::Common::ScopeExit removeHandler([&]() noexcept {
        RegCloseKey(entry);
        (void)RegDeleteTreeW(registry, key.c_str());
    });
    std::wstring                 executable(32768, L'\0');
    const auto                   size =
        GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    Require(size && size < executable.size(), "Could not locate the file handler test executable");
    executable.resize(size);
    const auto command = L"\"" + executable + L"\" --receive-opened-file \"%1\"";
    Require(
        RegSetValueExW(
            entry,
            nullptr,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(command.c_str()),
            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS,
        "Could not store the disposable handler command");

    const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Require(SUCCEEDED(apartment), "Could not initialize the caller as MTA");
    const XOS::Common::ScopeExit closeApartment([]() noexcept { CoUninitialize(); });
    Value(platform.OpenFile(path, {FileOpenMode::SPECIFIC_APPLICATION, id}));
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    do {
        std::ifstream     observed(root / "received");
        const std::string received(std::istreambuf_iterator<char>(observed), {});
        if (received == kPayload) {
            std::cout << "Windows MTA file handler received the document\n";
            return;
        }
        std::this_thread::sleep_for(20ms);
    } while (std::chrono::steady_clock::now() < deadline);
    Require(false, "The Windows Shell handler did not receive the original document");
}

/**
 * @brief Exercises registration, query and repeated removal with a disposable Run value.
 */
void CheckWindowsLoginStartup() {
    const auto id = "org.nxr.test.startup." + std::to_string(GetCurrentProcessId()) + "." +
                    std::to_string(GetTickCount64());
    const auto wideId   = std::wstring(id.begin(), id.end());
    const auto platform = CreateBackend({id, {}});
    Require(
        Value(platform->GetLoginStartup()) == StartupState::DISABLED,
        "Disposable Windows login entry already exists");
    const XOS::Common::ScopeExit cleanup([&]() noexcept {
        (void)RegDeleteKeyValueW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
            wideId.c_str());
    });
    Value(platform->SetLoginStartup(true));
    Value(platform->SetLoginStartup(true));
    Require(
        Value(platform->GetLoginStartup()) == StartupState::Registered,
        "Windows did not register login startup");
    Value(platform->SetLoginStartup(false));
    Value(platform->SetLoginStartup(false));
    Require(
        Value(platform->GetLoginStartup()) == StartupState::DISABLED,
        "The Windows login entry was not removed");
}
#endif

}  // namespace

/**
 * @brief Runs the regression tests and reports any failed assertion.
 * @param argc Number of command-line arguments.
 * @param argv Command-line arguments including the program name.
 * @return Zero when the run completes successfully, or a nonzero exit status on failure.
 */
int main(int argc, char** argv) {
    try {
        auto platform = CreateBackend({"org.nxr.test", {}});
#if defined(_WIN32)
        if (argc == 3 && std::string_view(argv[1]) == "--receive-opened-file") {
            return ReceiveWindowsFileOpen();
        }
        if (argc == 2 && std::string_view(argv[1]) == "--file-open-mta") {
            CheckWindowsMtaFileOpen(*platform);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--login-startup") {
            CheckWindowsLoginStartup();
            return 0;
        }
#endif
        if (argc == 2 && std::string_view(argv[1]) == "--file-open") {
            CheckFileOpen(*platform);
            return 0;
        }
#if defined(__linux__)
        if (argc == 2 && std::string_view(argv[1]) == "--file-open-handler") {
            CheckLinuxFileOpenHandler(*platform);
            return 0;
        }
#endif
        if (argc == 2 && std::string_view(argv[1]) == "--directories") {
            CheckDirectories(*platform);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--environment") {
            CheckEnvironment(*platform);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--resources") {
            CheckResourceInventory(*platform);
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "--global-input") {
            CheckInputEventOverflow();
            CheckDesktopTimedCleanup();
            CheckGlobalInputRegistration(*platform);
            return 0;
        }
#ifdef __APPLE__
        if (argc == 2 && std::string_view(argv[1]) == "--mac-login-startup") {
            CheckMacLoginStartup(*platform);
            return 0;
        }
#endif
        Require(
            platform->System() != OperatingSystem::UNKNOWN, "Expected a native desktop backend");
        Require(
            platform->Query(Capability::SYSTEM_INFO) == Availability::AVAILABLE,
            "Missing system capability");

        const auto info = Value(platform->GetSystemInfo());
        Require(
            !info.name_.empty() && !info.version_.empty() && !info.architecture_.empty() &&
                info.logical_cpu_count_ > 0,
            "System information is incomplete");

        const auto memory = Value(platform->GetMemoryInfo());
        Require(
            memory.total_bytes_ > 0 &&
                (!memory.available_bytes_ || *memory.available_bytes_ <= memory.total_bytes_),
            "Invalid memory capacity");

        Require(
            platform->Query(Directory::TEMPORARY) == Availability::AVAILABLE,
            "Missing temporary directory");
        const auto temp = Value(platform->GetDirectory(Directory::TEMPORARY));
        Require(
            temp.is_absolute() && std::filesystem::is_directory(temp),
            "Invalid temporary directory");
        const auto config = Value(platform->GetDirectory(Directory::CONFIGURATION));
        Require(config.is_absolute() && config != temp, "Invalid configuration directory");

        const auto space = Value(platform->GetStorageInfo(temp));
        Require(
            space.total_bytes_ > 0 && space.available_bytes_ <= space.total_bytes_,
            "Invalid storage capacity");
        ExpectError(platform->OpenPath({}), ErrorCode::INVALID_ARGUMENT);
        ExpectError(platform->RevealPath({}), ErrorCode::INVALID_ARGUMENT);
        ExpectError(platform->GetStorageInfo({}), ErrorCode::INVALID_ARGUMENT);
        ExpectError(platform->OpenWebPage("file:///etc/passwd"), ErrorCode::INVALID_ARGUMENT);
        ExpectError(platform->OpenWebPage("https:///missing-host"), ErrorCode::INVALID_ARGUMENT);
        ExpectError(
            platform->OpenWebPage("https://example.com/has space"), ErrorCode::INVALID_ARGUMENT);
        ExpectError(
            platform->FindProcess(ProcessMatch::EXECUTABLE_PATH, "relative"),
            ErrorCode::INVALID_ARGUMENT);

        CheckCapabilityContracts(*platform);
        CheckProcessInventory(*platform);
        CheckSingleInstance(temp);
        CheckStatusSubscription(*platform);
        CheckDesktopRegistrationInputs(*platform);
        CheckDesktopEventCancellation();
        CheckDesktopEventBacklog();
        CheckDesktopResourceRelease();
        CheckConcurrentStatusCancellation(*platform);
#ifdef __APPLE__
        CheckNativeClockNotifications(*platform);
        CheckAppleNotificationOrdering();
        CheckAppleNotificationCompletionOrder();
#endif

        Require(argc > 0, "Missing executable path");
#ifdef __linux__
        const auto executable = std::filesystem::read_symlink("/proc/self/exe");
#else
        const auto executable = std::filesystem::canonical(argv[0]);
#endif
        const auto             path_utf8 = executable.u8string();
        const std::string_view process_path(
            reinterpret_cast<const char*>(path_utf8.data()), path_utf8.size());
        Require(
            Value(platform->FindProcess(ProcessMatch::EXECUTABLE_PATH, process_path)) ==
                RunningState::RUNNING,
            "The current process was not found by executable path");

        for (const auto page :
             {SettingsPage::THIS_APP,
              SettingsPage::WRITE_SYSTEM_SETTINGS,
              static_cast<SettingsPage>(999)}) {
            Require(
                platform->Query(page) == Availability::UNSUPPORTED,
                "Unsupported desktop settings page was advertised");
            ExpectError(platform->OpenSettings(page), ErrorCode::UNSUPPORTED);
        }
#ifdef __linux__
        CheckLinuxLoginStartup(temp);
#endif
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
