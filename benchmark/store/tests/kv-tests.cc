/**
 * @file kv-tests.cc
 * @brief Exercises persistent storage, safe directory recovery, and exclusive database access.
 */

#include "../../../components/store/kv.h"
#include "../../../components/store/kv-env.h"
#include "../../../common/functional/scope-exit.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include <leveldb/db.h>

#ifdef XOS_STORE_TEST_DESKTOP_POSIX
#include <cerrno>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>

extern char** environ;
#endif

namespace {

/**
 * @brief Fail a test even when built in release mode.
 * @param condition Requirement to check.
 * @param message Diagnostic to report when the requirement fails.
 * @throws std::runtime_error If the requirement fails.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Test whether opening a database directory is rejected.
 * @param directory Database directory to open.
 * @return True if the open throws a storage error.
 */
bool RejectsOpen(const std::filesystem::path& directory) {
    try {
        XOS::LocalStore store(directory);
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}

/**
 * @brief Seed a database whose existing entry is backed by a table file.
 * @param directory New database directory.
 * @param value Bytes stored in the fixture's single entry.
 */
void SeedCompactedDatabase(
    const std::filesystem::path& directory,
    std::string_view             value = "saved") {
    // Compact before closing so the stored value depends on the manifest's table references.
    leveldb::Options options;
    options.create_if_missing = true;
    leveldb::DB* handle       = nullptr;
    Require(
        leveldb::DB::Open(options, XOS::Detail::StorePathName(directory), &handle).ok(),
        "Seed database open");
    const std::unique_ptr<leveldb::DB> database(handle);
    Require(
        database->Put({}, "key", leveldb::Slice(value.data(), value.size())).ok(),
        "Seed database write");
    database->CompactRange(nullptr, nullptr);
}

/**
 * @brief Find the sole table produced by the fixture's full compaction.
 * @param directory Directory of the compacted fixture.
 * @return The seeded table path.
 */
std::filesystem::path FindFixtureTable(const std::filesystem::path& directory) {
    // Locate the table by file type because LevelDB assigns its numeric base name.
    std::filesystem::path table;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.path().extension() == ".ldb") {
            Require(table.empty(), "Expected exactly one seeded table");
            table = entry.path();
        }
    }
    Require(!table.empty(), "Seeded database did not contain a table");
    return table;
}

/**
 * @brief Read a Snappy-compressed table created by a standard LevelDB writer.
 * @param root Private test directory.
 */
void TestCompressedDatabase(const std::filesystem::path& root) {
    // A repetitive payload ensures the default writer chooses Snappy when it is available.
    const auto        directory = root / "compressed";
    const std::string value(64 * 1024, 'x');
    SeedCompactedDatabase(directory, value);
    Require(
        std::filesystem::file_size(FindFixtureTable(directory)) < value.size() / 2,
        "LevelDB package did not write a Snappy-compressed table");

    const XOS::LocalStore store(directory);
    Require(store.GetItem("key") == value, "Could not read a standard Snappy-compressed table");
}

/**
 * @brief Check that a missing manifest pointer leaves existing LevelDB data intact.
 * @param root Private test directory.
 */
void TestMissingCurrent(const std::filesystem::path& root) {
    const auto directory = root / "missing-current";
    SeedCompactedDatabase(directory);

    // Simulate losing CURRENT without discarding its contents or modifying other files.
    const auto current = directory / "CURRENT";
    const auto backup  = root / "saved-current";
    std::filesystem::rename(current, backup);
    Require(RejectsOpen(directory), "Database with missing CURRENT opened as new");
    Require(!std::filesystem::exists(current), "Failed open recreated CURRENT");

    // Restoring CURRENT must allow retry and preserve the compacted value.
    std::filesystem::rename(backup, current);
    const XOS::LocalStore reopened(directory);
    Require(reopened.GetItem("key") == "saved", "Original data was lost after a failed open");
}

/**
 * @brief Report a missing table as a storage failure and leave an unsuccessful clear uncommitted.
 * @param root Private test directory.
 */
void TestMissingTable(const std::filesystem::path& root) {
    // Identify the on-disk table without opening or caching it in the store under test.
    const auto directory = root / "missing-table";
    SeedCompactedDatabase(directory);
    const auto table = FindFixtureTable(directory);

    // Simulate a table becoming unavailable after the database was opened.
    XOS::LocalStore store(directory);
    store.SetItem("buffered", "kept");
    const auto backup = root / "saved-table";
    std::filesystem::rename(table, backup);

    // A point lookup must distinguish the file failure from an absent key.
    bool readFailed = false;
    try {
        static_cast<void>(store.GetItem("key"));
    } catch (const std::runtime_error&) {
        readFailed = true;
    }
    Require(readFailed, "Point read treated a missing table as an absent key");

    // A scan error must prevent Clear from deleting the entries it could see.
    bool clearFailed = false;
    try {
        store.Clear();
    } catch (const std::runtime_error&) {
        clearFailed = true;
    }
    Require(clearFailed, "Clear succeeded with a missing table");
    std::filesystem::rename(backup, table);
    Require(
        store.GetItem("key") == "saved", "Point read did not recover after restoring the table");
    Require(store.GetItem("buffered") == "kept", "Failed clear deleted a readable entry");
    Require(!store.GetItem("missing"), "Clean lookup miss was reported incorrectly");
}

/**
 * @brief Check that failed first creation can be retried without adopting unrelated files.
 * @param root Private test directory.
 */
void TestDirectoryInitialization(const std::filesystem::path& root) {
    // A directory containing an unrelated file must be left alone.
    const auto occupied = root / "occupied";
    std::filesystem::create_directory(occupied);
    Require(std::ofstream(occupied / "notes.txt").put('x').good(), "Create unrelated file");
    Require(RejectsOpen(occupied), "Opened an occupied directory without CURRENT");
    Require(std::filesystem::file_size(occupied / "notes.txt") == 1, "Changed unrelated file");
    Require(
        !std::filesystem::exists(occupied / "LOG"), "Failed open wrote into occupied directory");

    // These files can exist after interruption before the first manifest pointer is installed.
    const auto interrupted = root / "interrupted-init";
    std::filesystem::create_directory(interrupted);
    Require(std::ofstream(interrupted / "LOCK").good(), "Create lock artifact");
    Require(std::ofstream(interrupted / "MANIFEST-000001").good(), "Create manifest artifact");
    Require(
        std::ofstream(interrupted / "000001.dbtmp").good(), "Create temporary manifest pointer");
    const XOS::LocalStore store(interrupted);
    Require(store.Length() == 0, "Interrupted first creation did not recover");
}

/**
 * @brief Check byte preservation, index ordering, and a consistent view during clear.
 * @param root Private test directory.
 */
void TestStorage(const std::filesystem::path& root) {
    // Use keys that distinguish empty strings, embedded null bytes, and absent entries.
    const auto directory = root / "nested" / std::filesystem::path(u8"\u5B58\u50A8-\U0001F4BE");
    const std::string binaryKey("a\0b", 3);
    const std::string binaryValue("v\0x", 3);
    {
        XOS::LocalStore store(directory);
        store.SetItem("z", "previous");
        store.SetItem("z", "latest");
        store.SetItem(binaryKey, binaryValue);
        store.SetItem({}, {});
        store.RemoveItem("missing");
    }

    {
        XOS::LocalStore store(directory);
        Require(store.GetItem({}) == "", "Empty value did not survive reopen");
        Require(store.GetItem(binaryKey) == binaryValue, "Binary value did not survive reopen");
        Require(store.GetItem("z") == "latest", "Overwrite did not survive reopen");
        Require(!store.GetItem("missing"), "Missing item was present");
        Require(RejectsOpen(directory), "Opened a duplicate instance at a Unicode path");
        Require(store.Length() == 3, "Overwrite changed the number of stored keys");
        Require(
            store.Key(0) == "" && store.Key(1) == binaryKey && store.Key(2) == "z" && !store.Key(3),
            "Key enumeration order or bounds are wrong");
        store.RemoveItem(binaryKey);
    }

    {
        XOS::LocalStore store(directory);
        Require(!store.GetItem(binaryKey), "Deletion did not survive reopen");
        Require(store.Length() == 2, "Deletion did not update the number of stored keys");

        // A reader may see all entries or an empty store while Clear commits its deletion batch.
        std::atomic<bool> started      = false;
        std::atomic<bool> stop         = false;
        std::atomic<bool> partialClear = false;
        std::thread       reader([&] {
            do {
                const auto count = store.Length();
                if (count != 0 && count != 2) {
                    partialClear.store(true);
                }
                started.store(true);
            } while (!stop.load());
        });
        {
            const XOS::Common::ScopeExit joinReader([&]() noexcept {
                stop.store(true);
                reader.join();
            });
            // Join even if the write throws and let the reader observe the initial state first.
            while (!started.load()) {
                std::this_thread::yield();
            }
            store.Clear();
        }
        Require(!partialClear.load(), "Concurrent reader saw partially cleared data");
    }

    const XOS::LocalStore reopened(directory);
    Require(reopened.Length() == 0, "Cleared data reappeared on reopen");
}

#ifdef XOS_STORE_TEST_DESKTOP_POSIX
/**
 * @brief Require an operation to reject an unrepresentable entry size.
 * @param operation Store operation with an oversized input.
 * @param message Diagnostic to report if the operation accepts the input.
 * @throws std::runtime_error If the operation returns successfully.
 */
void RequireLengthError(const auto& operation, const char* message) {
    try {
        operation();
    } catch (const std::length_error&) {
        return;
    }
    Require(false, message);
}

/**
 * @brief Check that oversized keys and values fail before the store copies or commits them.
 * @param root Private test directory.
 */
void TestOversizedEntry(const std::filesystem::path& root) {
    // A process with 32-bit addresses cannot supply an input past LevelDB's 32-bit format limit.
    if constexpr (std::numeric_limits<std::size_t>::digits <= 32) {
        return;
    }

    // A read-only anonymous mapping reserves the range without allocating a 4 GiB string.
    constexpr auto kOversizedLength = static_cast<std::size_t>(std::uint64_t{1} << 32);
    void* const region = mmap(nullptr, kOversizedLength, PROT_READ, MAP_PRIVATE | MAP_ANON, -1, 0);
    Require(region != MAP_FAILED, "Reserve input range beyond LevelDB's encoding limit");
    const XOS::Common::ScopeExit unmap([region]() noexcept { munmap(region, kOversizedLength); });
    const std::string_view       oversized(static_cast<const char*>(region), kOversizedLength);

    // Validate all key-based operations and check the total of two individually smaller inputs.
    const auto        directory = root / "oversized-entry";
    const std::string logSpanningValue(64 * 1024, 'x');
    const auto        halfLength = oversized.size() / 2;
    {
        XOS::LocalStore store(directory);
        store.SetItem("key", logSpanningValue);
        RequireLengthError(
            [&] { static_cast<void>(store.GetItem(oversized)); },
            "Accepted an oversized lookup key");
        RequireLengthError(
            [&] { store.RemoveItem(oversized); }, "Accepted an oversized delete key");
        RequireLengthError(
            [&] { store.SetItem(oversized, {}); }, "Accepted an oversized write key");
        RequireLengthError([&] { store.SetItem("key", oversized); }, "Accepted an oversized value");
        RequireLengthError(
            [&] { store.SetItem(oversized.substr(0, halfLength), oversized.substr(halfLength)); },
            "Accepted an oversized combined payload");
        store.SetItem("after-failure", "saved");
    }

    // A rejected write must leave the log recoverable and the original value intact.
    const XOS::LocalStore reopened(directory);
    Require(
        reopened.GetItem("key") == logSpanningValue, "Oversized write changed the previous value");
    Require(
        reopened.GetItem("after-failure") == "saved", "Write after validation failure was lost");
}

/**
 * @brief Run a database probe in a separate process with its own LevelDB lock table.
 * @param executable Absolute path to this test binary.
 * @param mode Child operation selected by the test.
 * @param directory Database directory to pass to the child.
 * @return The child's exit code.
 * @throws std::runtime_error If the child cannot be started or reaped normally.
 */
int RunChild(std::string executable, std::string mode, const std::filesystem::path& directory) {
    // Spawn a fresh executable so the check uses OS locks rather than inherited process state.
    auto  directoryName = directory.string();
    char* arguments[]{executable.data(), mode.data(), directoryName.data(), nullptr};
    pid_t child = 0;
    Require(
        posix_spawn(&child, executable.c_str(), nullptr, nullptr, arguments, environ) == 0,
        "Could not spawn local store test child");

    // Retry waitpid if a signal interrupted the wait.
    int   status = 0;
    pid_t waited = 0;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited == -1 && errno == EINTR);
    Require(waited == child && WIFEXITED(status), "Local store test child exited abnormally");
    return WEXITSTATUS(status);
}

/**
 * @brief Verify that a rejected duplicate leaves the OS lock held until the original closes.
 * @param executable Absolute path to this test binary.
 * @param root Private test directory.
 */
void TestExclusiveOpen(const std::string& executable, const std::filesystem::path& root) {
    // Probe the lock on both sides of the rejected duplicate open through a directory alias.
    const auto directory = root / "exclusive";
    const auto alias     = root / "alias";
    const auto caseAlias = root / "EXCLUSIVE";
    {
        XOS::LocalStore original(directory);
        std::filesystem::create_directory_symlink(directory, alias);
        Require(
            RunChild(executable, "--probe-open", directory) == EXIT_FAILURE,
            "Another process opened a held store");
        Require(RejectsOpen(alias), "Opened a duplicate through a directory alias");
        if (std::filesystem::exists(caseAlias)) {
            Require(RejectsOpen(caseAlias), "Opened a duplicate through a case-insensitive alias");
        }
        Require(
            RunChild(executable, "--probe-open", directory) == EXIT_FAILURE,
            "Duplicate open released the original process lock");
        original.SetItem("key", "value");
    }

    Require(
        RunChild(executable, "--probe-open", directory) == EXIT_SUCCESS,
        "Database lock remained held after close");
}

/**
 * @brief Confirm a completed write survives process termination without database destruction.
 * @param executable Absolute path to this test binary.
 * @param root Private test directory.
 */
void TestAbruptExit(const std::string& executable, const std::filesystem::path& root) {
    const auto directory = root / "abrupt-exit";
    Require(
        RunChild(executable, "--write-and-exit", directory) == EXIT_SUCCESS,
        "Child could not persist a value");
    const XOS::LocalStore reopened(directory);
    Require(reopened.GetItem("saved") == "yes", "Write was lost after abrupt process exit");
}
#endif

}  // namespace

/**
 * @brief Run the regression suite or a requested child operation.
 * @param argc Argument count including the executable path.
 * @param argv Optional child operation and its database path.
 * @return EXIT_SUCCESS when the suite or child operation succeeds, otherwise EXIT_FAILURE.
 */
int main(int argc, char** argv) {
    try {
        Require(
            XOS::Store::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED,
            "Native LevelDB capability missing");

        // Child operations work with a directory owned and cleaned up by the parent suite.
        if (argc == 3 && std::string_view(argv[1]) == "--probe-open") {
            return RejectsOpen(argv[2]) ? EXIT_FAILURE : EXIT_SUCCESS;
        }
        if (argc == 3 && std::string_view(argv[1]) == "--write-and-exit") {
            XOS::LocalStore store(argv[2]);
            store.SetItem("saved", "yes");
            std::_Exit(EXIT_SUCCESS);
        }
        Require(argc == 1, "Unexpected local store test arguments");

        // Reserve a private directory and clean it up after all database handles have closed.
        const auto root = std::filesystem::temp_directory_path() /
                          ("nxr-local-store-" + std::to_string(std::random_device{}()));
        Require(std::filesystem::create_directory(root), "Reserve local store test directory");
        const XOS::Common::ScopeExit cleanup([&root]() noexcept {
            std::error_code ignored;
            std::filesystem::remove_all(root, ignored);
        });

        TestMissingCurrent(root);
        TestCompressedDatabase(root);
        TestMissingTable(root);
        TestDirectoryInitialization(root);
        TestStorage(root);
#ifdef XOS_STORE_TEST_DESKTOP_POSIX
        const auto executable = std::filesystem::absolute(argv[0]).string();
        TestOversizedEntry(root);
        TestExclusiveOpen(executable, root);
        TestAbruptExit(executable, root);
#endif
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
