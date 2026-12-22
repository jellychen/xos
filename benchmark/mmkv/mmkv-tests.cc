/**
 * @file mmkv-tests.cc
 * @brief Exercises typed settings across process restarts and concurrent callers.
 */

#include <components/mmkv/mmkv.h>
#include <components/mmkv/directory.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {

namespace KV = XOS::MMKV;
namespace Fs = std::filesystem;

/**
 * @brief Report a failed expectation even in optimized builds.
 * @param passed Result of the check.
 * @param message Failure description.
 * @throws std::runtime_error If the check failed.
 */
void Check(bool passed, const char* message) {
    if (!passed) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Require a specific failure while leaving unexpected exceptions visible.
 * @param operation Callable borrowed for this check.
 * @throws std::runtime_error If the operation did not fail.
 */
template <typename Error, typename Operation>
void Reject(const Operation& operation) {
    try {
        operation();
    } catch (const Error&) {
        return;
    }
    throw std::runtime_error("Expected the operation to fail");
}

/**
 * @brief Confirm that failed opens do not poison a later attempt.
 * @param root Temporary profile owned by the test runner.
 * @param directory Desired application store.
 * @throws std::exception If path validation, recovery or duplicate initialization fails.
 */
void CheckInitialization(const Fs::path& root, const Fs::path& directory) {
    /*
     * Key validation must happen before resolving an automatic directory.
     */
    Reject<std::invalid_argument>([] { KV::Set("", true); });
    Reject<std::invalid_argument>([] { KV::Set("null", nullptr); });
    Reject<std::invalid_argument>([] { (void)KV::Get("null", nullptr); });
    Reject<std::invalid_argument>([] { (void)KV::Get(""); });
    Reject<std::invalid_argument>([] { KV::Remove(""); });
    Reject<std::invalid_argument>([] { KV::Initialize({}); });
    Reject<std::invalid_argument>([] { KV::Initialize("relative"); });
    Reject<std::invalid_argument>([&] {
        auto invalid = root.native();
        invalid.push_back(0);
        KV::Initialize(invalid);
    });

    /*
     * A regular file cannot act as the parent. A directory cannot act as a data file.
     */
    const auto collision = root / "file";
    std::ofstream(collision) << "unchanged";
    Reject<Fs::filesystem_error>([&] { KV::Initialize(collision / "store"); });
    Fs::create_directories(root / "occupied/settings");
    Reject<std::runtime_error>([&] { KV::Initialize(root / "occupied"); });
    Check(Fs::file_size(collision) == 9, "Unexpected modification of an existing file");
    Fs::create_directories(root / "incomplete");
    const auto orphan = root / "incomplete/settings";
    std::ofstream(orphan) << "keep";
    Reject<std::runtime_error>([&] { KV::Initialize(orphan.parent_path()); });
    Check(Fs::file_size(orphan) == 4, "An incomplete store was overwritten");

    /*
     * Only the selected directory may be created and reused.
     */
    const auto opened = KV::Initialize(directory);
    Check(opened == Fs::canonical(directory), "Unexpected explicit directory");
    Check(KV::Initialize(directory / ".") == opened, "Equivalent path was rejected");
    Check(KV::Initialize() == opened, "Automatic initialization switched directories");
    Reject<std::logic_error>([&] { KV::Initialize(root / "other"); });
    Check(!Fs::exists(root / "other"), "A conflicting open created a directory");
}

/**
 * @brief Write or verify one scalar and its corresponding vector representation.
 * @param write True when populating the store, false when verifying after a restart.
 * @param name Unique scalar key.
 * @param value Expected value.
 * @throws std::exception If a write or round trip fails.
 */
template <typename T>
void CheckValue(bool write, const std::string& name, const T& value) {
    /*
     * Include a zero element and a duplicate so a set cannot pass as a vector.
     */
    const auto           vectorKey = name + "-array";
    const std::vector<T> values{value, T{}, value};
    if (write) {
        KV::Set(name, value);
        KV::Set(vectorKey, values);
        KV::Set(name + "-empty", std::vector<T>{});
    }
    Check(KV::Get<T>(name) == value, name.c_str());
    Check(KV::Get<std::vector<T>>(vectorKey) == values, vectorKey.c_str());
    Check(KV::Get<std::vector<T>>(name + "-empty") == std::vector<T>{}, "Empty vector lost");
    Check(!KV::Get<T>(vectorKey) && !KV::Get<std::vector<T>>(name), "Scalar/vector confusion");
}

/**
 * @brief Verify every supported value family with nontrivial boundary values.
 * @param write True on the first run, false after reopening the files.
 * @throws std::exception If any typed operation fails.
 */
void CheckTypes(bool write) {
    CheckValue(write, "bool", true);
    CheckValue(write, "signed8", std::int8_t{-128});
    CheckValue(write, "unsigned8", std::uint8_t{255});
    CheckValue(write, "signed16", std::int16_t{-32768});
    CheckValue(write, "unsigned16", std::uint16_t{65535});
    CheckValue(write, "signed32", std::numeric_limits<std::int32_t>::min());
    CheckValue(write, "unsigned32", std::numeric_limits<std::uint32_t>::max());
    CheckValue(write, "signed64", std::numeric_limits<std::int64_t>::min());
    CheckValue(write, "unsigned64", std::numeric_limits<std::uint64_t>::max());
    CheckValue(write, "float", -0.125f);
    CheckValue(write, "double", std::numeric_limits<double>::max());
    CheckValue(write, "text", std::string("A\0B", 3));
    CheckValue(write, "byte", std::byte{0xfe});

    /*
     * The literals exercise overload selection, spans exercise borrowed input.
     */
    if (write) {
        KV::Set("literal", "dark");
        KV::Set("empty", "");
        KV::Set("false", false);
        KV::Set("zero", 0);
        KV::Set("replace", 123);
        KV::Set("replace", std::string_view("updated"));
        KV::Set("negative-zero", -0.0);
        KV::Set("nan", std::numeric_limits<float>::quiet_NaN());
        KV::Set("large", std::string(128 * 1024, 'x'));
        std::array<std::uint8_t, 3> buffer{0, 1, 255};
        KV::Set("buffer", std::span(buffer));
        buffer.fill(7);
    }
    Check(KV::Get("literal", "light") == "dark", "String literal selected bool");
    Check(KV::Get("empty", "fallback").empty(), "Empty string treated as missing");
    Check(!KV::Get("false", true) && KV::Get("zero", 9) == 0, "False or zero lost");
    Check(!KV::Get<int>("replace") && KV::Get("replace") == "updated", "Type replacement failed");
    Check(!KV::Get<double>("float") && !KV::Get<std::uint32_t>("signed32"), "Type mismatch");
    Check(!KV::Get("missing") && KV::Get("missing", 42) == 42, "Missing key mishandled");
    Check(std::signbit(KV::Get("negative-zero", 1.0)), "Signed zero lost");
    Check(std::isnan(KV::Get("nan", 0.0f)), "NaN lost");
    Check(KV::Get("large") == std::string(128 * 1024, 'x'), "Growth changed a value");
    Check(
        KV::Get<std::vector<std::uint8_t>>("buffer") == std::vector<std::uint8_t>{0, 1, 255},
        "Byte span was not copied");
    Check(XOS::Settings::Get("literal", "system") == "dark", "Settings alias used another store");
}

/**
 * @brief Check format boundaries with malformed records and lengths.
 * @throws std::exception If an invalid record is accepted.
 */
void CheckRecords() {
    /*
     * A valid header with a truncated value is an error even with a fallback.
     */
    KV::Detail::Write("bad", "X1");
    Reject<std::runtime_error>([] { (void)KV::Get("bad"); });
    KV::Detail::Write("bad", "X1sb2");
    Reject<std::runtime_error>([] { (void)KV::Get("bad", false); });
    KV::Detail::Write("bad", "X1vs\xFF\xFF\xFF\xFF");
    Reject<std::runtime_error>([] { (void)KV::Get<std::vector<std::string>>("bad"); });
    KV::Detail::Write("bad", "X1sd123");
    Reject<std::runtime_error>([] { (void)KV::Get<double>("bad"); });
    Check(KV::Remove("bad"), "Malformed value could not be removed");

    /*
     * Preserve the wire representation across builds and integer typedefs.
     */
    KV::Set("fixture", std::uint32_t{0x01020304});
    Check(KV::Detail::Read("fixture") == "X1s\x24\x04\x03\x02\x01", "Unexpected byte order");
}

/**
 * @brief Race first initialization and repeated independent key updates.
 * @param directory Empty absolute path shared by the workers.
 * @throws std::exception If a worker reads an incorrect value or cannot initialize.
 */
void CheckConcurrent(const Fs::path& directory) {
    /*
     * Worker exceptions are reported on the main thread after every join.
     */
    std::atomic<bool>        passed = true;
    std::vector<std::thread> workers;
    for (int index = 0; index < 8; ++index) {
        workers.emplace_back([&, index] {
            try {
                KV::Initialize(directory);
                const auto key = std::to_string(index);
                for (int value = 0; value < 100; ++value) {
                    KV::Set(key, value);
                    if (KV::Get<int>(key) != value) {
                        passed = false;
                    }
                }
            } catch (...) {
                passed = false;
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    Check(passed, "Concurrent update failed");
}

#if defined(_WIN32)
// Both processes open a fresh directory and keep their mappings during the exchange.
void CheckPeer(bool writer) {
    using namespace std::chrono_literals;
    const auto wait = [](const auto& ready) {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!ready()) {
            Check(std::chrono::steady_clock::now() < deadline, "Cross-process update timed out");
            std::this_thread::sleep_for(5ms);
        }
    };
    const std::string payload(512 * 1024, 'p');
    if (writer) {
        wait([] { return KV::Get("peer-ready", false); });
        KV::Set("peer-data", payload);
        wait([] { return KV::Get("peer-read", false); });
        Check(KV::Remove("peer-data"), "Cross-process removal failed");
    } else {
        KV::Set("peer-ready", true);
        wait([&] { return KV::Get("peer-data") == payload; });
        KV::Set("peer-read", true);
        wait([] { return !KV::Get("peer-data"); });
    }
}
#endif

/**
 * @brief Check the automatic path before allowing a write to the isolated test profile.
 * @param root Temporary home supplied by the test runner.
 * @throws std::exception If automatic storage is unavailable or escapes the test home.
 */
void CheckAutomatic(const Fs::path& root) {
    /*
     * Windows known folders cannot be redirected by changing HOME in a child process.
     */
    const auto directory = KV::Detail::DefaultDirectory();
    Check(directory.is_absolute() && directory.filename() == "mmkv", "Invalid default directory");
#ifndef _WIN32
    const auto relative = Fs::relative(directory, root);
    Check(!relative.empty() && *relative.begin() != "..", "Default path outside temporary profile");
    Check(!Fs::exists(directory), "Query created an application directory");
    KV::Set("automatic", "created");
    Check(KV::Initialize() == Fs::canonical(directory), "Unexpected automatic directory");
    Check(KV::Get("automatic") == "created", "Lazy initialization failed");
#endif
}

}  // namespace

/**
 * @brief Execute one isolated process phase.
 * @param argc Argument count including the executable.
 * @param argv Phase name and temporary root supplied by the runner.
 * @return Zero on success or one with a diagnostic on failure.
 */
#if defined(_MSC_VER)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    try {
        Check(argc == 3, "Expected phase and temporary profile");
        Check(KV::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED, "Missing backend");

        /*
         * Exercise non-ASCII paths without depending on the compiler's source code page.
         */
        const Fs::path         root(argv[2]);
        const auto             directory = root / u8"\u8bbe\u7f6e" / "mmkv";
        const auto phase = Fs::path(argv[1]).string();
        if (phase == "write") {
            CheckInitialization(root, directory);
            CheckTypes(true);
            CheckRecords();
        } else if (phase == "read") {
            KV::Initialize(directory);
            CheckTypes(false);
            Check(KV::Remove("literal") && !KV::Remove("literal"), "Delete failed");
        } else if (phase == "removed") {
            KV::Initialize(directory);
            Check(!KV::Get("literal") && KV::Get<bool>("bool") == true, "Deletion did not persist");
        } else if (phase == "concurrent") {
            CheckConcurrent(root / "threads");
        } else if (phase == "automatic") {
            CheckAutomatic(root);
#if defined(_WIN32)
        } else if (phase == "writer" || phase == "reader") {
            KV::Initialize(directory / "shared profile");
            CheckPeer(phase == "writer");
#endif
        } else {
            throw std::runtime_error("Unknown test phase");
        }
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
