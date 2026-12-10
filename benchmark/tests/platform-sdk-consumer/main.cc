/**
 * @file main.cc
 * @brief Exercises the installed platform SDK from a separate build.
 */

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
// Exercise coexistence with the Windows SDK when the host includes it first.
#include <windows.h>
#endif

#include <platform/adapter.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <memory>
#include <string_view>

#if defined(__wasi__)
#include <utility>
#include <unistd.h>
#endif

#if defined(NXR_PLATFORM_SDK_APPLE_TARGET_TEST)
/**
 * @brief Checks the installed native backend's identity and capability contract.
 * @return Zero when the target-specific checks pass.
 */
int RunPlatformAppleTargetTests();
#endif

namespace {

using namespace XOS::Platform;
using namespace std::chrono_literals;

/**
 * @brief Creates, reads and removes a file in an isolated child of the temporary directory.
 * @param temporary Absolute temporary path returned by the installed backend.
 * @return True when the reported directory can be used for application storage.
 */
bool CheckTemporaryWrite(const std::filesystem::path& temporary) {
    const auto      suffix  = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto      scratch = temporary / ("nxr-platform-sdk-write-" + std::to_string(suffix));
    std::error_code error;
    if (!std::filesystem::create_directory(scratch, error)) {
        return false;
    }
    const auto    file = scratch / "probe";
    std::ofstream output(file);
    output << "platform";
    output.close();
    std::ifstream input(file);
    std::string   contents;
    input >> contents;
    input.close();
    std::filesystem::remove(file, error);
#if defined(__wasi__)
    // wasi-libc exposes separate unlink and rmdir operations on the host.
    const bool cleaned = rmdir(scratch.c_str()) == 0;
#else
    const bool cleaned = std::filesystem::remove(scratch, error);
#endif
    return cleaned && output && contents == "platform";
}

/**
 * @brief Checks that the directory API returns absolute paths within the target's supported scope.
 * @param backend Installed platform backend.
 * @return True when the common directory contracts hold.
 */
bool CheckDirectoryEntryPoints(const Backend& backend) {
    for (const auto directory :
         {Directory::HOME,
          Directory::TEMPORARY,
          Directory::DATA,
          Directory::CONFIGURATION,
          Directory::CACHE,
          Directory::LOCAL_APP_DATA,
          Directory::DOWNLOADS}) {
        const auto result = backend.GetDirectory(directory);
        const auto status = backend.Query(directory);
        if (const auto* path = std::get_if<std::filesystem::path>(&result)) {
            if (!path->is_absolute() || status != Availability::AVAILABLE ||
                (directory == Directory::TEMPORARY && !CheckTemporaryWrite(*path))) {
                std::cerr << "Invalid or inaccessible resolved directory "
                          << static_cast<int>(directory) << '\n';
                return false;
            }
            continue;
        }
        const auto& error        = std::get<Error>(result);
        const bool  hostSpecific = backend.System() == OperatingSystem::WASI ||
                                  backend.System() == OperatingSystem::HARMONYOS ||
                                  backend.System() == OperatingSystem::HARMONYOS_WEARABLE ||
                                  backend.System() == OperatingSystem::UNKNOWN;
        const bool purgeable =
            backend.System() == OperatingSystem::TVOS &&
            (directory == Directory::DATA || directory == Directory::CONFIGURATION ||
             directory == Directory::LOCAL_APP_DATA);
        const bool required = directory == Directory::TEMPORARY ||
                              (!hostSpecific && !purgeable && directory != Directory::DOWNLOADS);
        const auto expected = error.code_ == ErrorCode::UNSUPPORTED ? Availability::UNSUPPORTED
                              : error.code_ == ErrorCode::PERMISSION_DENIED
                                  ? Availability::AUTHORIZATION_REQUIRED
                                  : Availability::UNAVAILABLE;
        if (required || status != expected) {
            std::cerr << "Directory " << static_cast<int>(directory) << ": " << error.message_
                      << '\n';
            return false;
        }
    }
    switch (backend.System()) {
    case OperatingSystem::ANDROID_OS:
    case OperatingSystem::WEAR_OS:
    case OperatingSystem::IOS:
    case OperatingSystem::WATCHOS:
    case OperatingSystem::TVOS:
    case OperatingSystem::VISIONOS: {
        const auto  desktop = backend.GetDirectory(Directory::DESKTOP);
        const auto* error   = std::get_if<Error>(&desktop);
        return error && error->code_ == ErrorCode::UNSUPPORTED;
    }
    default: return true;
    }
}

#if defined(__EMSCRIPTEN__)
/**
 * @brief Checks a default guest home and an app data directory inside a host-selected base.
 * @return Zero if the data directory can be written and invalid bases are rejected.
 */
int CheckEmscriptenDirectories() {
    constexpr std::string_view kAppId  = "org.nxr.platform-sdk-test";
    const auto                 backend = CreateBackend({.application_id_ = std::string(kAppId)});
    const auto                 home    = backend->GetDirectory(Directory::HOME);
    const auto*                profile = std::get_if<std::filesystem::path>(&home);
    if (!profile || !std::filesystem::is_directory(*profile)) {
        std::cerr << "Emscripten did not resolve its virtual home directory\n";
        return 1;
    }

    const auto  temporary = backend->GetDirectory(Directory::TEMPORARY);
    const auto* temp      = std::get_if<std::filesystem::path>(&temporary);
    if (!temp) {
        return 1;
    }
    const auto      fixture = *temp / "nxr-platform-emscripten-directories";
    std::error_code error;
    if (!std::filesystem::create_directory(fixture, error) ||
        setenv("XDG_DATA_HOME", fixture.c_str(), 1) != 0) {
        return 1;
    }
    const auto  data    = backend->GetDirectory(Directory::DATA);
    const auto* storage = std::get_if<std::filesystem::path>(&data);
    const bool  wrote   = storage && *storage == fixture / kAppId &&
                       std::filesystem::create_directory(*storage, error) &&
                       CheckTemporaryWrite(*storage);
    std::filesystem::remove_all(fixture, error);

    if (setenv("XDG_DATA_HOME", "relative", 1) != 0 || !wrote || error ||
        backend->Query(Directory::DATA) != Availability::UNAVAILABLE ||
        backend->Query(Directory::DESKTOP) != Availability::UNSUPPORTED) {
        std::cerr << "Emscripten guest directory contract failed\n";
        return 1;
    }
    return 0;
}
#endif

#if defined(__wasi__)
/**
 * @brief Verifies temporary, home and data paths for each WASI host configuration.
 * @param expected Host mapping and environment scenario.
 * @return Zero when discovery and access match the host configuration.
 */
int CheckWasiDirectories(std::string_view expected) {
    const auto backend = CreateBackend({.application_id_ = "org.nxr.platform-sdk-test"});
    if (!backend) {
        std::cerr << "WASI did not create a platform backend\n";
        return 1;
    }
    const auto  env   = backend->GetEnvironmentValue("TMPDIR");
    const auto* value = std::get_if<std::optional<std::string>>(&env);
    if (!value || *value != "/nxr-wasi-test") {
        std::cerr << "WASI did not expose the configured TMPDIR\n";
        return 1;
    }
    const auto availability = backend->Query(Directory::TEMPORARY);
    const auto directory    = backend->GetDirectory(Directory::TEMPORARY);
    const auto home         = backend->GetDirectory(Directory::HOME);
    const auto data         = backend->GetDirectory(Directory::DATA);
    if (expected == "unmapped") {
        for (const auto& result : {directory, home, data}) {
            const auto* error = std::get_if<Error>(&result);
            if (!error || (error->code_ != ErrorCode::UNAVAILABLE &&
                           error->code_ != ErrorCode::PERMISSION_DENIED)) {
                std::cerr << "WASI accepted an unmapped host directory\n";
                return 1;
            }
        }
        return availability == Availability::UNAVAILABLE ||
                       availability == Availability::AUTHORIZATION_REQUIRED
                   ? 0
                   : 1;
    }
    const auto* profile = std::get_if<std::filesystem::path>(&home);
    if (!profile || *profile != **value ||
        backend->Query(Directory::HOME) != Availability::AVAILABLE) {
        std::cerr << "WASI did not resolve the preopened home directory\n";
        return 1;
    }
    const auto* storage = std::get_if<std::filesystem::path>(&data);
    if (expected == "relative-base") {
        const auto* error = std::get_if<Error>(&data);
        return error && error->code_ == ErrorCode::UNAVAILABLE ? 0 : 1;
    }

    // Verify each explicit base and its fallback independently.
    constexpr std::string_view kAppId     = "org.nxr.platform-sdk-test";
    const bool                 fallback   = expected == "home-fallback";
    const auto                 dataBase   = *profile / (fallback ? ".local/share" : "data");
    const auto                 configBase = *profile / (fallback ? ".config" : "config");
    const auto                 cacheBase  = *profile / (fallback ? ".cache" : "cache");
    const auto                 stateBase  = *profile / (fallback ? ".local/state" : "state");
    const std::pair<Directory, std::filesystem::path> expectedDirectories[] = {
        {          Directory::DATA,   dataBase / kAppId},
        {Directory::LOCAL_APP_DATA,            dataBase},
        { Directory::CONFIGURATION, configBase / kAppId},
        {         Directory::CACHE,  cacheBase / kAppId},
        {         Directory::STATE,  stateBase / kAppId},
    };
    for (const auto& [kind, path] : expectedDirectories) {
        const auto  result   = backend->GetDirectory(kind);
        const auto* resolved = std::get_if<std::filesystem::path>(&result);
        if (!resolved || *resolved != path || backend->Query(kind) != Availability::AVAILABLE) {
            std::cerr << "WASI did not resolve application directory " << static_cast<int>(kind)
                      << '\n';
            return 1;
        }
    }
    if (fallback) {
        return 0;
    }
    if (expected == "granted") {
        const auto* path = std::get_if<std::filesystem::path>(&directory);
        if (availability != Availability::AVAILABLE || !path || *path != **value) {
            std::cerr << "WASI did not resolve the preopened temporary directory\n";
            return 1;
        }
        std::ofstream file(*path / "platform-sdk-test.txt");
        file << "WASI temporary directory\n";
        file.close();
        if (!file) {
            std::cerr << "WASI could not write inside the preopened directory\n";
            return 1;
        }
        std::error_code error;
        if (!storage || !std::filesystem::create_directory(*storage, error) ||
            !CheckTemporaryWrite(*storage)) {
            std::cerr << "WASI could not use the application data path inside a host mount\n";
            return 1;
        }
        return 0;
    }
    return 1;
}
#endif

/**
 * @brief Checks that the installed package exports the process environment readers.
 * @param backend Installed platform backend.
 * @return True when both readers agree with the reported availability.
 */
bool CheckEnvironmentEntryPoints(const Backend& backend) {
    const auto availability = backend.Query(Capability::ENVIRONMENT_VARIABLES);
    const auto value        = backend.GetEnvironmentValue("PATH");
    const auto variables    = backend.ListEnvironmentVariables();
    if (availability == Availability::AVAILABLE) {
        return std::holds_alternative<std::optional<std::string>>(value) &&
               std::holds_alternative<std::vector<EnvironmentVariable>>(variables);
    }
    const auto* valueError = std::get_if<Error>(&value);
    const auto* listError  = std::get_if<Error>(&variables);
    return availability == Availability::UNSUPPORTED && valueError && listError &&
           valueError->code_ == ErrorCode::UNSUPPORTED &&
           listError->code_ == ErrorCode::UNSUPPORTED;
}

/**
 * @brief Checks hardware inventory entry points and the unsupported capability contract.
 * @param backend Installed platform backend.
 * @return True when the hardware APIs report consistent or explicitly unavailable results.
 */
bool CheckHardwareEntryPoints(const Backend& backend) {
    const auto cameras = backend.GetCameras();
    if (const auto* cameraError = std::get_if<Error>(&cameras);
        cameraError && cameraError->code_ == ErrorCode::UNSUPPORTED) {
        const auto  watch      = backend.SubscribeCameras([](const StatusEvent&) {});
        const auto* watchError = std::get_if<Error>(&watch);
        if (backend.Query(StatusTopic::CAMERAS, StatusOperation::READ).availability_ !=
                Availability::UNSUPPORTED ||
            !watchError || watchError->code_ != ErrorCode::UNSUPPORTED) {
            return false;
        }
    }
    const auto input = backend.GetInputDevices();
    if (const auto* snapshot = std::get_if<InputDevicesStatus>(&input)) {
        for (const auto& device : snapshot->devices_) {
            if (device.id_.empty()) {
                return false;
            }
        }
    } else if (std::get<Error>(input).code_ == ErrorCode::UNSUPPORTED) {
        const auto  watch = backend.SubscribeInputDevices([](const StatusEvent&) {});
        const auto* error = std::get_if<Error>(&watch);
        if (!error || error->code_ != ErrorCode::UNSUPPORTED) {
            return false;
        }
    }
    (void)backend.GetCameraCount();
    (void)backend.HasCamera();
    (void)backend.HasInputDevice(InputDeviceKind::KEYBOARD);
    (void)backend.HasMicrophone();
    (void)backend.HasSpeaker();
    (void)backend.HasBluetooth();
    (void)backend.IsBluetoothEnabled();
    (void)backend.GetBluetoothStatus();
    const auto  bluetooth      = backend.SubscribeBluetoothStatus({});
    const auto* bluetoothError = std::get_if<Error>(&bluetooth);
    if (!bluetoothError || bluetoothError->code_ != ErrorCode::INVALID_ARGUMENT) {
        return false;
    }
    return true;
}

/**
 * @brief Checks local interface addresses and the unsupported contract from the installed SDK.
 * @param backend Installed platform backend.
 * @return True when the provider exposes valid records or reports its capability accurately.
 */
bool CheckNetworkInterfaces(const Backend& backend) {
    const auto inventory = backend.GetNetworkInterfaces();
    if (const auto* error = std::get_if<Error>(&inventory)) {
        if (error->code_ != ErrorCode::UNSUPPORTED) {
            return backend.Query(StatusTopic::NETWORK_INTERFACES, StatusOperation::READ)
                       .availability_ != Availability::AVAILABLE;
        }
        const auto  subscription   = backend.SubscribeNetworkInterfaces([](const StatusEvent&) {});
        const auto* subscribeError = std::get_if<Error>(&subscription);
        return subscribeError && subscribeError->code_ == ErrorCode::UNSUPPORTED &&
               backend.Query(StatusTopic::NETWORK_INTERFACES, StatusOperation::READ)
                       .availability_ == Availability::UNSUPPORTED;
    }

    const auto& snapshot = std::get<NetworkInterfacesStatus>(inventory);
    for (const auto& entry : snapshot.interfaces_) {
        if (entry.id_.empty() || entry.name_.empty() ||
            (entry.mac_address_ && entry.mac_address_->size() != 17)) {
            return false;
        }
        for (const auto& address : entry.addresses_) {
            const bool ipv4 = address.family_ == IpAddressFamily::IPV4;
            if (address.address_.empty() || address.address_.find('%') != std::string::npos ||
                (address.prefix_length_ && *address.prefix_length_ > (ipv4 ? 32 : 128)) ||
                (ipv4 && address.scope_id_)) {
                return false;
            }
        }
    }
    return true;
}

/**
 * @brief Checks the installed input method API and its unsupported behavior.
 * @param backend Installed platform backend.
 * @return True when the observable query and typed result follow the portable contract.
 */
bool CheckInputMethodEntryPoints(const Backend& backend) {
    const auto method = backend.GetInputMethod();
    const auto read   = backend.Query(StatusTopic::INPUT_METHOD, StatusOperation::READ);
    if (const auto* snapshot = std::get_if<InputMethodStatus>(&method)) {
        return !snapshot->id_.empty() && !read.observation_ &&
               read.availability_ != Availability::UNSUPPORTED;
    }
    if (std::get<Error>(method).code_ == ErrorCode::UNSUPPORTED) {
        const auto subscription = backend.SubscribeInputMethod([](const StatusEvent&) {});
        const auto* error = std::get_if<Error>(&subscription);
        return read.availability_ == Availability::UNSUPPORTED && !read.observation_ && error &&
               error->code_ == ErrorCode::UNSUPPORTED;
    }
    return read.availability_ != Availability::UNSUPPORTED && !read.observation_;
}

/**
 * @brief Checks the public desktop entry points without changing any system state.
 * @param backend Installed platform backend.
 * @return True when invalid registrations fail and unsupported file watches report their status.
 */
bool CheckDesktopEntryPoints(const Backend& backend) {
    // Unsupported login startup must agree across querying and both mutation directions.
    if (backend.Query(Capability::LOGIN_STARTUP) == Availability::UNSUPPORTED) {
        const auto startup = backend.GetLoginStartup();
        const auto enable  = backend.SetLoginStartup(true);
        const auto disable = backend.SetLoginStartup(false);
        if (!std::holds_alternative<Error>(startup) ||
            std::get<Error>(startup).code_ != ErrorCode::UNSUPPORTED ||
            !std::holds_alternative<Error>(enable) ||
            std::get<Error>(enable).code_ != ErrorCode::UNSUPPORTED ||
            !std::holds_alternative<Error>(disable) ||
            std::get<Error>(disable).code_ != ErrorCode::UNSUPPORTED) {
            std::cerr << "Login startup did not report its unsupported capability\n";
            return false;
        }
    }
    const auto file = backend.OpenFile({}, {FileOpenMode::CHOOSE_APPLICATION, {}});
    if (!std::holds_alternative<Error>(file) ||
        std::get<Error>(file).code_ != ErrorCode::INVALID_ARGUMENT) {
        std::cerr << "File opening accepted an empty path\n";
        return false;
    }

    // Empty callbacks exercise the desktop API symbols without registering system resources.
    auto       files    = backend.WatchFiles({}, {});
    const auto limited  = backend.WatchFilesWithLimit({}, {}, {}, 1);
    auto       shortcut = backend.SubscribeGlobalShortcut({}, {});
    auto       tray     = backend.AddTrayItem({}, {});
    auto       input    = backend.SubscribeGlobalInput(GlobalInputDevice::MOUSE, {});
    if (auto* unexpected = std::get_if<FileWatchSubscription>(&files)) {
        (void)unexpected->CancelAndWait(5s);
    }
    if (auto* unexpected = std::get_if<GlobalShortcutSubscription>(&shortcut)) {
        (void)unexpected->CancelAndWait(5s);
    }
    if (auto* unexpected = std::get_if<TrayItem>(&tray)) {
        (void)unexpected->RemoveAndWait(5s);
    }
    if (auto* unexpected = std::get_if<GlobalInputSubscription>(&input)) {
        (void)unexpected->CancelAndWait(5s);
    }
    const auto* error        = std::get_if<Error>(&files);
    const auto* limitedError = std::get_if<Error>(&limited);
    if (!error || !limitedError || error->code_ != limitedError->code_ ||
        !std::holds_alternative<Error>(shortcut) || !std::holds_alternative<Error>(tray) ||
        !std::holds_alternative<Error>(input)) {
        std::cerr << "An empty callback unexpectedly registered a system resource\n";
        return false;
    }
    if (backend.Query(Capability::FILE_WATCH) == Availability::UNSUPPORTED &&
        error->code_ != ErrorCode::UNSUPPORTED) {
        std::cerr << "File watch did not report its unsupported capability\n";
        return false;
    }
    const auto volumes = backend.GetStorageVolumes();
    if (backend.Query(Capability::STORAGE_VOLUMES) == Availability::UNSUPPORTED) {
        const auto* unavailable = std::get_if<Error>(&volumes);
        if (!unavailable || unavailable->code_ != ErrorCode::UNSUPPORTED) {
            std::cerr << "Volume enumeration did not report its unsupported capability\n";
            return false;
        }
    }
    return true;
}

/**
 * @brief Starts and drains a clock subscription and checks that its callback is released.
 * @param backend Installed platform backend.
 * @return True when the initial snapshot arrives and cancellation releases callback ownership.
 */
bool CheckClockSubscription(const Backend& backend) {
#if defined(__wasi__) || (defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__))
    const auto result = backend.Subscribe(StatusTopic::CLOCK, [](const StatusEvent&) {});
    const auto* error = std::get_if<Error>(&result);
    const auto identity =
#if defined(__wasi__)
        OperatingSystem::WASI;
#else
        OperatingSystem::EMSCRIPTEN_RUNTIME;
#endif
    return backend.System() == identity &&
           backend.Query(StatusTopic::CLOCK, StatusOperation::READ).availability_ ==
               Availability::AVAILABLE &&
           backend.Query(StatusTopic::CLOCK, StatusOperation::SUBSCRIBE).availability_ ==
               Availability::UNSUPPORTED &&
           !backend.Query(StatusTopic::CLOCK, StatusOperation::SUBSCRIBE).observation_ &&
           error && error->code_ == ErrorCode::UNSUPPORTED;
#else
    // The worker owns the promise for as long as it retains the callback.
    auto                                    initial  = std::make_shared<std::promise<bool>>();
    auto                                    received = initial->get_future();
    const std::weak_ptr<std::promise<bool>> released = initial;
    auto                                    status   = backend.Subscribe(
        StatusTopic::CLOCK, [initial = std::move(initial)](const StatusEvent& event) {
            if (event.reason_ == StatusEventReason::INITIAL) {
                const auto* snapshot = std::get_if<StatusValue>(&event.current_);
                initial->set_value(snapshot && std::holds_alternative<ClockStatus>(*snapshot));
            }
        });
    auto* subscription = std::get_if<StatusSubscription>(&status);
    if (!subscription) {
        std::cerr << "The installed SDK could not start a clock subscription\n";
        return false;
    }
    const bool clockAvailable =
        received.wait_for(5s) == std::future_status::ready && received.get();
    if (!subscription->CancelAndWait(5s) || !clockAvailable || !released.expired()) {
        std::cerr << "The installed SDK did not deliver and drain a clock subscription\n";
        return false;
    }
    return true;
#endif
}

}  // namespace

/**
 * @brief Runs the installed SDK checks across repeated backend lifetimes.
 * @return Zero when every backend delivers and drains its subscriptions successfully.
 */
int RunPlatformSdkConsumer() {
    // Call the standalone public symbol from the installed library before creating a backend.
    const auto support = IsCurrentSystemSupported();
    if (support != XOS::SystemSupport::SUPPORTED &&
        support != XOS::SystemSupport::PARTIALLY_SUPPORTED &&
        support != XOS::SystemSupport::UNSUPPORTED) {
        std::cerr << "Platform SDK support query returned an unknown value\n";
        return 1;
    }
#if defined(NXR_PLATFORM_SDK_APPLE_TARGET_TEST)
    if (const int result = RunPlatformAppleTargetTests(); result != 0) {
        return result;
    }
#endif
    constexpr int kRounds = 8;
    for (int round = 1; round <= kRounds; ++round) {
        const auto backend = CreateBackend({.application_id_ = "org.nxr.platform-sdk-test"});
        if (!backend ||
            (round == 1 &&
             (!CheckHardwareEntryPoints(*backend) || !CheckNetworkInterfaces(*backend) ||
              !CheckInputMethodEntryPoints(*backend))) ||
            !CheckDirectoryEntryPoints(*backend) || !CheckEnvironmentEntryPoints(*backend) ||
            !CheckDesktopEntryPoints(*backend) || !CheckClockSubscription(*backend)) {
            std::cerr << "Platform SDK lifecycle failed in round " << round << '\n';
            return 1;
        }
    }
    std::cout << "Platform SDK consumer passed\n";
    return 0;
}

#if !defined(NXR_PLATFORM_SDK_UIKIT_TEST)
/**
 * @brief Runs the SDK checks from a command-line host.
 * @param argc Argument count.
 * @param argv Optional WebAssembly directory test selector.
 * @return Status of the SDK checks.
 */
int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
#if defined(__wasi__)
    if (argc == 2) {
        return CheckWasiDirectories(argv[1]);
    }
#elif defined(__EMSCRIPTEN__)
    if (argc == 2 && std::string_view(argv[1]) == "--guest-directories") {
        return CheckEmscriptenDirectories();
    }
#endif
    return RunPlatformSdkConsumer();
}
#endif
