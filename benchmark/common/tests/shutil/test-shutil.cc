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
#include <limits>
#include <new>
#include <sstream>
#include <stdexcept>
#include <streambuf>

#ifndef _WIN32
#include <grp.h>
#include <pwd.h>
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

    std::istringstream failedState("bytes");
    failedState.setstate(std::ios::failbit);
    CHECK(CopyFileObj(failedState, output) == std::errc::io_error);
    std::istringstream readable("value");
    std::ostringstream unavailableOutput;
    unavailableOutput.setstate(std::ios::badbit);
    CHECK(CopyFileObj(readable, unavailableOutput) == std::errc::io_error);
    CHECK(
        CopyFileObj(readable, output, std::numeric_limits<std::size_t>::max()) ==
        std::errc::invalid_argument);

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
    CHECK(CopyFileContents("", target).GetError() == std::errc::invalid_argument);
    CHECK(CopyFileContents(source, "").GetError() == std::errc::invalid_argument);
    CHECK(Copy2(source, source).GetError() == std::errc::file_exists);
    CHECK(Copy2("", target).GetError() == std::errc::invalid_argument);
    CHECK(
        CopyFileContents(root / "absent", target).GetError() ==
        std::errc::no_such_file_or_directory);
    CHECK(
        CopyFileContents(source, root / "absent" / "target").GetError() ==
        std::errc::no_such_file_or_directory);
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
 * @brief Verify tree copy and move failures preserve the source and existing targets.
 * @param root Private scratch directory.
 */
void CheckTreeFailures(const std::filesystem::path& root) {
    using namespace XOS::Common::Shutil;
    namespace Fs       = std::filesystem;
    const auto source  = root / "tree-errors-source";
    const auto target  = root / "tree-errors-target";
    const auto missing = root / "tree-errors-missing";
    Fs::create_directory(source);
    Fs::create_directory(target);
    CHECK(WriteFileAtomically(source / "file", {}));
    const auto noSource = CopyTree(missing, target);
    CHECK(!noSource && noSource.GetError() == std::errc::no_such_file_or_directory);
    CHECK(!CopyTree(source, "") && !CopyTree("", target));
    const auto blocked = CopyTree(source, source / "file" / ".." / "copy");
    CHECK(!blocked);
    CHECK(CopyTree(source, target / "blocker"));
    const auto alreadyThere = CopyTree(source, target / "blocker");
    CHECK(!alreadyThere && alreadyThere.GetError() == std::errc::file_exists);
    CHECK(Path::IsFile(target / "blocker" / "file"));
    CHECK(WriteFileAtomically(target / "file-destination", {}));
    TreeOptions merge;
    merge.dirs_exist_ok_ = true;
    CHECK(!CopyTree(source, target / "file-destination", merge));
    CHECK(RmTree(target / "file-destination") == std::errc::not_a_directory);
    CHECK(!RmTree(target / "file-destination", true));

    const auto denied    = std::make_error_code(std::errc::permission_denied);
    merge.copy_function_ = [&](Path::PathView input, Path::PathView output) {
        CHECK(input.GetNativePath() && *input.GetNativePath() == source / "file");
        CHECK(output.GetNativePath() && *output.GetNativePath() == target / "file");
        return Path::PathResult<Fs::path>::Failure(denied);
    };
    const auto rejected = CopyTree(source, target, merge);
    CHECK(!rejected && rejected.GetError() == denied);
    CHECK(Path::IsFile(source / "file") && !Path::LExists(target / "file"));
    merge.copy_function_ = [](const auto& from, const auto& to) {
        return CopyFileContents(from, to);
    };
    merge.ignore_ = [denied](const auto& directory, const auto&) -> std::vector<Fs::path> {
        throw Fs::filesystem_error("fixture refusal", directory, denied);
    };
    const auto exception = CopyTree(source, target, merge);
    CHECK(!exception && exception.GetError() == denied && !Path::LExists(target / "file"));
    merge.ignore_ = {};
    CHECK(CopyTree(source, target, merge) && Path::IsFile(target / "file"));

    const auto same = Move(source, source);
    CHECK(same && same.GetValue() == source);
    const auto occupied = Move(source / "file", target);
    CHECK(!occupied && occupied.GetError() == std::errc::file_exists);
    const auto absent = Move(missing, target);
    CHECK(!absent && absent.GetError() == std::errc::no_such_file_or_directory);
    CHECK(!Move(source, "") && !Move("", target));

#ifndef _WIN32
    const auto link = source / "dangling";
    Fs::create_symlink("missing", link);
    CHECK(!CopyTree(source, target, merge));
    merge.ignore_dangling_symlinks_ = true;
    CHECK(CopyTree(source, target, merge));
    CHECK(Path::IsLink(link) && !Path::LExists(target / "dangling"));
    merge.symlinks_ = true;
    CHECK(CopyTree(source, target, merge) && Path::IsLink(target / "dangling"));
    CHECK(!CopyTree(source, target, merge) && Path::IsLink(target / "dangling"));
#endif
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
    const auto registered = GetUnpackFormats();
    const auto customReader =
        std::find_if(registered.begin(), registered.end(), [&](const auto& item) {
            return item.name_ == custom.name_;
        });
    CHECK(customReader != registered.end() && customReader->extensions_ == custom.extensions_);
    const auto placeholder = [](const auto&, const auto&) { return std::error_code{}; };
    CHECK(RegisterUnpackFormat({"", {".empty"}, ""}, placeholder) == std::errc::invalid_argument);
    CHECK(
        RegisterUnpackFormat({"invalid-suffix", {"."}, ""}, placeholder) ==
        std::errc::invalid_argument);
    CHECK(
        RegisterUnpackFormat({"invalid-suffix", {".name/child"}, ""}, placeholder) ==
        std::errc::invalid_argument);
    CHECK(
        RegisterUnpackFormat({"empty-suffixes", {}, ""}, placeholder) ==
        std::errc::invalid_argument);
    CHECK(
        RegisterUnpackFormat({"missing-reader", {".unused"}, ""}, {}) ==
        std::errc::invalid_argument);
    // Built-in suffixes stay reserved even when the native archive tool is unavailable.
    CHECK(RegisterUnpackFormat({"other-tar", {".tar"}, ""}, placeholder) == std::errc::file_exists);
    CHECK(RegisterUnpackFormat({"other-tar", {".tgz"}, ""}, placeholder) == std::errc::file_exists);
    auto conflict  = custom;
    conflict.name_ = "conflicting-format";
    CHECK(RegisterUnpackFormat(conflict, [](const auto&, const auto&) {
              return std::error_code{};
          }) == std::errc::file_exists);
    const auto customArchive = MakeArchive(root / "custom", "test-format", root, "archive-input");
    CHECK(customArchive && !UnpackArchive(customArchive.GetValue(), root / "custom-out"));
    CHECK(ReadFile(root / "custom-out" / "data", payload.size()));
    CHECK(UnregisterArchiveFormat("test-format") && UnregisterUnpackFormat("test-format"));
    const auto unregistered = GetUnpackFormats();
    CHECK(std::none_of(unregistered.begin(), unregistered.end(), [&](const auto& item) {
        return item.name_ == custom.name_;
    }));
    CHECK(
        UnpackArchive(root / "custom.nxrfixture", root, "test-format") ==
        std::errc::invalid_argument);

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

    const auto output         = root / "invalid-output";
    const auto invalidArchive = MakeArchive(output, "tar", source, source);
    CHECK(!invalidArchive && invalidArchive.GetError() == std::errc::invalid_argument);
    const auto relativeParent = MakeArchive(output, "tar", source, "../archive-input");
    CHECK(!relativeParent && relativeParent.GetError() == std::errc::invalid_argument);
    CHECK(!Path::LExists(root / "invalid-output.tar"));
    CHECK(!MakeArchive(output, "tar", source, "absent"));
    CHECK(!Path::LExists(root / "invalid-output.tar"));
    CHECK(WriteFileAtomically(root / "invalid.tar", payload));
    CHECK(!MakeArchive(root / "invalid.tar" / "nested", "tar", source));
    CHECK(UnpackArchive(root / "invalid.tar", root / "invalid-destination"));
    CHECK(!Path::LExists(root / "invalid-destination"));
    CHECK(!UnpackArchive(replaced.GetValue(), root / "archive-with-separator" / ""));
#ifndef _WIN32
    const auto redirected = root / "archive-destination-link";
    std::filesystem::create_directory_symlink(extracted, redirected);
    CHECK(
        UnpackArchive(replaced.GetValue(), redirected / "") ==
        std::errc::too_many_symbolic_link_levels);
#endif
}

/**
 * @brief Check native disk usage, executable search and terminal fallback.
 * @param root Private scratch directory.
 */
void CheckSystem(const std::filesystem::path& root) {
    using namespace XOS::Common::Shutil;
    const auto usage = DiskUsage(root);
    CHECK(usage && usage.GetValue().total_ >= usage.GetValue().free_);
    const auto empty = DiskUsage(std::filesystem::path{});
    CHECK(!empty && empty.GetError() == std::errc::invalid_argument);
    const auto missing = DiskUsage(root / "missing-usage-entry");
    CHECK(!missing && missing.GetError() == std::errc::no_such_file_or_directory);
    CHECK(!Which("nxr-not-an-executable-name", 1, ""));
    const auto terminal = GetTerminalSize({80, 24});
    CHECK(terminal.first > 0 && terminal.second > 0);
#ifndef _WIN32
    {
        // Explicit values take precedence. Invalid values use detected dimensions or defaults.
        const auto*     columns      = std::getenv("COLUMNS");
        const auto      savedColumns = columns ? std::optional<std::string>(columns) : std::nullopt;
        const auto*     lines        = std::getenv("LINES");
        const auto      savedLines   = lines ? std::optional<std::string>(lines) : std::nullopt;
        const ScopeExit restore([&]() noexcept {
            CHECK(
                (savedColumns ? setenv("COLUMNS", savedColumns->c_str(), 1)
                              : unsetenv("COLUMNS")) == 0);
            CHECK((savedLines ? setenv("LINES", savedLines->c_str(), 1) : unsetenv("LINES")) == 0);
        });
        CHECK(setenv("COLUMNS", "117", 1) == 0 && setenv("LINES", "43", 1) == 0);
        CHECK(GetTerminalSize({80, 24}) == std::make_pair(117u, 43u));
        CHECK(setenv("COLUMNS", "117x", 1) == 0 && setenv("LINES", "-43", 1) == 0);
        const auto detected = GetTerminalSize({80, 24});
        CHECK(detected.first > 0 && detected.second > 0);
        CHECK(setenv("COLUMNS", "0", 1) == 0 && unsetenv("LINES") == 0);
        const auto fallback = GetTerminalSize({80, 24});
        CHECK(fallback.first > 0 && fallback.second > 0);
    }

    const auto file         = root / "source";
    const auto ownerId      = static_cast<std::uint64_t>(geteuid());
    const auto groupId      = static_cast<std::uint64_t>(getegid());
    const auto numericOwner = Chown(file, Account{ownerId}, Account{groupId});
    if (const auto* user = getpwuid(geteuid()); user && user->pw_name) {
        const std::string userName(user->pw_name);
        if (const auto* group = getgrgid(getegid()); group && group->gr_name) {
            CHECK(
                Chown(
                    file,
                    Account{std::string_view(userName)},
                    Account{std::string_view(group->gr_name)}) == numericOwner);
        }
    }
    constexpr auto kMissingAccount = "nxr-no-such-user-5419";
    if (!getpwnam(kMissingAccount)) {
        CHECK(
            Chown(file, Account{std::string_view(kMissingAccount)}) ==
            std::errc::no_such_file_or_directory);
    }
    if (!getgrnam(kMissingAccount)) {
        CHECK(
            Chown(file, Account{}, Account{std::string_view(kMissingAccount)}) ==
            std::errc::no_such_file_or_directory);
    }
    CHECK(Which(file, 0) == file && !Which(file));
    CHECK(Chown(file, Account{}) == std::errc::invalid_argument);
    CHECK(Chown(std::filesystem::path{}, Account{std::uint64_t{0}}) == std::errc::invalid_argument);
    CHECK(
        Chown(file, Account{std::numeric_limits<std::uint64_t>::max()}) ==
        std::errc::invalid_argument);
    CHECK(Chown(file, Account{std::string_view{}}) == std::errc::invalid_argument);
    CHECK(
        Chown(root / "missing-ownership-entry", Account{static_cast<std::uint64_t>(getuid())}) ==
        std::errc::no_such_file_or_directory);
    CHECK(
        Chown(file, Account{std::string_view("missing\0account", 15)}) ==
        std::errc::invalid_argument);
    CHECK(
        Chown(file, Account{}, Account{std::numeric_limits<std::uint64_t>::max()}) ==
        std::errc::invalid_argument);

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

#if defined(__linux__) && !defined(__ANDROID__)
/**
 * @brief Verify cross-device move and cleanup when a second writable filesystem is available.
 * @param root Primary temporary directory.
 */
void CheckCrossDeviceMoves(const std::filesystem::path& root) {
    using namespace XOS::Common::Shutil;
    namespace Fs = std::filesystem;
    auto other   = TemporaryDirectory::Create("/dev/shm");
    if (!other) {
        return;
    }
    const auto& target     = other.GetValue().Path();
    const auto  sourceInfo = Path::Stat(root);
    const auto  targetInfo = Path::Stat(target);
    CHECK(sourceInfo && targetInfo);
    if (sourceInfo.GetValue().identity_[0] == targetInfo.GetValue().identity_[0]) {
        return;
    }

    constexpr std::array<std::uint8_t, 3> kPayload{12, 0, 34};
    const auto                            original = root / "cross-device-file";
    CHECK(WriteFileAtomically(original, kPayload));
    const auto refused = std::make_error_code(std::errc::permission_denied);
    const auto failed  = Move(original, target, [refused](auto, auto) {
        return Path::PathResult<Fs::path>::Failure(refused);
    });
    CHECK(!failed && failed.GetError() == refused);
    CHECK(Path::IsFile(original) && !Path::LExists(target / original.filename()));

    const auto moved = Move(original, target);
    CHECK(moved && moved.GetValue() == target / original.filename() && !Path::LExists(original));
    const auto copied = ReadFile(moved.GetValue(), kPayload.size());
    CHECK(
        copied &&
        std::equal(
            copied.GetValue().begin(), copied.GetValue().end(), kPayload.begin(), kPayload.end()));

    const auto tree = root / "cross-device-directory";
    CHECK(Fs::create_directories(tree / "nested"));
    CHECK(WriteFileAtomically(tree / "nested" / "contents", kPayload));
    Fs::create_symlink("nested/contents", tree / "relative");
    const auto movedTree = Move(tree, target);
    CHECK(movedTree && !Path::LExists(tree));
    CHECK(Fs::read_symlink(movedTree.GetValue() / "relative") == "nested/contents");
    CHECK(Path::IsFile(movedTree.GetValue() / "relative"));

    const auto link = root / "cross-device-link";
    Fs::create_symlink("missing", link);
    const auto movedLink = Move(link, target);
    CHECK(movedLink && !Path::LExists(link));
    CHECK(Fs::read_symlink(movedLink.GetValue()) == "missing");
}
#endif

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
    CheckTreeFailures(root);
#if defined(__linux__) && !defined(__ANDROID__)
    CheckCrossDeviceMoves(root);
#endif
    CheckArchives(root);
    CheckSystem(root);
}

}  // namespace XOS::Common::Tests
