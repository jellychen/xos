/**
 * @file test-shutil.cc
 * @brief Exercises high-level file, tree and archive operations in isolated directories.
 */

#include "../../../../common/files/shutil/shutil.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"

#include <algorithm>
#include <sstream>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Verify bounded stream copying, file contents, aliases and native metadata.
 * @param root Private scratch directory.
 */
void CheckCopy(const std::filesystem::path& root) {
    using namespace XOS::Common::Shutil;
    std::istringstream stream("prefixvalue");
    stream.seekg(6);
    std::ostringstream output;
    CHECK(!CopyFileObj(stream, output, 3) && output.str() == "value");
    std::istringstream throwsOnEof("value");
    throwsOnEof.exceptions(std::ios::failbit);
    std::ostringstream thrownOutput;
    CHECK(!CopyFileObj(throwsOnEof, thrownOutput) && thrownOutput.str() == "value");

    const std::array<std::uint8_t, 5> original{1, 0, 3, 4, 5};
    const auto                        source = root / "source";
    const auto                        target = root / "target";
    const auto                        second = root / "second";
    CHECK(WriteFileAtomically(source, original));
    CHECK(CopyFileContents(source, target));
    const auto content = ReadFile(target, original.size());
    CHECK(
        content && std::equal(
                       content.GetValue().begin(),
                       content.GetValue().end(),
                       original.begin(),
                       original.end()));
    const auto sameFile = CopyFileContents(source, source);
    CHECK(!sameFile && sameFile.GetError() == std::errc::file_exists);
    CHECK(Path::GetSize(source).GetValue() == original.size());
    const auto sourceTime = Path::GetMTime(source);
    CHECK(Copy2(source, second) && sourceTime.GetValue() == Path::GetMTime(second).GetValue());
    const auto regular = File::Open(source);
    CHECK(regular);
}

/**
 * @brief Check filtering, copytree merge, directory moves and symlink boundaries.
 * @param root Private scratch directory.
 */
void CheckTree(const std::filesystem::path& root) {
    using namespace XOS::Common::Shutil;
    const auto source = root / "source-tree";
    const auto target = root / "copy-tree";
    const auto moved  = root / "moved-tree";
    std::filesystem::create_directories(source / "inside");
    const std::array<std::uint8_t, 2> value{4, 9};
    CHECK(WriteFileAtomically(source / "inside" / "keep", value));
    CHECK(WriteFileAtomically(source / "hidden.tmp", value));
    CHECK(WriteFileAtomically(source / "log2", value));
    TreeOptions options;
    options.ignore_ = IgnorePatterns({"*.tmp", "log[0-9]"});
    CHECK(CopyTree(source, target, options));
    CHECK(Path::IsFile(target / "inside" / "keep"));
    CHECK(!Path::Exists(target / "hidden.tmp") && !Path::Exists(target / "log2"));
    CHECK(!CopyTree(source, target) && !CopyTree(source, source / "nested"));
    options.dirs_exist_ok_ = true;
    CHECK(CopyTree(source, target, options));
    CHECK(Move(target, moved) && !Path::Exists(target));
    CHECK(Path::IsFile(moved / "inside" / "keep"));
#ifndef _WIN32
    const auto link = root / "tree-link";
    std::filesystem::create_directory_symlink(source, link);
    CHECK(RmTree(link / "") && RmTree(link / "."));
    std::filesystem::create_directory_symlink(".", source / "self");
    const auto cycle = CopyTree(source, root / "cycle");
    CHECK(!cycle && cycle.GetError() == std::errc::too_many_symbolic_link_levels);
    options.symlinks_ = true;
    CHECK(CopyTree(source, root / "link-copy", options));
    CHECK(Path::IsLink(root / "link-copy" / "self"));
#endif
    CHECK(!RmTree(moved) && !Path::Exists(moved));
    CHECK(RmTree(moved) && !RmTree(moved, true));
}

/**
 * @brief Exercise archive format registration and archive round trips where a backend exists.
 * @param root Private scratch directory.
 */
void CheckArchives(const std::filesystem::path& root) {
    using namespace XOS::Common::Shutil;
    const ArchiveFormat               custom{"test-format", {".nxrfixture"}, "test archive"};
    const auto                        source = root / "archive-input";
    const std::array<std::uint8_t, 3> payload{13, 0, 19};
    std::filesystem::create_directory(source);
    CHECK(WriteFileAtomically(source / "data", payload));
    CHECK(
        !RegisterArchiveFormat(custom, [](const auto& name, const auto& base, const auto& item) {
            auto target = name;
            target += ".nxrfixture";
            return CopyFileContents(base / item / "data", target);
        }));
    CHECK(!RegisterUnpackFormat(custom, [](const auto& name, const auto& target) {
        std::filesystem::create_directories(target);
        const auto copied = CopyFileContents(name, target / "data");
        return copied ? std::error_code{} : copied.GetError();
    }));
    const auto customArchive = MakeArchive(root / "custom", "test-format", root, "archive-input");
    CHECK(customArchive && !UnpackArchive(customArchive.GetValue(), root / "custom-out"));
    CHECK(ReadFile(root / "custom-out" / "data", payload.size()));
    CHECK(UnregisterArchiveFormat("test-format") && UnregisterUnpackFormat("test-format"));

    const auto formats = GetArchiveFormats();
    if (formats.empty()) {
        const auto unsupported = MakeArchive(root / "no-backend", "tar", source);
        CHECK(!unsupported && unsupported.GetError() == std::errc::operation_not_supported);
        return;
    }
#if defined(__APPLE__)
    constexpr std::string_view kinds[]{"tar", "zip", "gztar", "bztar", "xztar", "zstdtar"};
#else
    constexpr std::string_view kinds[]{"tar", "zip"};
#endif
    for (const auto kind : kinds) {
        const auto archive = MakeArchive(root / (std::string(kind) + "-roundtrip"), kind, source);
        CHECK(archive);
        const auto destination = root / (std::string(kind) + "-out");
        CHECK(!UnpackArchive(archive.GetValue(), destination));
        const auto read = ReadFile(destination / "data", payload.size());
        CHECK(
            read &&
            std::equal(
                read.GetValue().begin(), read.GetValue().end(), payload.begin(), payload.end()));
    }
}

/**
 * @brief Check native disk usage, executable search and terminal fallback.
 * @param root Private scratch directory.
 */
void CheckSystem(const std::filesystem::path& root) {
    using namespace XOS::Common::Shutil;
    const auto usage = DiskUsage(root);
    CHECK(usage && usage.GetValue().total_ >= usage.GetValue().free_);
    CHECK(!Which("nxr-not-an-executable-name", 1, ""));
    const auto terminal = GetTerminalSize({80, 24});
    CHECK(terminal.first > 0 && terminal.second > 0);
#ifndef _WIN32
    const auto file = root / "source";
    CHECK(!Chown(file, Account{static_cast<std::uint64_t>(getuid())}) || Path::Exists(file));
    CHECK(Which(file, 0) == file && !Which(file));
#endif
}

}  // namespace

/**
 * @brief Run high-level file operations against a private filesystem fixture.
 */
void TestShutil() {
    const auto temporary = TemporaryDirectory::Create();
    CHECK(temporary);
    const auto& root = temporary.GetValue().Path();
    CheckCopy(root);
    CheckTree(root);
    CheckArchives(root);
    CheckSystem(root);
}

}  // namespace XOS::Common::Tests
