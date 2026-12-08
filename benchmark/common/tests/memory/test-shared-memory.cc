/**
 * @file test-shared-memory.cc
 * @brief Verifies native read-only capabilities and interprocess shared-memory access.
 */

#include "../../../../common/memory/shared-memory-region.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"
#include "../../../../common/functional/scope-exit.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

#ifdef __APPLE__
#include <TargetConditionals.h>
#endif

#if !defined(_WIN32) && !defined(__ANDROID__) && (!defined(__APPLE__) || TARGET_OS_OSX)
#define COMMON_TEST_SHARED_MEMORY_CHILD
#endif

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef COMMON_TEST_SHARED_MEMORY_CHILD
#include <spawn.h>
#include <sys/wait.h>

extern char** environ;
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Test extent that crosses default pages on both hosts.
 */
constexpr std::size_t kRegionSize = 64 * 1024 + 13;

/**
 * @brief Write deterministic test markers at both ends of a mapping.
 * @param producer Shared region with local write access.
 */
void WriteMarkers(const SharedMemoryRegion& producer) {
    auto mapping = producer.MapWritable();
    CHECK(mapping && mapping.GetValue().WritableBytes());
    auto bytes = *mapping.GetValue().WritableBytes();
    CHECK(std::all_of(bytes.begin(), bytes.end(), [](auto value) { return value == 0; }));
    bytes.front() = 0x28;
    bytes.back()  = 0xe3;
}

/**
 * @brief Verify the native API denies writable shared mapping of the transferred handle.
 * @param native Borrowed capability produced by DuplicateReadOnlyHandle().
 */
void CheckNativeAccess(SharedMemoryHandle::Native native) {
#ifdef _WIN32
    const auto handle = reinterpret_cast<HANDLE>(native);
    DWORD      flags  = 0;
    CHECK(GetHandleInformation(handle, &flags) != 0);
    CHECK((flags & HANDLE_FLAG_INHERIT) == 0);
    CHECK(MapViewOfFile(handle, FILE_MAP_WRITE, 0, 0, kRegionSize) == nullptr);
#else
    const auto descriptor = static_cast<int>(native);
    const auto flags      = fcntl(descriptor, F_GETFL);
    CHECK(flags >= 0 && (flags & O_ACCMODE) == O_RDONLY);
    struct stat backing{};
    CHECK(fstat(descriptor, &backing) == 0 && backing.st_nlink == 0);
    CHECK(
        mmap(nullptr, kRegionSize, PROT_READ | PROT_WRITE, MAP_SHARED, descriptor, 0) ==
        MAP_FAILED);
    CHECK(errno == EACCES || errno == EPERM);
#endif
}

/**
 * @brief Import an authorized handle and inspect the producer's markers.
 * @param handle Native read-only capability transferred to this process.
 * @return Mapped result independent of the imported region's lifetime.
 */
SharedMemoryMapping ReadMarkers(SharedMemoryHandle handle) {
    CheckNativeAccess(handle.Get());
    auto reader = SharedMemoryRegion::ImportReadOnly(std::move(handle), kRegionSize);
    CHECK(reader);
    const auto writable = reader.GetValue().MapWritable();
    CHECK(!writable && writable.GetError() == std::errc::permission_denied);
    auto mapping = reader.GetValue().MapReadOnly();
    CHECK(mapping && !mapping.GetValue().WritableBytes());
    const auto bytes = mapping.GetValue().Bytes();
    CHECK(bytes.size() == kRegionSize && bytes.front() == 0x28 && bytes.back() == 0xe3);
    return std::move(mapping).GetValue();
}

/**
 * @brief Replace live mappings and capabilities without invalidating independent views.
 */
void CheckSharedMemoryMoveAssignment() {
    auto first  = SharedMemoryRegion::Create(kRegionSize);
    auto second = SharedMemoryRegion::Create(kRegionSize);
    CHECK(first && second);
    WriteMarkers(second.GetValue());
    auto oldView = first.GetValue().MapReadOnly();
    auto newView = second.GetValue().MapWritable();
    CHECK(oldView && newView);
    auto oldHandle = first.GetValue().DuplicateReadOnlyHandle();
    auto newHandle = second.GetValue().DuplicateReadOnlyHandle();
    CHECK(oldHandle && newHandle);

    first.GetValue() = std::move(second.GetValue());
    CHECK(second.GetValue().Size() == 0 && !second.GetValue().MapReadOnly());
    CHECK(newView.GetValue().Bytes().back() == 0xe3 && oldView.GetValue().Bytes().back() == 0);
    oldView.GetValue() = std::move(newView.GetValue());
    CHECK(newView.GetValue().Bytes().empty() && !newView.GetValue().WritableBytes());
    CHECK(oldView.GetValue().WritableBytes());
    (*oldView.GetValue().WritableBytes())[0] = 0xf1;
    oldHandle.GetValue()                     = std::move(newHandle.GetValue());
    CHECK(!newHandle.GetValue());
    auto reader = SharedMemoryRegion::ImportReadOnly(std::move(oldHandle).GetValue(), kRegionSize);
    CHECK(reader);
    const auto mapped = reader.GetValue().MapReadOnly();
    CHECK(mapped && mapped.GetValue().Bytes().front() == 0xf1);
}

#ifndef _WIN32
/**
 * @brief Reject descriptors that cannot supply the requested read-only mapping.
 * @param parent Private directory where the test creates real backing storage.
 */
void CheckInvalidImports(const std::filesystem::path& parent) {
    constexpr std::array<std::uint8_t, 3> kContents{1, 2, 3};
    const auto                            file = parent / "import-backing";
    CHECK(WriteFileAtomically(file, kContents));

    const auto writable = open(file.c_str(), O_RDWR | O_CLOEXEC);
    CHECK(writable >= 0);
    const auto rejectedWriter =
        SharedMemoryRegion::ImportReadOnly(SharedMemoryHandle::Adopt(writable), kContents.size());
    CHECK(!rejectedWriter && rejectedWriter.GetError() == std::errc::permission_denied);

    const auto directory = open(parent.c_str(), O_RDONLY | O_CLOEXEC);
    CHECK(directory >= 0);
    const auto rejectedDirectory =
        SharedMemoryRegion::ImportReadOnly(SharedMemoryHandle::Adopt(directory), kContents.size());
    CHECK(!rejectedDirectory && rejectedDirectory.GetError() == std::errc::invalid_argument);

#ifdef O_PATH
    // A metadata-only handle matches the backing's type and extent but cannot authorize a map.
    const auto metadata = open(file.c_str(), O_PATH | O_CLOEXEC);
    CHECK(metadata >= 0);
    const auto rejectedMetadata =
        SharedMemoryRegion::ImportReadOnly(SharedMemoryHandle::Adopt(metadata), kContents.size());
    CHECK(!rejectedMetadata && rejectedMetadata.GetError() == std::errc::bad_file_descriptor);
#endif
}
#endif

#ifdef COMMON_TEST_SHARED_MEMORY_CHILD
/**
 * @brief Launch the test fixture with only the explicitly inherited shared-memory capability.
 * @param executable Path used to start the test harness.
 * @param handle Read-only local capability to duplicate into the child.
 */
void CheckInChild(char* executable, const SharedMemoryHandle& handle) {
    const auto parentDescriptor = static_cast<int>(handle.Get());

    // Explicit duplication in the spawn actions transfers just this capability across exec.
    const auto                 childDescriptor = parentDescriptor == 63 ? 64 : 63;
    posix_spawn_file_actions_t actions;
    CHECK(posix_spawn_file_actions_init(&actions) == 0);
    const ScopeExit destroy([&actions]() noexcept { posix_spawn_file_actions_destroy(&actions); });
    CHECK(posix_spawn_file_actions_adddup2(&actions, parentDescriptor, childDescriptor) == 0);

    char  option[]           = "--verify-shared-memory";
    auto  descriptorArgument = std::to_string(childDescriptor);
    char* arguments[]        = {executable, option, descriptorArgument.data(), nullptr};
    pid_t child              = 0;
    CHECK(posix_spawnp(&child, executable, &actions, nullptr, arguments, environ) == 0);

    int   status = 0;
    pid_t waited;
    do {
        waited = waitpid(child, &status, 0);
    } while (waited < 0 && errno == EINTR);
    CHECK(waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
#endif

}  // namespace

/**
 * @brief Read a transferred shared-memory capability in an exec'd child.
 * @param argument Native descriptor supplied by the test launcher.
 * @return Zero after verifying the mapped markers.
 */
int VerifySharedMemoryChild(std::string_view argument) {
#ifdef COMMON_TEST_SHARED_MEMORY_CHILD
    int        descriptor = -1;
    const auto parsed =
        std::from_chars(argument.data(), argument.data() + argument.size(), descriptor);
    if (parsed.ec != std::errc{} || parsed.ptr != argument.data() + argument.size() ||
        descriptor < 0) {
        return 1;
    }
    const auto mapping = ReadMarkers(SharedMemoryHandle::Adopt(descriptor));
    return mapping.Bytes().back() == 0xe3 ? 0 : 1;
#else
    static_cast<void>(argument);
    return 1;
#endif
}

/**
 * @brief Exercise read-only transfer, mapping ownership and native handle validation.
 * @param executable Path used to start the test harness.
 */
void TestSharedMemory(char* executable) {
    CHECK(!SharedMemoryRegion::Create(0));
    CHECK(!SharedMemoryRegion::Create(std::numeric_limits<std::size_t>::max()));
    CHECK(!SharedMemoryRegion::ImportReadOnly({}, kRegionSize));
    CheckSharedMemoryMoveAssignment();

#ifdef _WIN32
    const auto staged = SharedMemoryRegion::Create(kRegionSize, std::filesystem::path(L"."));
    CHECK(!staged && staged.GetError() == std::errc::operation_not_supported);
#else
    const auto staging = TemporaryDirectory::Create();
    CHECK(staging);
    const auto& parent        = staging.GetValue().Path();
    const auto  missingParent = SharedMemoryRegion::Create(kRegionSize, parent / "missing");
    CHECK(!missingParent && missingParent.GetError() == std::errc::no_such_file_or_directory);
    const auto staged = SharedMemoryRegion::Create(kRegionSize, parent);
    CHECK(staged && std::filesystem::is_empty(parent));
    WriteMarkers(staged.GetValue());
    auto stagedReader = staged.GetValue().DuplicateReadOnlyHandle();
    CHECK(stagedReader);
    ReadMarkers(std::move(stagedReader).GetValue());
    CheckInvalidImports(parent);
#endif

    // Keep only a mapped reader after both regions have released their backing handles.
    const auto retained = [executable] {
        auto created = SharedMemoryRegion::Create(kRegionSize);
        CHECK(created);
        auto producer = std::move(created).GetValue();
        CHECK(created.GetValue().Size() == 0 && !created.GetValue().MapReadOnly());
        WriteMarkers(producer);

        auto transfer = producer.DuplicateReadOnlyHandle();
        CHECK(transfer);
#ifdef COMMON_TEST_SHARED_MEMORY_CHILD
        CheckInChild(executable, transfer.GetValue());
#else
        static_cast<void>(executable);
#endif

#ifndef _WIN32
        const auto flags = fcntl(static_cast<int>(transfer.GetValue().Get()), F_GETFD);
        CHECK(flags >= 0 && (flags & FD_CLOEXEC) != 0);

        auto wrongSize = producer.DuplicateReadOnlyHandle();
        CHECK(wrongSize);
        const auto invalid =
            SharedMemoryRegion::ImportReadOnly(std::move(wrongSize).GetValue(), kRegionSize + 1);
        CHECK(!invalid && invalid.GetError() == std::errc::invalid_argument);
#endif
        return ReadMarkers(std::move(transfer).GetValue());
    }();
    CHECK(retained.Bytes().front() == 0x28 && retained.Bytes().back() == 0xe3);
}

}  // namespace XOS::Common::Tests
