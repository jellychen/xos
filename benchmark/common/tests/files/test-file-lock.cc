/**
 * @file test-file-lock.cc
 * @brief Verifies native whole-file locking with independent processes and handles.
 */

#include "../../../../common/files/file.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/functional/scope-exit.h"
#include "../../../../common/process/process.h"
#include "../run-tests.h"

#include <array>
#include <chrono>
#include <cstdlib>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Exit code distinguishing contention from acquisition in the child.
 */
constexpr int kContended = 37;

/**
 * @brief Acquire or observe contention using a fresh handle in a separate process.
 * @param executable Native path to this test binary.
 * @param path File under test.
 * @param mode Child lock selection.
 * @return Exit code or a failure from launching or waiting for the child.
 */
Result<std::uint32_t, std::error_code> RunChild(
    const std::filesystem::path& executable,
    const std::filesystem::path& path,
    std::string_view             mode) {
    using ExitCode = Result<std::uint32_t, std::error_code>;
    const auto text = path.u8string();
    const std::array<std::string_view, 3> arguments{
        "--file-lock-test-child", mode,
        std::string_view(reinterpret_cast<const char*>(text.data()), text.size())};
    auto child = Process::Launch(executable, arguments);
    if (!child) {
        return ExitCode::Failure(child.GetError());
    }
    const auto exited = child.GetValue().WaitUntil(Deadline::After(5s));
    CHECK(exited && exited.GetValue().kind_ == Process::ExitKind::EXITED);
    return ExitCode::Success(exited.GetValue().code_);
}

}  // namespace

/**
 * @brief Attempt a lock and leave its removal to the operating system when exiting.
 * @param mode Shared or exclusive lock selection.
 * @param path Filename supplied by the test launcher.
 * @return Exit code indicating contention if the lock is held by another process.
 */
int RunFileLockChild(std::string_view mode, const char* path) {
    CHECK(mode == "shared" || mode == "exclusive");
#ifdef _WIN32
    static_cast<void>(path);
    int count = 0;
    auto* argv = CommandLineToArgvW(GetCommandLineW(), &count);
    CHECK(argv && count == 4);
    const ScopeExit release([argv]() noexcept { LocalFree(argv); });
    const std::filesystem::path nativePath(argv[3]);
#else
    const std::filesystem::path nativePath(path);
#endif
    const bool shared = mode == "shared";
    const auto file = File::Open(nativePath, {shared ? FileAccess::READ : FileAccess::READ_WRITE});
    CHECK(file);
    const auto lock = file.GetValue().Lock(shared ? File::LockMode::SHARED
                                                  : File::LockMode::EXCLUSIVE);
    if (lock == std::errc::resource_unavailable_try_again) {
        return kContended;
    }
    CHECK(!lock);
    std::_Exit(0);
}

/**
 * @brief Check contention, shared access, and the platform's lock release rules.
 * @param argvZero Program name supplied by the host.
 */
void TestFileLock(const char* argvZero) {
    using Mode = File::LockMode;
    File closed;
    CHECK(closed.Lock(Mode::SHARED) == std::errc::bad_file_descriptor);
    CHECK(closed.Unlock() == std::errc::bad_file_descriptor);

    const auto scratch = TemporaryDirectory::Create();
    CHECK(scratch);
    const auto path = scratch.GetValue().Path() / std::filesystem::path(u8"共享 lock");
    auto opened = File::Open(path, {FileAccess::READ_WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(opened);
    auto file = std::move(opened).GetValue();
    CHECK(file.Lock(static_cast<Mode>(-1)) == std::errc::invalid_argument);
    CHECK(file.Seek(File::Origin::BEGIN, 13).GetValue() == 13);
    const auto shared = file.Lock(Mode::SHARED);
    if (shared == std::errc::operation_not_supported) {
        CHECK(file.Lock(Mode::EXCLUSIVE) == shared && file.Unlock() == shared);
        return;
    }
    CHECK(!shared);
    CHECK(file.Seek(File::Origin::CURRENT, 0).GetValue() == 13);

    const auto executable = ExecutablePath(argvZero);
    const auto sharedChild = RunChild(executable, path, "shared");
    if (!sharedChild && sharedChild.GetError() == std::errc::operation_not_supported) {
        CHECK(!file.Unlock() && !file.Lock(Mode::EXCLUSIVE) && !file.Unlock());
        return;
    }
    CHECK(sharedChild && sharedChild.GetValue() == 0);
    CHECK(RunChild(executable, path, "exclusive").GetValue() == kContended);
    CHECK(!file.Unlock());

    CHECK(RunChild(executable, path, "exclusive").GetValue() == 0);
    CHECK(!file.Lock(Mode::EXCLUSIVE));
    CHECK(RunChild(executable, path, "shared").GetValue() == kContended);
    CHECK(RunChild(executable, path, "exclusive").GetValue() == kContended);

    const auto renamed = path.parent_path() / "renamed";
    std::filesystem::rename(path, renamed);
    CHECK(RunChild(executable, renamed, "shared").GetValue() == kContended);

    {
        const auto other = File::Open(renamed);
        CHECK(other);
    }
#ifdef _WIN32
    CHECK(RunChild(executable, renamed, "exclusive").GetValue() == kContended);
#else
    CHECK(RunChild(executable, renamed, "exclusive").GetValue() == 0);
    CHECK(!file.Lock(Mode::EXCLUSIVE));
#endif
    CHECK(!file.Close());
    CHECK(RunChild(executable, renamed, "exclusive").GetValue() == 0);
}

}  // namespace XOS::Common::Tests
