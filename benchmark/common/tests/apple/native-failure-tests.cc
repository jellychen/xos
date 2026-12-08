/**
 * @file native-failure-tests.cc
 * @brief Exercises Common recovery paths that cannot rely on the host failing naturally.
 */

#include "native-failure-shim.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/enumerator.h"
#include "../../../../common/files/file.h"
#include "../../../../common/files/filecmp/compare.h"
#include "../../../../common/files/mapped-file.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"
#include "../../../../common/functional/scope-exit.h"
#include "../../../../common/memory/shared-memory-region.h"
#include "../../../../common/memory/virtual-memory.h"
#include "../../../../common/process/subprocess.h"
#include "../../../../common/random/random.h"
#include "../../../../common/thread/backend/apple/run-loop.h"
#include "../../../../common/thread/backend/posix/io-poller.h"
#include "../../../../common/thread/backend/posix/io-run-loop.h"
#include "../../../../common/uuid/uuid.h"

#include <array>
#include <cerrno>
#include <chrono>
#include <iterator>
#include <new>
#include <utility>

#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Assert that rollback closed the descriptor recorded by the failed call.
 */
void CheckDescriptorReleased() {
    CHECK(NativeFailureConsumed());
    const int descriptor = FailedNativeDescriptor();
    CHECK(descriptor >= 0);
    CHECK(::fcntl(descriptor, F_GETFD) == -1 && errno == EBADF);
}

/**
 * @brief Verify metadata retries and error reporting without losing the open file or cursor.
 * @param path Existing writable test file.
 */
void CheckFileFailures(const std::filesystem::path& path) {
    ArmNativeFailure(NativeCall::FSTAT, EIO, 0);
    const auto failedOpen = File::Open(path);
    CHECK(!failedOpen && failedOpen.GetError() == std::errc::io_error);
    CheckDescriptorReleased();

    ArmNativeFailure(NativeCall::FSTAT, EINTR, 0);
    auto opened = File::Open(path, {.access_ = FileAccess::READ_WRITE});
    CHECK(opened && NativeFailureConsumed());
    auto& file = opened.GetValue();

    ArmNativeFailure(NativeCall::FSTAT, EIO, 0);
    const auto length = file.GetLength();
    CHECK(!length && length.GetError() == std::errc::io_error && NativeFailureConsumed());
    ArmNativeFailure(NativeCall::FSTAT, EIO, 0);
    const auto info = file.GetInfo();
    CHECK(!info && info.GetError() == std::errc::io_error && NativeFailureConsumed());

    ArmNativeFailure(NativeCall::FUTIMENS, ENOSYS, 0);
    CHECK(file.SetTimes(FileTime{}, FileTime{}) == std::errc::operation_not_supported);
    CHECK(NativeFailureConsumed());

    constexpr std::array<std::uint8_t, 2> kBytes{0x19, 0xa5};
    ArmNativeFailure(NativeCall::PWRITE, ENOSPC, 0);
    const auto written = file.Write(kBytes);
    CHECK(!written && written.GetError() == std::errc::no_space_on_device);
    CHECK(NativeFailureConsumed() && file.Seek(File::Origin::CURRENT, 0).GetValue() == 0);
    ArmNativeFailure(NativeCall::PWRITE, EINTR, 0);
    CHECK(file.Write(kBytes).GetValue() == kBytes.size() && NativeFailureConsumed());

    ArmNativeFailure(NativeCall::MMAP, ENOMEM, 0);
    const auto mapping = MappedFile::Map(std::move(opened).GetValue(), kBytes.size());
    CHECK(!mapping && mapping.GetError() == std::errc::not_enough_memory);
    CheckDescriptorReleased();
}

/**
 * @brief Verify both enumeration policies and cleanup on failed stream adoption.
 * @param root Existing directory containing an ordinary file.
 */
void CheckDirectoryFailures(const std::filesystem::path& root) {
    ArmNativeFailure(NativeCall::FDOPENDIR, EMFILE, 0);
    const auto rejected = FileEnumerator::Open(root);
    CHECK(!rejected && rejected.GetError() == std::errc::too_many_files_open);
    CheckDescriptorReleased();

    auto stopped = FileEnumerator::Open(root);
    CHECK(stopped);
    ArmNativeFailure(NativeCall::READDIR, EINTR, 0);
    const auto retried = stopped.GetValue().Next();
    CHECK(retried && retried.GetValue() && NativeFailureConsumed());
    ArmNativeFailure(NativeCall::READDIR, EIO, 0);
    const auto failure = stopped.GetValue().Next();
    CHECK(!failure && failure.GetError() == std::errc::io_error && NativeFailureConsumed());
    const auto terminal = stopped.GetValue().Next();
    CHECK(!terminal && terminal.GetError() == failure.GetError());

    FileEnumerationOptions options;
    options.error_policy_ = FileEnumerationOptions::ErrorPolicy::SKIP;
    auto skipped          = FileEnumerator::Open(root, options);
    CHECK(skipped);
    ArmNativeFailure(NativeCall::READDIR, EIO, 0);
    const auto end = skipped.GetValue().Next();
    CHECK(end && !end.GetValue() && NativeFailureConsumed());
}

/**
 * @brief Verify failed synchronization leaves the old contents and no staging entries.
 * @param root Private directory used for the atomic update.
 */
void CheckDurabilityFailures(const std::filesystem::path& root) {
    const auto                            path = root / "destination";
    constexpr std::array<std::uint8_t, 1> kBefore{0x5a};
    constexpr std::array<std::uint8_t, 1> kAfter{0xa5};
    CHECK(WriteFileAtomically(path, kBefore));
    for (const auto operation : {NativeCall::FCHMOD, NativeCall::FSYNC}) {
        ArmNativeFailure(operation, EIO, 0);
        const auto written = WriteFileAtomically(path, kAfter);
        CHECK(!written && written.GetError() == std::errc::io_error && NativeFailureConsumed());
        const auto contents = ReadFile(path, kBefore.size());
        CHECK(contents && contents.GetValue().size() == 1 && contents.GetValue()[0] == kBefore[0]);
        CHECK(std::distance(std::filesystem::directory_iterator(root), {}) == 1);
    }
    CHECK(WriteFileAtomically(path, kAfter));
}

/**
 * @brief Propagate failures from either file before, during, or after a deep comparison.
 * @param root Private directory containing the first comparison file.
 */
void CheckComparisonFailures(const std::filesystem::path& root) {
    const auto left  = root / "destination";
    const auto right = root / "comparison";
    const auto bytes = ReadFile(left, 2);
    CHECK(bytes && WriteFileAtomically(right, bytes.GetValue()));

    for (const unsigned side : {0u, 1u}) {
        ArmNativeFailure(NativeCall::PREAD, EIO, side);
        const auto result = FileCmp::Cmp(left, right, false);
        CHECK(!result && result.GetError() == std::errc::io_error && NativeFailureConsumed());
        CheckDescriptorReleased();
    }
    // Check failures on both opens and on the snapshots taken before and after reading.
    for (unsigned before = 0; before < 6; ++before) {
        ArmNativeFailure(NativeCall::FSTAT, EIO, before);
        const auto result = FileCmp::Cmp(left, right, false);
        CHECK(!result && result.GetError() == std::errc::io_error && NativeFailureConsumed());
        CheckDescriptorReleased();
    }
    CHECK(FileCmp::Cmp(left, right, false).GetValue());
}

/**
 * @brief Verify failed mappings and protection changes leave existing capabilities intact.
 */
void CheckMemoryFailures() {
    ArmNativeFailure(NativeCall::MMAP, ENOMEM, 0);
    const auto missing = VirtualMemory::Allocate(64);
    CHECK(
        !missing && missing.GetError() == std::errc::not_enough_memory && NativeFailureConsumed());
    auto pages = VirtualMemory::Allocate(64);
    CHECK(pages);
    ArmNativeFailure(NativeCall::MPROTECT, EACCES, 0);
    CHECK(pages.GetValue().SetWritable(false) == std::errc::permission_denied);
    CHECK(NativeFailureConsumed() && pages.GetValue().WritableBytes());
    CHECK(!pages.GetValue().SetWritable(false) && !pages.GetValue().WritableBytes());

    auto region = SharedMemoryRegion::Create(64);
    CHECK(region);
    ArmNativeFailure(NativeCall::MMAP, ENOMEM, 0);
    const auto unmapped = region.GetValue().MapReadOnly();
    CHECK(
        !unmapped && unmapped.GetError() == std::errc::not_enough_memory &&
        NativeFailureConsumed());
    const auto recovered = region.GetValue().MapReadOnly();
    CHECK(recovered && recovered.GetValue().Bytes().size() == 64);
}

/**
 * @brief Verify failed native registration releases a watch slot and preserves the caller's
 * callback.
 */
void CheckPollerFailures() {
    PosixIoRunLoop     loop(4, 1);
    std::array<int, 2> sockets{};
    CHECK(::socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) == 0);
    const ScopeExit               closeSockets([&]() noexcept {
        ::close(sockets[0]);
        ::close(sockets[1]);
    });
    PosixIoRunLoop::WatchCallback callback = [](int, auto) { CHECK(false); };

    // Leave the read filter installed before failing the write filter.
    ArmNativeFailure(NativeCall::KEVENT64, ENOMEM, 1);
    const auto rejected =
        loop.Watch(sockets[0], PosixIoRunLoop::Interest::READ_WRITE, std::move(callback));
    CHECK(!rejected && rejected.GetError() == std::errc::not_enough_memory && callback);
    CheckDescriptorReleased();
    const auto restored =
        loop.Watch(sockets[0], PosixIoRunLoop::Interest::READ_WRITE, std::move(callback));
    CHECK(restored && loop.Unwatch(restored.GetValue()));

    Detail::IoPoller poller;
    ArmNativeFailure(NativeCall::KEVENT64, EIO, 0);
    try {
        static_cast<void>(poller.Wait(0));
        CHECK(false);
    } catch (const std::system_error& error) {
        CHECK(error.code() == std::errc::io_error && NativeFailureConsumed());
    }
    CHECK(poller.Wait(0).empty());
}

/**
 * @brief Verify host-loop construction recovers after a native allocation failure.
 */
void CheckAppleLoopFailure() {
    ArmNativeFailure(NativeCall::CF_SOURCE_CREATE, ENOMEM, 0);
    try {
        AppleRunLoop loop(4);
        CHECK(false);
    } catch (const std::bad_alloc&) {
        CHECK(NativeFailureConsumed());
    }
    AppleRunLoop recovered(4);
    CHECK(recovered.GetTaskRunner().RunsTasksInCurrentSequence());
}

/**
 * @brief Verify an I/O wait failure propagates through Subprocess::Run and the child is reaped.
 */
void CheckProcessFailure() {
    constexpr std::array<std::string_view, 1> kArguments{"10"};
    ArmNativeFailure(NativeCall::POLL, EIO, 0);
    const auto failed = Subprocess::Run(
        "/bin/sleep", kArguments, {.timeout_ = std::chrono::seconds(3), .capture_output_ = true});
    CHECK(!failed && failed.GetError().code_ == std::errc::io_error && NativeFailureConsumed());
    CHECK(failed.GetError().status_);
    CHECK(failed.GetError().status_->kind_ == Process::ExitKind::SIGNALED);
}

/**
 * @brief Ensure UUID and system-random APIs propagate failure from the entropy provider.
 */
void CheckEntropyFailures() {
    using UuidResult = Result<UUID, std::error_code>;
    const std::array<UuidResult (*)(), 3> generators{
        [] { return Uuid1(0x020000000001); }, [] { return Uuid4(); }, [] { return Uuid7(); }};
    for (const auto generate : generators) {
        ArmNativeFailure(NativeCall::SECURE_RANDOM, EIO, 0);
        const auto uuid = generate();
        CHECK(!uuid && uuid.GetError() == std::errc::io_error && NativeFailureConsumed());
    }

    const Random::SystemRandom system;
    ArmNativeFailure(NativeCall::SECURE_RANDOM, EIO, 0);
    CHECK(system.GetRandBits(32).GetError() == std::errc::io_error && NativeFailureConsumed());
    ArmNativeFailure(NativeCall::SECURE_RANDOM, EIO, 0);
    CHECK(system.RandInt(-8, 10).GetError() == std::errc::io_error && NativeFailureConsumed());
    ArmNativeFailure(NativeCall::SECURE_RANDOM, EIO, 0);
    CHECK(system.RandRange(1, 20).GetError() == std::errc::io_error && NativeFailureConsumed());
}

}  // namespace

/**
 * @brief Validate Common's native error paths with the fault shim linked only into this fixture.
 */
void TestMacNativeFailures() {
    const auto scratch = TemporaryDirectory::Create();
    CHECK(scratch);
    const auto& root = scratch.GetValue().Path();
    CheckDurabilityFailures(root);
    CheckComparisonFailures(root);
    CheckFileFailures(root / "destination");
    CheckDirectoryFailures(root);
    CheckMemoryFailures();
    CheckPollerFailures();
    CheckAppleLoopFailure();
    CheckProcessFailure();
    CheckEntropyFailures();
}

}  // namespace XOS::Common::Tests
