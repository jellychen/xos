/**
 * @file platform-apple-target-tests.cc
 * @brief Verifies the native backend and capability contract on Apple's mobile targets.
 */

#include <platform/adapter.h>

#include <TargetConditionals.h>

#include <filesystem>
#include <iostream>
#include <variant>

namespace {

using namespace XOS::Platform;

/**
 * @brief Checks whether an operation returned the portable unsupported error.
 * @param result API result to inspect.
 * @return True when the API rejected the operation as unsupported.
 */
bool IsUnsupported(const auto& result) {
    const auto* error = std::get_if<Error>(&result);
    return error && error->code_ == ErrorCode::UNSUPPORTED;
}

}  // namespace

/**
 * @brief Exercises the public adapter without authorization dialogs or device changes.
 * @return Zero when the native identity and shared capability contract match the target.
 */
int RunPlatformAppleTargetTests() {
#if TARGET_OS_WATCH
    constexpr auto expected_system = OperatingSystem::WATCHOS;
    constexpr auto expected_name   = "watchOS";
#elif TARGET_OS_VISION
    constexpr auto expected_system = OperatingSystem::VISIONOS;
    constexpr auto expected_name   = "visionOS";
#elif TARGET_OS_TV
    constexpr auto expected_system = OperatingSystem::TVOS;
    constexpr auto expected_name   = "tvOS";
#elif TARGET_OS_IOS
    constexpr auto expected_system = OperatingSystem::IOS;
    constexpr auto expected_name   = "iOS";
#else
#error This test requires an Apple mobile SDK.
#endif

    const auto  backend     = CreateBackend();
    const auto  system_info = backend->GetSystemInfo();
    const auto* system      = std::get_if<SystemInfo>(&system_info);
    if (backend->System() != expected_system || !system || system->name_ != expected_name ||
        backend->Query(StatusTopic::CLOCK, StatusOperation::READ).availability_ !=
            Availability::AVAILABLE) {
        std::cerr << "The expected native Apple backend was not selected\n";
        return 1;
    }

    if (backend->Query(Capability::FILE_WATCH) != Availability::UNSUPPORTED ||
        !IsUnsupported(backend->GetDirectory(Directory::DESKTOP))) {
        std::cerr << "An unsupported desktop capability was exposed\n";
        return 1;
    }

#if TARGET_OS_WATCH || TARGET_OS_TV || TARGET_OS_VISION
    if (backend->Query(StatusTopic::DISPLAY, StatusOperation::SUBSCRIBE).availability_ !=
            Availability::UNSUPPORTED ||
        !IsUnsupported(backend->GetDisplayStatus()) || !IsUnsupported(backend->SetBrightness(50)) ||
        !IsUnsupported(backend->Subscribe(StatusTopic::DISPLAY, [](const StatusEvent&) {}))) {
        std::cerr << "An unsupported Apple capability was exposed\n";
        return 1;
    }
#endif

#if TARGET_OS_WATCH
    if (backend->Query(ScheduleCapability::WRITE_CALENDAR) != Availability::UNSUPPORTED ||
        backend->Query(ScheduleCapability::SYSTEM_REMINDER) != Availability::UNSUPPORTED) {
        std::cerr << "Unsupported watchOS EventKit writes were exposed\n";
        return 1;
    }
#endif

#if TARGET_OS_TV
    // Apple TV exposes purgeable filesystem locations and native application audio state.
    const auto  cache    = backend->GetDirectory(Directory::CACHE);
    const auto  temp     = backend->GetDirectory(Directory::TEMPORARY);
    const auto  memory   = backend->GetMemoryInfo();
    const auto* physical = std::get_if<MemoryInfo>(&memory);
    const auto  clock    = backend->Query(StatusTopic::CLOCK, StatusOperation::SUBSCRIBE);
    if (!std::holds_alternative<std::filesystem::path>(cache) ||
        !std::holds_alternative<std::filesystem::path>(temp) || !physical ||
        physical->total_bytes_ == 0 ||
        clock.observation_ != ObservationSource::NATIVE_AND_SAMPLED ||
        !std::holds_alternative<AudioStatus>(backend->GetAudioStatus()) ||
        !std::holds_alternative<AudioDevicesStatus>(backend->GetAudioDevices())) {
        std::cerr << "The Apple TV system snapshot or native status source is unavailable\n";
        return 1;
    }
    if (!IsUnsupported(backend->GetDirectory(Directory::DATA)) ||
        !IsUnsupported(backend->GetDirectory(Directory::CONFIGURATION)) ||
        backend->Query(Capability::SINGLE_INSTANCE) != Availability::UNSUPPORTED ||
        backend->Query(ScheduleCapability::WRITE_CALENDAR) != Availability::UNSUPPORTED ||
        !IsUnsupported(backend->SetOutputVolume(50))) {
        std::cerr << "An unsupported Apple TV system operation was exposed\n";
        return 1;
    }
#endif
    return 0;
}

#if !defined(NXR_PLATFORM_SDK_APPLE_TARGET_TEST)
/**
 * @brief Runs the Apple target checks from a command-line test host.
 * @return Status of the native capability checks.
 */
int main() {
    return RunPlatformAppleTargetTests();
}
#endif
