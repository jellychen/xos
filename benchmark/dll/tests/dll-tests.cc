/**
 * @file dll-tests.cc
 * @brief Exercises loading, export enumeration, resolution and module lifetime.
 */

#include "fixture-api.h"
#include "components/dll/library.h"

#include <array>
#include <cstdlib>
#include <iostream>
#include <latch>
#include <thread>

namespace {

using XOS::Dll::ExportKind;
using XOS::Dll::Library;

/**
 * @brief Report a failed condition in both debug and release builds.
 * @param condition Condition to verify.
 * @param message Failure diagnostic.
 */
void Check(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

/**
 * @brief Verify a loader result before borrowing or moving its value.
 * @tparam T Success payload type.
 * @param result Loader result to check.
 */
template <class T>
void CheckResult(const XOS::Dll::Result<T>& result) {
    if (!result) {
        Check(false, result.GetError().message_);
    }
}

/**
 * @brief Verify concurrent first enumeration and queries that race with Unload().
 * @param library Loaded fixture reference to clear on the calling thread.
 */
void CheckConcurrentUnload(Library& library) {
    using Add = int (*)(int, int);
    std::array<XOS::Dll::ExportSnapshot, 2> snapshots;
    std::latch                              start{2};
    std::latch                              acquired{1};
    std::latch                              unloaded{1};

    std::thread worker([&] {
        start.arrive_and_wait();
        auto exports = library.GetExportSnapshot();
        CheckResult(exports);
        snapshots[0] = std::move(exports).GetValue();

        // Hold one reference across Unload(), then make lookups while the owner is being cleared.
        const auto existing = library.PinFunction<Add>("DllAdd");
        CheckResult(existing);
        acquired.count_down();
        for (int i = 0; i < 128; ++i) {
            const auto candidate = library.PinFunction<Add>("DllAdd");
            if (!candidate) {
                Check(
                    candidate.GetError().code_ == XOS::Dll::ErrorCode::FAILED,
                    "Concurrent lookup did not report an unloaded library");
                break;
            }
            Check(candidate.GetValue().get()(17, 25) == 42, "Concurrent lookup lost its image");
            const auto current = library.GetExportSnapshot();
            if (current) {
                Check(current.GetValue() == snapshots[0], "The export snapshot changed");
            } else {
                Check(
                    current.GetError().code_ == XOS::Dll::ErrorCode::FAILED,
                    "Concurrent enumeration did not report an unloaded library");
            }
        }
        unloaded.wait();
        Check(
            existing.GetValue().get()(20, 22) == 42, "Pinned function lost its image after unload");
        Check(!library.PinFunction<Add>("DllAdd"), "A new lookup succeeded after unload");
        Check(!library.GetExportSnapshot(), "A new export snapshot succeeded after unload");
    });

    start.arrive_and_wait();
    auto exports = library.GetExportSnapshot();
    CheckResult(exports);
    snapshots[1] = std::move(exports).GetValue();
    acquired.wait();
    library.Unload();
    unloaded.count_down();
    worker.join();
    Check(snapshots[0] == snapshots[1], "Concurrent enumeration published different snapshots");
}

}  // namespace

/**
 * @brief Verify a real shared-library fixture through the public loader API.
 * @param argc Argument count including the program name.
 * @param argv Arguments containing the native fixture path.
 * @return Zero on success.
 */
int main(int argc, char** argv) {
    Check(argc == 2, "Expected a fixture path");
    const std::filesystem::path path(argv[1]);
    Check(
        XOS::Dll::SupportsDynamicLoading() &&
            XOS::Dll::IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED,
        "The native loader build did not advertise system support");
    Check(!Library::Load({}), "Loaded an empty path");
#ifdef _WIN32
    Check(!Library::Load(argv[0]), "A PE executable was accepted as a DLL");
#endif
    const auto missing = Library::Load(path / "missing");
    Check(
        !missing && missing.GetError().code_ == XOS::Dll::ErrorCode::FAILED,
        "A missing file did not return a load failure");

    auto opened = Library::Load(path);
    CheckResult(opened);
    auto library = std::move(opened).GetValue();
    Check(library.IsLoaded() && !opened.GetValue().IsLoaded(), "Move did not transfer ownership");
    const auto add = library.GetFunction<int (*)(int, int)>("DllAdd");
    CheckResult(add);
    Check(add.GetValue()(17, 25) == 42, "Named function returned an unexpected value");
    const auto substring =
        library.GetFunction<int (*)(int, int)>(std::string_view("DllAddSuffix").substr(0, 6));
    CheckResult(substring);
    Check(substring.GetValue() == add.GetValue(), "Resolved bytes outside the name view");
    std::string longName = "DllAdd";
    longName.resize(128, 'x');
    Check(!library.GetAddress(longName), "Resolved a different symbol from a long name");
    Check(!library.GetAddress("DllMissing"), "Resolved an unknown symbol");
    Check(!library.GetAddress(std::string_view("DllAdd\0x", 8)), "Accepted an embedded null");
    const auto data = library.GetAddress("DllValue");
    CheckResult(data);
    Check(*static_cast<const int*>(data.GetValue()) == 23, "Resolved data has an unexpected value");

    // Match fixture definitions while allowing other toolchain-provided exports.
    const auto exports = library.GetExportSnapshot();
    CheckResult(exports);
    auto copy = library.EnumerateExports();
    CheckResult(copy);
    const auto symbolCount = copy.GetValue().size();
    copy.GetValue().clear();
    Check(exports.GetValue()->size() == symbolCount, "Export copy modified the shared snapshot");
    bool foundAdd  = false;
    bool foundData = false;
#ifdef _WIN32
    bool foundOrdinal   = false;
    bool foundForwarder = false;
#endif
#if defined(__linux__) && defined(__GLIBC__)
    unsigned foundVersions = 0;
#endif
    for (const auto& symbol : *exports.GetValue()) {
        if (symbol.name_ == "DllAdd") {
            foundAdd            = symbol.kind_ == ExportKind::FUNCTION;
            const auto function = library.GetFunction<int (*)(int, int)>(symbol);
            CheckResult(function);
            Check(function.GetValue() == add.GetValue(), "Record resolved a different address");
        } else if (symbol.name_ == "DllValue") {
            foundData           = symbol.kind_ == ExportKind::DATA;
            const auto function = library.GetFunction<int (*)()>(symbol);
            Check(!function, "Resolved a data export as a function");
            Check(!library.PinFunction<int (*)()>(symbol), "Pinned a data export as a function");
        }
#ifdef _WIN32
        else if (symbol.name_.empty() && symbol.ordinal_ == 17) {
            const auto ordinal = library.GetFunction<int (*)()>(symbol);
            CheckResult(ordinal);
            foundOrdinal = ordinal.GetValue()() == 17;
        } else if (symbol.name_ == "DllForwarded") {
            foundForwarder =
                symbol.kind_ == ExportKind::UNKNOWN && bool(library.GetAddress(symbol));
        }
#endif
#if defined(__linux__) && defined(__GLIBC__)
        else if (symbol.name_ == "DllVersion") {
            const auto function = library.GetFunction<int (*)()>(symbol);
            CheckResult(function);
            if (symbol.version_ == "DLL_1" && !symbol.is_default_version_ &&
                function.GetValue()() == 1) {
                foundVersions |= 1u;
            } else if (
                symbol.version_ == "DLL_2" && symbol.is_default_version_ &&
                function.GetValue()() == 2) {
                foundVersions |= 2u;
            }
        }
#endif
    }
    Check(foundAdd && foundData, "Enumeration did not classify the fixture exports");
#ifdef _WIN32
    Check(foundOrdinal && foundForwarder, "Enumeration missed an ordinal or forwarded export");
    Check(!library.GetAddress(XOS::Dll::Export{{}, 65000, {}}), "Resolved an empty ordinal slot");
#endif
#if defined(__linux__) && defined(__GLIBC__)
    Check(foundVersions == 3u, "Enumeration did not preserve both symbol versions");
    const auto latest = library.GetFunction<int (*)()>("DllVersion");
    CheckResult(latest);
    Check(latest.GetValue()() == 2, "Name-only lookup did not select the default symbol version");
#endif

    // Static counters remain valid even if the OS retains the image until process exit.
    static int destroyed       = 0;
    static int unloaded        = 0;
    auto       secondReference = Library::Load(path);
    CheckResult(secondReference);
    const auto observe = library.GetFunction<void (*)(int*, int*)>("DllObserve");
    CheckResult(observe);
    observe.GetValue()(&destroyed, &unloaded);
    Check(
        !library.CreateObject<FixtureObject>("DllCreate", "DllMissing"),
        "Created an object without a destroy export");
    auto objectResult = library.CreateObject<FixtureObject>("DllCreate", "DllDestroy");
    CheckResult(objectResult);
    auto                               object = std::move(objectResult).GetValue();
    const std::weak_ptr<FixtureObject> weak   = object;
    auto functionOwner                        = library.PinFunction<int (*)(int, int)>("DllAdd");
    CheckResult(functionOwner);
    auto                               pinned       = std::move(functionOwner).GetValue();
    auto                               copied       = pinned;
    const std::weak_ptr<int(int, int)> weakFunction = pinned;
    library.Unload();
    library.Unload();
    const auto unloadedExports = library.EnumerateExports();
    const auto unloadedAddress = library.GetAddress("DllValue");
    Check(
        !library.IsLoaded() && !unloadedExports && !unloadedAddress &&
            unloadedExports.GetError().code_ == XOS::Dll::ErrorCode::FAILED &&
            unloadedAddress.GetError().code_ == XOS::Dll::ErrorCode::FAILED,
        "An unloaded library did not report the expected failure");
    auto&      second    = secondReference.GetValue();
    const auto secondAdd = second.GetFunction<int (*)(int, int)>("DllAdd");
    CheckResult(secondAdd);
    Check(secondAdd.GetValue()(20, 22) == 42, "An independent loader reference was invalidated");
    second.Unload();
    Check(unloaded == 0 && object->GetValue() == 73, "Unloading invalidated a live object");
    object.reset();
    Check(destroyed == 1 && weak.expired(), "Plugin object was not destroyed");
    pinned.reset();
    Check(unloaded == 0 && copied.get()(10, 32) == 42, "A copied pin lost its function");
    copied.reset();
    Check(weakFunction.expired(), "A weak function reference kept the image alive");
    Check(unloaded == 1, "The last owning reference did not release the native library");
    Check(exports.GetValue()->size() == symbolCount, "Export metadata was lost after unload");
    auto reopened = Library::Load(path);
    CheckResult(reopened);
    CheckConcurrentUnload(reopened.GetValue());
    return 0;
}
