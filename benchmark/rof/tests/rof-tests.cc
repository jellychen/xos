/**
 * @file rof-tests.cc
 * @brief Exercises archive packing, indexed reads and virtual mount routing.
 */

#include "run-tests.h"
#include "rof.h"
#include "common/files/temporary-directory.h"
#include "common/files/util.h"
#include "common/functional/scope-exit.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

namespace {

namespace fs = std::filesystem;
using namespace XOS::Rof;

/**
 * @brief Logical block size of the version-one ROF format.
 */
constexpr std::size_t kBlock = 256 * 1024;

/**
 * @brief Fail a test when an expected condition is false.
 * @param condition Checked condition.
 * @param message Failure description.
 * @throws std::runtime_error If the condition is false.
 */
void Require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Unwrap a successful result and preserve error text on test failure.
 * @tparam T Successful payload type.
 * @param result Result to consume.
 * @return Owned payload, or void for status-only operations.
 * @throws std::system_error If the result holds an error.
 */
template <class T>
T Take(Result<T> result) {
    if (!result) {
        throw std::system_error(result.GetError());
    }
    return std::move(result).GetValue();
}

/**
 * @brief Write bytes to a test fixture.
 * @param path Destination fixture path.
 * @param bytes Borrowed fixture bytes.
 * @throws std::system_error If writing fails.
 */
void Write(const fs::path& path, std::span<const std::uint8_t> bytes) {
    Take(XOS::Common::WriteFileAtomically(path, bytes));
}

/**
 * @brief Create a file combining highly compressible and pseudo-random full blocks.
 * @return Fixture bytes with a compressed short tail.
 */
std::vector<std::uint8_t> MakeData() {
    std::vector<std::uint8_t> data(2 * kBlock + 1111, 0x53);
    std::uint32_t             state = 0x197d399du;

    // The middle block should stay raw even when the other two blocks compress well.
    for (auto& byte : std::span(data).subspan(kBlock, kBlock)) {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        byte = static_cast<std::uint8_t>(state);
    }
    return data;
}

/**
 * @brief Compare two byte ranges using the iterator-based standard algorithm.
 * @param left First borrowed range.
 * @param right Second borrowed range.
 * @return True when both sizes and byte contents match.
 */
bool EqualBytes(std::span<const std::uint8_t> left, std::span<const std::uint8_t> right) {
    return std::equal(left.begin(), left.end(), right.begin(), right.end());
}

/**
 * @brief Verify stored and compressed reads, metadata and bounds.
 * @param rawPath Uncompressed archive fixture.
 * @param packedPath Compressed archive fixture.
 * @param expected Logical contents shared by both archives.
 */
void CheckArchives(
    const fs::path&               rawPath,
    const fs::path&               packedPath,
    std::span<const std::uint8_t> expected) {
    const auto raw    = Take(Archive::Open(rawPath));
    const auto packed = Take(Archive::Open(packedPath));
    Require(fs::file_size(packedPath) < fs::file_size(rawPath), "compressed archive size");
    const fs::path entry = fs::path(u8"\u6570\u636e") / "file.bin";
    const auto     info  = Take(packed.GetInfo(entry));
    Require(
        info.size_ == expected.size() && info.name_ == "file.bin" && info.modified_ &&
            !info.is_directory_ && info.is_compressed_,
        "archive file metadata");
    const auto directory = Take(packed.GetInfo(fs::path(u8"\u6570\u636e") / "empty"));
    Require(
        directory.is_directory_ && directory.name_ == "empty" && directory.size_ == 0,
        "empty directory metadata");
    Require(
        Take(packed.GetInfo({})).is_directory_ && Take(packed.GetInfo("/")).is_directory_,
        "archive root metadata");
    const auto rootedInfo = Take(packed.GetInfo("/" / entry));
    Require(
        rootedInfo.name_ == info.name_ && rootedInfo.size_ == info.size_, "rooted archive lookup");
    Require(
        !packed.OpenFile("missing") && !packed.OpenFile("../file.bin") &&
            !packed.OpenFile("/../file.bin"),
        "invalid entries");

    // The raw file is a zero-copy view and the compressed file supports exact range reads.
    const auto rawFile = Take(raw.OpenFile(entry));
    const auto rawView = rawFile.BorrowBytes();
    Require(rawView && EqualBytes(*rawView, expected), "zero-copy raw file");
    Require(EqualBytes(Take(rawFile.ReadAll(expected.size())), expected), "whole raw file");
    const auto packedFile = Take(packed.OpenFile("/" / entry));
    Require(!packedFile.BorrowBytes(), "compressed file cannot be borrowed");
    const auto whole = Take(packedFile.ReadAll(expected.size()));
    Require(EqualBytes(whole, expected), "whole compressed file");
    Require(!packedFile.ReadAll(expected.size() - 1), "whole-file allocation limit");

    // Cross both orders of raw and compressed blocks with partial reads.
    std::array<std::uint8_t, 200> range{};
    const auto                    offset = kBlock - 102;
    Require(Take(packedFile.ReadAt(offset, range)) == range.size(), "cross-block count");
    Require(EqualBytes(range, expected.subspan(offset, range.size())), "cross-block bytes");
    const auto nextOffset = 2 * kBlock - 95;
    Require(Take(packedFile.ReadAt(nextOffset, range)) == range.size(), "raw to zlib count");
    Require(EqualBytes(range, expected.subspan(nextOffset, range.size())), "raw to zlib bytes");
    Require(Take(packedFile.ReadAt(expected.size() - 5, range)) == 5, "clamped read");
    Require(
        Take(packedFile.ReadAt(std::numeric_limits<std::uint64_t>::max(), range)) == 0,
        "offset beyond EOF");
    const auto empty = Take(packed.OpenFile("zero"));
    Require(Take(empty.ReadAll(0)).empty(), "zero-length file");
}

/**
 * @brief Verify mount precedence, native and archive metadata, and retained handles.
 * @param source Local root directory fixture.
 * @param archive Existing compressed archive.
 * @param outside Native file outside the local root.
 */
void CheckMounts(const fs::path& source, const fs::path& archive, const fs::path& outside) {
    auto& vfs = FileSystem::Instance();
    Take(vfs.MountDirectory("/", source));
    Take(vfs.MountArchive("mounted", archive));
    Require(!vfs.MountDirectory("/mounted", source), "duplicate mount");
    const fs::path file = fs::path(u8"\u6570\u636e") / "file.bin";
    const auto     path = "/mounted" / file;
    const auto     info = Take(vfs.GetInfo(path));
    Require(info.is_compressed_ && info.name_ == "file.bin", "mounted archive attributes");
    Require(Take(vfs.GetInfo("/mounted")).name_ == "mounted", "mount root name");

    // Shadow a directory in the archive, then reveal that archive when the child is removed.
    Take(vfs.MountDirectory(path.parent_path(), source));
    Require(!vfs.GetInfo(path), "most specific mount owns a missing lookup");
    Take(vfs.Unmount(path.parent_path()));
    const auto                   retained = Take(vfs.OpenFile(path.relative_path()));
    std::array<std::uint8_t, 24> concurrent{};
    std::thread                  reader([&] {
        const auto read = retained.ReadAt(0, concurrent);
        if (!read || read.GetValue() != concurrent.size()) {
            concurrent.fill(0);
        }
    });
    const XOS::Common::ScopeExit joinReader([&reader]() noexcept {
        if (reader.joinable()) {
            reader.join();
        }
    });
    Take(vfs.Unmount("mounted"));
    reader.join();
    Require(concurrent.front() == 0x53, "concurrent retained read");
    Require(!vfs.OpenFile(path), "unmounted lookup");

    // Local paths use the same GetInfo, ReadAt and ReadFile entry points.
    const auto local     = "/" / file;
    const auto localInfo = Take(vfs.GetInfo(local));
    Require(
        localInfo.size_ == info.size_ && localInfo.name_ == "file.bin" &&
            !localInfo.is_compressed_ && localInfo.modified_,
        "local attributes");
    Require(Take(vfs.GetInfo("/" / file.parent_path())).is_directory_, "local directory");
    Require(Take(vfs.ReadAt(local, 0, concurrent)) == concurrent.size(), "local range");
    Require(Take(vfs.ReadFile("zero", 0)).empty(), "local whole-file read");
    Require(!vfs.GetInfo("/../zero") && !vfs.GetInfo("../zero"), "parent traversal");
    std::error_code error;
    fs::create_symlink(outside, source / "external-link", error);
    if (!error) {
        Require(!vfs.OpenFile("/external-link"), "external link rejected");
    }
    Take(vfs.Unmount("/"));
}

/**
 * @brief Confirm that malformed input is rejected without reading beyond its bounds.
 * @param directory Temporary directory for test artifacts.
 */
void CheckCorruption(const fs::path& directory) {
    const auto source = directory / "one-file";
    fs::create_directory(source);
    std::vector<std::uint8_t> data(kBlock + 64, 0x42);
    Write(source / "file", data);
    const auto archive = directory / "damage.rof";
    Take(PackDirectory(source, archive, Compression::ZLIB));
    auto bytes = Take(XOS::Common::ReadFile(archive, data.size()));

    // Change the first zlib header while leaving archive metadata intact.
    bytes[8] ^= 0x80;
    Write(archive, bytes);
    const auto opened = Take(Archive::Open(archive));
    const auto file   = Take(opened.OpenFile("file"));
    const auto read   = file.ReadAll(data.size());
    Require(!read && read.GetError() == std::errc::illegal_byte_sequence, "damaged zlib payload");

    // Truncating the footer must prevent the archive from mounting.
    const auto truncated = directory / "truncated.rof";
    Write(truncated, std::span(bytes).first(bytes.size() - 1));
    Require(!Archive::Open(truncated), "truncated archive");
    Require(!PackDirectory(source, source / "recursive.rof"), "recursive output rejected");

    // A failed pack must preserve the archive already present at the destination.
    std::error_code error;
    fs::create_symlink(source / "file", source / "link", error);
    if (!error) {
        const auto previous = Take(XOS::Common::ReadFile(truncated, data.size()));
        Require(!PackDirectory(source, truncated), "non-regular input rejected");
        Require(
            Take(XOS::Common::ReadFile(truncated, data.size())) == previous, "atomic pack failure");
    }
}

/**
 * @brief Verify indexed listing, prefix boundaries and callback termination.
 * @param directory Temporary fixture directory.
 */
void CheckArchiveTraversal(const fs::path& directory) {
    const auto source = directory / "listing";
    fs::create_directories(source / "a" / "child" / "grandchild");
    fs::create_directory(source / "a0");
    Write(source / "a!", {});
    Write(source / "a" / "leaf", {});
    const auto path = directory / "listing.rof";
    Take(PackDirectory(source, path));
    const auto archive = Take(Archive::Open(path));
    const auto root    = Take(archive.List("/"));
    Require(
        root.size() == 3 && root[0].path_ == "a" && root[1].path_ == "a!" && root[2].path_ == "a0",
        "indexed listing excludes descendants and preserves adjacent siblings");
    const auto children = Take(archive.List("/a"));
    Require(
        children.size() == 2 && children[0].path_ == fs::path("a") / "child" &&
            children[1].path_ == fs::path("a") / "leaf",
        "child paths are archive relative");
    Require(Take(archive.List("a0")).empty(), "empty directory listing");
    const auto invalid = archive.List("a!");
    Require(!invalid && invalid.GetError() == std::errc::not_a_directory, "list a file");

    // A recursive prefix walk visits parent entries before descendants and omits its root.
    std::vector<fs::path> visited;
    Take(archive.Walk("/a", [&](const DirectoryEntry& entry) {
        visited.push_back(entry.path_);
        return true;
    }));
    Require(
        visited == std::vector<fs::path>{"a/child", "a/child/grandchild", "a/leaf"},
        "archive recursive order");
    visited.clear();
    Take(archive.Walk({}, [&](const DirectoryEntry& entry) {
        visited.push_back(entry.path_);
        return false;
    }));
    Require(visited == std::vector<fs::path>{"a"}, "early stop is successful");
}

/**
 * @brief Verify mount ancestors, overlay precedence and traversal snapshots.
 * @param directory Temporary fixture directory.
 */
void CheckVirtualTraversal(const fs::path& directory) {
    const auto base   = directory / "overlay-base";
    const auto nested = directory / "overlay-nested";
    fs::create_directories(base / "overlap");
    fs::create_directories(nested / "empty");
    Write(base / "overlap" / "hidden", {});
    Write(base / "branch", {});
    Write(base / "visible", {});
    Write(nested / "from-archive", {});
    const auto archive = directory / "overlay.rof";
    Take(PackDirectory(nested, archive));
    auto& vfs = FileSystem::Instance();

    // The root and ancestors are enumerable even without a backing at those paths.
    Require(Take(vfs.List()).empty(), "empty virtual root");
    Take(vfs.MountArchive("/only/deep", archive));
    Require(Take(vfs.GetInfo("/only")).is_directory_, "synthetic mount ancestor");
    const auto synthetic = Take(vfs.List());
    Require(synthetic.size() == 1 && synthetic[0].path_ == "/only", "synthetic root child");
    Take(vfs.Unmount("/only/deep"));

    Take(vfs.MountDirectory("/", base));
    Take(vfs.MountArchive("/overlap", archive));
    Take(vfs.MountDirectory("branch/mounted", nested));
    const auto root = Take(vfs.List());
    Require(
        root.size() == 3 && root[0].path_ == "/branch" && root[0].info_.is_directory_ &&
            root[1].path_ == "/overlap" && root[2].path_ == "/visible",
        "directory overlays shadow conflicting ordinary files");
    Require(
        !vfs.OpenFile("/branch") && Take(vfs.GetInfo("/branch")).is_directory_,
        "synthetic directory shadows backing file");
    const auto branch = Take(vfs.List("branch"));
    Require(branch.size() == 1 && branch[0].path_ == "/branch/mounted", "overlay through a file");
    Require(
        Take(vfs.List("/overlap")).size() == 2 && !vfs.GetInfo("/overlap/hidden"),
        "exact mount hides original directory children");

    // A relative virtual start still yields absolute virtual entry paths.
    std::vector<fs::path> visited;
    Take(vfs.Walk("overlap", [&](const DirectoryEntry& entry) {
        visited.push_back(entry.path_);
        return true;
    }));
    Require(
        visited == std::vector<fs::path>{"/overlap/empty", "/overlap/from-archive"},
        "root-relative virtual walk");
    visited.clear();

    // Removing a mount from a traversal callback leaves that traversal's backing snapshot intact.
    Take(vfs.Walk("/", [&](const DirectoryEntry& entry) {
        visited.push_back(entry.path_);
        if (entry.path_ == "/overlap") {
            Take(vfs.Unmount("/overlap"));
        }
        return true;
    }));
    Require(
        visited ==
            std::vector<fs::path>{
                "/branch",
                "/branch/mounted",
                "/branch/mounted/empty",
                "/branch/mounted/from-archive",
                "/overlap",
                "/overlap/empty",
                "/overlap/from-archive",
                "/visible"},
        "virtual walk order and mount snapshot");
    Require(
        Take(vfs.List("/overlap")).front().path_ == "/overlap/hidden",
        "subsequent listings see the unmount");
    Take(vfs.Unmount("/branch/mounted"));
    Take(vfs.Unmount("/"));
}

/**
 * @brief Verify complete extraction, output collisions and failure cleanup.
 * @param directory Temporary fixture directory.
 * @param raw Archive containing only raw files.
 * @param packed Archive with a mix of raw and compressed blocks.
 * @param expected Expected data shared by both archive modes.
 */
void CheckDump(
    const fs::path&               directory,
    const fs::path&               raw,
    const fs::path&               packed,
    std::span<const std::uint8_t> expected) {
    const auto output     = directory / "raw-dump";
    const auto compressed = directory / "packed-dump";
    const auto nested     = fs::path(u8"\u6570\u636e");
    for (const auto& [archive, destination] : std::array{
             std::pair{   raw,     output},
             std::pair{packed, compressed}
    }) {
        Take(DumpArchive(archive, destination));
        const auto data =
            Take(XOS::Common::ReadFile(destination / nested / "file.bin", expected.size()));
        Require(EqualBytes(data, expected), "dump file contents");
        Require(fs::is_directory(destination / nested / "empty"), "dump preserves empty folders");
        Require(fs::file_size(destination / "zero") == 0, "dump preserves empty files");
        const auto duplicate = DumpArchive(archive, destination);
        Require(
            !duplicate && duplicate.GetError() == std::errc::file_exists,
            "existing output is preserved");
    }
    const auto badOutput = directory / "bad-dump";
    Require(
        !DumpArchive(directory / "damage.rof", badOutput) && !fs::exists(badOutput),
        "corrupt payload is never published");
    Require(
        !DumpArchive(directory / "truncated.rof", badOutput) && !fs::exists(badOutput),
        "malformed index is never published");

    // The empty archive must publish an empty tree as a valid result.
    const auto empty        = directory / "empty-input";
    const auto emptyArchive = directory / "empty.rof";
    const auto emptyOutput  = directory / "empty-output";
    fs::create_directory(empty);
    Take(PackDirectory(empty, emptyArchive));
    Take(DumpArchive(emptyArchive, emptyOutput));
    Require(fs::is_directory(emptyOutput) && fs::is_empty(emptyOutput), "empty archive dump");
}

}  // namespace

/**
 * @brief Build isolated fixtures and run ROF regression tests.
 * @return Zero for success or one after reporting the test failure.
 */
int XOS::Rof::Tests::RunRofTests() {
    try {
        const auto  workspace = Take(XOS::Common::TemporaryDirectory::Create());
        const auto& root      = workspace.Path();
        const auto  source    = root / "source";
        const auto  raw       = root / "raw.rof";
        const auto  packed    = root / "packed.rof";
        const auto  nested    = source / fs::path(u8"\u6570\u636e");
        fs::create_directories(nested / "empty");

        /*
         * A platform without native directory cursors can still read a prebuilt v1 index.
         * The empty archive stores an index offset of eight and a zero entry count.
         */
        if (IsCurrentSystemSupported() == SystemSupport::PARTIALLY_SUPPORTED) {
            constexpr std::array<std::uint8_t, 24> kEmpty{'R', 'O', 'F', 0, 1, 0, 0, 0, 8};
            Write(raw, kEmpty);
            const auto archive = Take(Archive::Open(raw));
            Require(Take(archive.List()).empty(), "archive enumeration remains available");
            const auto result = PackDirectory(source, packed);
            Require(
                !result && result.GetError() == std::errc::operation_not_supported &&
                    !fs::exists(packed),
                "packing requires native enumeration");
            auto& files = FileSystem::Instance();
            Take(files.MountDirectory("/local", source));
            const auto local = files.List("/local");
            Take(files.Unmount("/local"));
            Require(
                !local && local.GetError() == std::errc::operation_not_supported,
                "local enumeration unavailable");
            return 0;
        }
        Require(IsCurrentSystemSupported() == SystemSupport::SUPPORTED, "native ROF backend");

        // Create mixed, empty and nested entries before packing both modes.
        const auto data = MakeData();
        Write(nested / "file.bin", data);
        Write(source / "zero", {});
        Take(PackDirectory(source, raw, Compression::NONE));
        Take(PackDirectory(source, packed, Compression::ZLIB));
        CheckArchives(raw, packed, data);
        CheckMounts(source, packed, raw);
        CheckCorruption(root);
        CheckArchiveTraversal(root);
        CheckVirtualTraversal(root);
        CheckDump(root, raw, packed, data);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

#ifndef XOS_ROF_TEST_UIKIT_APP
/**
 * @brief Run the regression suite from a native command-line executable.
 * @return Status of the shared ROF test suite.
 */
int main() {
    return XOS::Rof::Tests::RunRofTests();
}
#endif
