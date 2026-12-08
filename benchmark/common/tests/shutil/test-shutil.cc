/**
 * @file test-shutil.cc
 * @brief Exercises high-level file, tree and archive operations in isolated directories.
 */

#include "../../../../common/files/shutil/shutil.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"
#include "../../../../common/functional/scope-exit.h"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <new>
#include <sstream>
#include <stdexcept>
#include <streambuf>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Models an application stream whose device reports errors with exceptions.
 */
class FailingStream final : public std::streambuf {
public:

    /**
     * @brief Set the exception raised by the stream device.
     * @param failure Captured exception to rethrow during each transfer.
     */
    explicit FailingStream(std::exception_ptr failure) : failure_(std::move(failure)) {
    }

protected:

    /**
     * @brief Fail a read while the stream is transferring bytes.
     * @return This operation always throws.
     */
    std::streamsize xsgetn(char*, std::streamsize) override {
        std::rethrow_exception(failure_);
    }

    /**
     * @brief Fail a write while the stream is transferring bytes.
     * @return This operation always throws.
     */
    std::streamsize xsputn(const char*, std::streamsize) override {
        std::rethrow_exception(failure_);
    }

private:

    const std::exception_ptr failure_;  ///< Error raised by both operations.
};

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

    for (const auto& failure :
         {std::make_exception_ptr(std::runtime_error("device failed")),
          std::make_exception_ptr(std::errc::io_error),
          std::make_exception_ptr(42)}) {
        FailingStream device(failure);
        std::istream  failedRead(&device);
        failedRead.exceptions(std::ios::badbit);
        CHECK(CopyFileObj(failedRead, output) == std::errc::io_error);
        std::ostream failedWrite(&device);
        failedWrite.exceptions(std::ios::badbit);
        std::istringstream readable("value");
        CHECK(CopyFileObj(readable, failedWrite) == std::errc::io_error);
    }
    FailingStream exhausted(std::make_exception_ptr(std::bad_alloc{}));
    std::istream  failedAllocation(&exhausted);
    failedAllocation.exceptions(std::ios::badbit);
    bool allocationThrew = false;
    try {
        static_cast<void>(CopyFileObj(failedAllocation, output));
    } catch (const std::bad_alloc&) {
        allocationThrew = true;
    }
    CHECK(allocationThrew);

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

    const auto directory = root / "copy-directory";
    CHECK(std::filesystem::create_directory(directory));
    const auto copied = Copy(source, directory);
    CHECK(copied && copied.GetValue() == directory / source.filename());
    CHECK(ReadFile(copied.GetValue(), original.size()).GetValue() == content.GetValue());

    auto reader      = File::Open(source);
    auto same        = File::Open(source);
    auto destination = File::Open(
        root / "file-object", {FileAccess::READ_WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(reader && same && destination);
    auto& input   = reader.GetValue();
    auto& written = destination.GetValue();
    CHECK(CopyFileObj(input, same.GetValue()) == std::errc::file_exists);
    CHECK(CopyFileObj(input, written, {}) == std::errc::invalid_argument);
    CHECK(input.Seek(File::Origin::BEGIN, 2).GetValue() == 2);
    std::array<std::uint8_t, 2> scratch{};
    CHECK(!CopyFileObj(input, written, scratch));
    CHECK(input.Seek(File::Origin::CURRENT, 0).GetValue() == 5);
    CHECK(written.Seek(File::Origin::BEGIN, 0).GetValue() == 0);
    std::array<std::uint8_t, 3> remaining{};
    CHECK(written.Read(remaining).GetValue() == remaining.size());
    CHECK((remaining == std::array<std::uint8_t, 3>{3, 4, 5}));
}

/**
 * @brief Match Unicode ranges, single-character globs and individual malformed filename bytes.
 */
void CheckIgnorePatterns() {
    using XOS::Common::Shutil::IgnorePatterns;
    using Path = std::filesystem::path;
    const Path       root(".");
    const std::array names{
        Path(u8"é.txt"), Path(u8"ê.txt"), Path(u8"漢.txt"), Path(u8"é漢.txt"), Path(u8"📄.txt")};
    const auto range = IgnorePatterns({"[é-ê].txt"})(root, names);
    CHECK(range.size() == 2 && range[0] == names[0] && range[1] == names[1]);
    const auto negated = IgnorePatterns({"[!éê].txt"})(root, names);
    CHECK(negated.size() == 2 && negated[0] == names[2] && negated[1] == names[4]);
    const auto star = IgnorePatterns({"*[漢].txt"})(root, names);
    CHECK(star.size() == 2 && star[0] == names[2] && star[1] == names[3]);
    const auto single = IgnorePatterns({"?.txt"})(root, names);
    CHECK(single.size() == 4 && single.back() == names[4]);
#ifndef _WIN32
    const std::array malformed{Path("x\x80.txt")};
    CHECK(IgnorePatterns({"?.txt"})(root, malformed).empty());
    CHECK(IgnorePatterns({"??.txt"})(root, malformed).size() == 1);
    const auto rawRange = IgnorePatterns({"[x-\x80].txt"})(root, names);
    CHECK(rawRange.size() == 3 && rawRange.back() == names[2]);
#endif
}

/**
 * @brief Copy the listed entries even if the callback creates another file.
 * @param root Private scratch directory.
 */
void CheckCopyTreeListing(const std::filesystem::path& root) {
    using namespace XOS::Common::Shutil;
    const auto source = root / "snapshot-source";
    const auto target = root / "snapshot-target";
    std::filesystem::create_directory(source);
    CHECK(WriteFileAtomically(source / "early", {}));
    TreeOptions options;
    options.ignore_ = [](const auto& directory, auto names) {
        CHECK(names.size() == 1 && names.front() == "early");
        CHECK(WriteFileAtomically(directory / "late", {}));
        return std::vector<std::filesystem::path>{};
    };
    CHECK(CopyTree(source, target, options));
    CHECK(Path::IsFile(source / "late"));
    CHECK(Path::IsFile(target / "early") && !Path::Exists(target / "late"));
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

    const auto alias = root / "inside-alias";
    std::filesystem::create_directory_symlink(source / "inside", alias);
    TreeOptions overlap;
    overlap.ignore_   = IgnorePatterns({"nested"});
    const auto nested = CopyTree(source, alias / "nested", overlap);
    CHECK(!nested && nested.GetError() == std::errc::invalid_argument);
    CHECK(!Path::Exists(source / "inside" / "nested"));

    const auto other = source / "other";
    const auto merge = root / "merge";
    std::filesystem::create_directory(other);
    std::filesystem::create_directory(merge);
    const std::array<std::uint8_t, 2> before{8, 2};
    CHECK(WriteFileAtomically(other / "keep", before));
    std::filesystem::create_directory_symlink(other, merge / "inside");
    overlap.dirs_exist_ok_ = true;
    const auto redirected  = CopyTree(source, merge, overlap);
    CHECK(!redirected && redirected.GetError() == std::errc::invalid_argument);
    const auto saved = ReadFile(other / "keep", before.size());
    CHECK(
        saved &&
        std::equal(saved.GetValue().begin(), saved.GetValue().end(), before.begin(), before.end()));

    const auto fileMerge = root / "file-merge";
    std::filesystem::create_directory(fileMerge);
    std::filesystem::create_symlink(other / "keep", fileMerge / "hidden.tmp");
    const auto fileRedirect = CopyTree(source, fileMerge, overlap);
    CHECK(!fileRedirect && fileRedirect.GetError() == std::errc::invalid_argument);
    const auto untouched = ReadFile(other / "keep", before.size());
    CHECK(untouched && untouched.GetValue() == saved.GetValue());

    const auto missingMerge = root / "missing-merge";
    std::filesystem::create_directory(missingMerge);
    std::filesystem::create_symlink(other / "new-file", missingMerge / "hidden.tmp");
    const auto missingRedirect = CopyTree(source, missingMerge, overlap);
    CHECK(!missingRedirect && missingRedirect.GetError() == std::errc::invalid_argument);
    CHECK(!Path::LExists(other / "new-file"));

    const auto outside  = root / "outside";
    const auto disjoint = root / "disjoint";
    std::filesystem::create_directory(outside);
    std::filesystem::create_directory(disjoint);
    std::filesystem::create_directory_symlink(outside, disjoint / "inside");
    CHECK(CopyTree(source, disjoint, overlap));
    CHECK(Path::IsFile(outside / "keep"));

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
    CHECK(!RegisterArchiveFormat(custom, [](const auto& name, const auto& base, const auto& item) {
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

    const ArchiveFormat shortSuffix{"a-short", {".nxrfixture"}, "short suffix"};
    const ArchiveFormat longSuffix{"z-long", {".data.nxrfixture"}, "long suffix"};
    CHECK(!RegisterUnpackFormat(shortSuffix, [](const auto&, const auto&) {
        return std::make_error_code(std::errc::operation_canceled);
    }));
    CHECK(!RegisterUnpackFormat(
        longSuffix, [](const auto&, const auto&) { return std::error_code{}; }));
    CHECK(!UnpackArchive(root / "custom.data.nxrfixture", root));
    CHECK(UnregisterUnpackFormat(longSuffix.name_));
    CHECK(UnpackArchive(root / "custom.data.nxrfixture", root) == std::errc::operation_canceled);
    CHECK(UnregisterUnpackFormat(shortSuffix.name_));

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
        if (kind == "gztar") {
            const auto alias = root / "alternate.tgz";
            std::filesystem::rename(archive.GetValue(), alias);
            CHECK(!UnpackArchive(alias, root / "alternate-out"));
            CHECK(ReadFile(root / "alternate-out" / "data", payload.size()));
        }
    }

    // An existing output under the input tree must not become a member of the new archive.
    // Both a same-named nested file and a file that matches the name as a glob must survive.
    std::filesystem::create_directory(source / "nested");
    CHECK(WriteFileAtomically(source / "nested" / "report[1].tar", payload));
    CHECK(WriteFileAtomically(source / "report1.tar", payload));
    const auto report = source / "report[1]";
    CHECK(MakeArchive(report, "tar", source));
    const auto replaced  = MakeArchive(report, "tar", source);
    const auto extracted = root / "replaced-report";
    CHECK(replaced && !UnpackArchive(replaced.GetValue(), extracted));
    CHECK(!Path::Exists(extracted / "report[1].tar"));
    CHECK(Path::IsFile(extracted / "nested" / "report[1].tar"));
    CHECK(Path::IsFile(extracted / "report1.tar"));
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

    const auto                  cwd       = std::filesystem::current_path();
    const auto* const           path      = std::getenv("PATH");
    const auto                  savedPath = path ? std::optional<std::string>(path) : std::nullopt;
    const ScopeExit             restore([&]() noexcept {
        std::error_code error;
        std::filesystem::current_path(cwd, error);
        CHECK(!error);
        CHECK((savedPath ? setenv("PATH", savedPath->c_str(), 1) : unsetenv("PATH")) == 0);
    });
    const std::filesystem::path literal("${PATH}");
    CHECK(std::filesystem::create_directory(root / literal));
    CHECK(WriteFileAtomically(root / literal / "common-which-probe", {}));
    std::filesystem::current_path(root);
    CHECK(setenv("PATH", literal.c_str(), 1) == 0);
    CHECK(Which("common-which-probe", 0) == literal / "common-which-probe");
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
    CheckIgnorePatterns();
    CheckCopyTreeListing(root);
    CheckTree(root);
    CheckArchives(root);
    CheckSystem(root);
}

}  // namespace XOS::Common::Tests
