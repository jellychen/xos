/**
 * @file test-tempfile.cc
 * @brief Verifies private name reservation, lifecycle modes and transactional spool rollover.
 */

#include "../../../../common/files/tempfile/tempfile.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/functional/scope-exit.h"
#include "../../../../common/path/path.h"

#include <array>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#if defined(__linux__) || (defined(__APPLE__) && TARGET_OS_OSX)
#include <signal.h>
#include <sys/resource.h>
#endif

namespace XOS::Common::Tests {
namespace {

#if defined(__unix__) || defined(__APPLE__)
/**
 * @brief Verify that a stale TMPDIR does not prevent using a writable TEMP directory.
 * @param root Private writable parent provided by the test.
 */
void CheckTemporaryRootFallback(const std::filesystem::path& root) {
    // Retain independent copies because setenv may invalidate pointers returned by getenv.
    const char* const previousTmpDir = std::getenv("TMPDIR");
    const char* const previousTemp   = std::getenv("TEMP");
    const auto tmpDir = previousTmpDir ? std::optional<std::string>(previousTmpDir) : std::nullopt;
    const auto temp   = previousTemp ? std::optional<std::string>(previousTemp) : std::nullopt;
    const ScopeExit restore([&]() noexcept {
        if (tmpDir) {
            setenv("TMPDIR", tmpDir->c_str(), 1);
        } else {
            unsetenv("TMPDIR");
        }
        if (temp) {
            setenv("TEMP", temp->c_str(), 1);
        } else {
            unsetenv("TEMP");
        }
    });
    const auto      missing = root / "missing-temp-root";
    CHECK(setenv("TMPDIR", missing.c_str(), 1) == 0);
    CHECK(setenv("TEMP", root.c_str(), 1) == 0);

    std::error_code nativeError;
    static_cast<void>(std::filesystem::temp_directory_path(nativeError));
    const auto directory = XOS::Common::TemporaryDirectory::Create();
    CHECK(directory);
    if (nativeError) {
        CHECK(directory.GetValue().Path().parent_path() == root);
    }

    // A configured directory can literally have the spelling of an expansion expression.
    const auto                  cwd = std::filesystem::current_path();
    const ScopeExit             restoreDirectory([&]() noexcept {
        std::error_code error;
        std::filesystem::current_path(cwd, error);
        CHECK(!error);
    });
    const std::filesystem::path literal("${TMPDIR}");
    CHECK(std::filesystem::create_directory(root / literal));
    std::filesystem::current_path(root);
    CHECK(setenv("TMPDIR", literal.c_str(), 1) == 0);
    const auto selected = TempFile::GetTempDir();
    CHECK(selected && selected.GetValue() == std::filesystem::current_path() / literal);
}
#endif

/**
 * @brief Exercise automatic and caller-managed deletion with explicit name fragments.
 * @param root Private parent provided by the test.
 */
void CheckLifetimes(const std::filesystem::path& root) {
    using namespace XOS::Common::TempFile;
    const NameOptions options{root, "prefix-", ".temp"};
    auto              persistent = MkSTemp(options);
    CHECK(persistent && persistent.GetValue().path_.parent_path() == root);
    const auto spelling = XOS::Common::Path::BaseName(persistent.GetValue().path_);
    CHECK(spelling.starts_with("prefix-") && spelling.ends_with(".temp"));
    CHECK(!persistent.GetValue().file_.Close());
    CHECK(XOS::Common::Path::IsFile(persistent.GetValue().path_));
#ifndef _WIN32
    const auto mode = std::filesystem::status(persistent.GetValue().path_).permissions();
    CHECK(
        (mode & (std::filesystem::perms::group_all | std::filesystem::perms::others_all)) ==
        std::filesystem::perms::none);
#endif
    auto defaultNamed = NamedTemporaryFile(options);
    CHECK(defaultNamed && !defaultNamed.GetValue().Path().empty());
    const auto onClose = defaultNamed.GetValue().Path();
    CHECK(!defaultNamed.GetValue().Close() && !XOS::Common::Path::LExists(onClose));

    std::filesystem::path deferred;
    {
        auto named = NamedTemporaryFile(options, DeleteMode::ON_DESTRUCTION);
        CHECK(named);
        deferred = named.GetValue().Path();
        CHECK(!named.GetValue().Close() && XOS::Common::Path::LExists(deferred));
        auto moved = std::move(named).GetValue();
        CHECK(moved.Path() == deferred);
    }
    CHECK(!XOS::Common::Path::LExists(deferred));
    {
        const auto keep = NamedTemporaryFile(options, DeleteMode::KEEP);
        CHECK(keep);
        deferred = keep.GetValue().Path();
    }
    CHECK(XOS::Common::Path::IsFile(deferred));
    const auto manualDir = MkDTemp(options);
    CHECK(manualDir && XOS::Common::Path::IsDir(manualDir.GetValue()));
    std::filesystem::path cleaned;
    {
        const auto automatic = TempFile::TemporaryDirectory(options);
        CHECK(automatic);
        cleaned = automatic.GetValue().Path();
    }
    CHECK(!XOS::Common::Path::LExists(cleaned));
    {
        const auto retained = TempFile::TemporaryDirectory(options, false, false);
        CHECK(retained);
        cleaned = retained.GetValue().Path();
    }
    CHECK(XOS::Common::Path::IsDir(cleaned));
    const auto rejected = MkSTemp({root, "../escape-", ""});
    CHECK(!rejected && rejected.GetError() == std::errc::invalid_argument);
    constexpr auto    kMissing = std::errc::no_such_file_or_directory;
    const NameOptions missing{root / "missing-parent"};
    CHECK(MkSTemp(missing).GetError() == kMissing);
    CHECK(MkDTemp(missing).GetError() == kMissing);
    CHECK(NamedTemporaryFile(missing).GetError() == kMissing);
    CHECK(TemporaryFile(missing).GetError() == kMissing);
    const NameOptions malformedParent{
        std::filesystem::path(std::string_view("bad\0directory", 13))};
    CHECK(MkSTemp(malformedParent).GetError() == std::errc::invalid_argument);
    CHECK(MkDTemp(malformedParent).GetError() == std::errc::invalid_argument);
    CHECK(!MkTemp(options) && MkTemp(options).GetError() == std::errc::operation_not_supported);
}

/**
 * @brief Check data and position through automatic, forced and failed rollover.
 * @param root Private parent provided by the test.
 */
void CheckSpool(const std::filesystem::path& root) {
    using namespace XOS::Common::TempFile;
    auto raw = TemporaryFile({root});
    CHECK(raw);
#ifndef _WIN32
    CHECK(raw.GetValue().Path().empty());
#endif
    auto                              spool = SpooledTemporaryFile(4, {root});
    const std::array<std::uint8_t, 4> data{7, 9, 3, 2};
    CHECK(spool.Write(data).GetValue() == 4 && !spool.IsRolledOver());
    CHECK(spool.Seek(File::Origin::CURRENT, 2).GetValue() == 6);
    CHECK(spool.Write(std::span(data).first(1)).GetValue() == 1 && spool.IsRolledOver());
    CHECK(spool.Seek(File::Origin::BEGIN, 0).GetValue() == 0);
    std::array<std::uint8_t, 7> read{};
    CHECK(spool.Read(read).GetValue() == read.size());
    CHECK(read == (std::array<std::uint8_t, 7>{7, 9, 3, 2, 0, 0, 7}));
    CHECK(!spool.Truncate(4) && spool.GetLength().GetValue() == 4);
    CHECK(spool.Seek(File::Origin::CURRENT, 0).GetValue() == 7 && !spool.Close());
    CHECK(!spool.Read(read));

    auto forced = SpooledTemporaryFile(0, {root});
    CHECK(forced.Write(data) && !forced.IsRolledOver() && forced.GetFile());
    CHECK(forced.IsRolledOver() && forced.GetLength().GetValue() == 4);

    auto unavailable = SpooledTemporaryFile(4, {root / "nonexistent"});
    CHECK(unavailable.Write(data));
    CHECK(
        !unavailable.Write(data) && !unavailable.IsRolledOver() &&
        unavailable.GetLength().GetValue() == 4);
    CHECK(unavailable.Seek(File::Origin::CURRENT, 0).GetValue() == 4);
    CHECK(unavailable.Rollover() == std::errc::no_such_file_or_directory);
    CHECK(unavailable.Truncate(8) == std::errc::no_such_file_or_directory);
    CHECK(!unavailable.IsRolledOver() && unavailable.GetLength().GetValue() == 4);
}

/**
 * @brief Verify stream boundaries across both backing stores.
 * @param root Private parent for the disk backing.
 */
void CheckSpoolBoundaries(const std::filesystem::path& root) {
    using namespace TempFile;
    constexpr std::array<std::uint8_t, 3> kBytes{2, 4, 8};
    for (bool disk : {false, true}) {
        auto spool = SpooledTemporaryFile(0, {root});
        if (disk) {
            CHECK(!spool.Rollover());
        }
        std::array<std::uint8_t, 4> read{};
        CHECK(spool.Read(read).GetValue() == 0 && spool.Write({}).GetValue() == 0);
        CHECK(spool.Write(kBytes).GetValue() == kBytes.size());
        CHECK(spool.Seek(File::Origin::END, -2).GetValue() == 1);
        CHECK(spool.Read({}).GetValue() == 0);
        CHECK(spool.Read(read).GetValue() == 2 && read[0] == 4 && read[1] == 8);
        CHECK(spool.Read(read).GetValue() == 0);
        CHECK(spool.Seek(File::Origin::BEGIN, -1).GetError() == std::errc::invalid_argument);
        CHECK(
            spool.Seek(static_cast<File::Origin>(-1), 0).GetError() == std::errc::invalid_argument);

        const auto maximum = std::numeric_limits<std::int64_t>::max();
        CHECK(spool.Seek(File::Origin::BEGIN, maximum).GetValue() == maximum);
        CHECK(spool.Seek(File::Origin::CURRENT, 1).GetError() == std::errc::value_too_large);
        CHECK(spool.Write(kBytes).GetError() == std::errc::value_too_large);
        CHECK(spool.Seek(File::Origin::CURRENT, 0).GetValue() == maximum);
        CHECK(spool.GetLength().GetValue() == kBytes.size());
        CHECK(!spool.Close());
        CHECK(spool.Write(kBytes).GetError() == std::errc::bad_file_descriptor);
        CHECK(spool.Seek(File::Origin::BEGIN, 0).GetError() == std::errc::bad_file_descriptor);
        CHECK(spool.Truncate(0) == std::errc::bad_file_descriptor);
    }
}

/**
 * @brief Check resize, flush and ownership transfer on both sides of spool rollover.
 * @param root Private temporary directory for the disk backing.
 */
void CheckSpoolResizeAndMove(const std::filesystem::path& root) {
    using namespace XOS::Common::TempFile;
    auto                              spool = SpooledTemporaryFile(4, {root});
    const std::array<std::uint8_t, 4> prefix{4, 3, 2, 1};
    CHECK(spool.Write(prefix).GetValue() == prefix.size());
    CHECK(!spool.Flush() && !spool.IsRolledOver());
    CHECK(spool.Seek(File::Origin::BEGIN, 1).GetValue() == 1);
    CHECK(!spool.Truncate(2) && spool.GetLength().GetValue() == 2);
    CHECK(spool.Truncate(-1) == std::errc::invalid_argument);
    CHECK(!spool.Truncate(8) && spool.IsRolledOver() && spool.GetLength().GetValue() == 8);
    CHECK(spool.Seek(File::Origin::CURRENT, 0).GetValue() == 1);
    CHECK(!spool.Flush());

    auto moved = std::move(spool);
    CHECK(spool.Flush() == std::errc::bad_file_descriptor);
    CHECK(!spool.GetFile());
    CHECK(moved.IsRolledOver() && moved.Seek(File::Origin::CURRENT, 0).GetValue() == 1);
    std::array<std::uint8_t, 1> next{};
    CHECK(moved.Read(next).GetValue() == next.size() && next.front() == 3);
    CHECK(!moved.Close() && !moved.Close());
    CHECK(moved.Flush() == std::errc::bad_file_descriptor);
    CHECK(moved.GetLength().GetError() == std::errc::bad_file_descriptor);
}

#if defined(__linux__) || (defined(__APPLE__) && TARGET_OS_OSX)
/**
 * @brief Verify that a disk write reports the accepted prefix when a later write fails.
 * @param root Private parent provided by the test.
 */
void CheckShortSpoolWrite(const std::filesystem::path& root) {
    auto spool = TempFile::SpooledTemporaryFile(0, {root});
    CHECK(!spool.Rollover());
    constexpr std::array<std::uint8_t, 4> data{7, 9, 3, 2};
    auto                                  retry = TempFile::SpooledTemporaryFile(1, {root});
    CHECK(retry.Write(std::span(data).first(1)).GetValue() == 1);
    CHECK(retry.Seek(File::Origin::BEGIN, 2).GetValue() == 2);
    auto partial = TempFile::SpooledTemporaryFile(1, {root});
    CHECK(partial.Write(std::span(data).first(1)).GetValue() == 1);

    {
        struct rlimit original{};
        CHECK(getrlimit(RLIMIT_FSIZE, &original) == 0);
        struct sigaction ignore{};
        struct sigaction previous{};
        ignore.sa_handler = SIG_IGN;
        CHECK(sigemptyset(&ignore.sa_mask) == 0);
        CHECK(sigaction(SIGXFSZ, &ignore, &previous) == 0);
        const ScopeExit restore([&]() noexcept {
            CHECK(setrlimit(RLIMIT_FSIZE, &original) == 0);
            CHECK(sigaction(SIGXFSZ, &previous, nullptr) == 0);
        });
        auto            limited = original;
        limited.rlim_cur        = 2;
        CHECK(setrlimit(RLIMIT_FSIZE, &limited) == 0);

        const auto written = spool.Write(data);
        CHECK(written && written.GetValue() == 2);
        const auto failed = spool.Write(std::span(data).subspan(written.GetValue()));
        CHECK(!failed && failed.GetError() == std::errc::file_too_large);
        CHECK(spool.Seek(File::Origin::CURRENT, 0).GetValue() == 2);

        // Staging the initial byte works. Extending the staged file past the limit fails.
        CHECK(retry.Truncate(3) == std::errc::file_too_large);
        CHECK(!retry.IsRolledOver() && retry.GetLength().GetValue() == 1);
        const auto rejected = retry.Write(std::span(data).last(1));
        CHECK(!rejected && rejected.GetError() == std::errc::file_too_large);
        CHECK(!retry.IsRolledOver() && retry.GetLength().GetValue() == 1);
        CHECK(retry.Seek(File::Origin::CURRENT, 0).GetValue() == 2);

        // A rollover that did accept bytes must publish the new backing and cursor.
        const auto prefix = partial.Write(std::span(data).subspan(1));
        CHECK(prefix && prefix.GetValue() == 1 && partial.IsRolledOver());
        CHECK(partial.Seek(File::Origin::CURRENT, 0).GetValue() == 2);
    }

    CHECK(spool.Write(std::span(data).last(2)).GetValue() == 2);
    CHECK(spool.Seek(File::Origin::BEGIN, 0).GetValue() == 0);
    std::array<std::uint8_t, 4> read{};
    CHECK(spool.Read(read).GetValue() == read.size() && read == data);

    CHECK(retry.Write(std::span(data).last(1)).GetValue() == 1 && retry.IsRolledOver());
    CHECK(retry.Seek(File::Origin::BEGIN, 0).GetValue() == 0);
    std::array<std::uint8_t, 3> retried{};
    CHECK(retry.Read(retried).GetValue() == retried.size());
    CHECK(retried == (std::array<std::uint8_t, 3>{7, 0, 2}));

    CHECK(partial.Write(std::span(data).last(2)).GetValue() == 2);
    CHECK(partial.Seek(File::Origin::BEGIN, 0).GetValue() == 0);
    CHECK(partial.Read(read).GetValue() == read.size() && read == data);
}
#endif

}  // namespace

/**
 * @brief Verify temporary entry and spool behavior in a private test directory.
 */
void TestTempFile() {
    const auto parent = XOS::Common::TemporaryDirectory::Create();
    CHECK(parent);
    CHECK(TempFile::GetTempDir() && TempFile::GetTempDirB());
    CHECK(TempFile::GetTempPrefixB() == TempFile::GetTempPrefix());
#if defined(__unix__) || defined(__APPLE__)
    CheckTemporaryRootFallback(parent.GetValue().Path());
#endif
    CheckLifetimes(parent.GetValue().Path());
    CheckSpool(parent.GetValue().Path());
    CheckSpoolBoundaries(parent.GetValue().Path());
    CheckSpoolResizeAndMove(parent.GetValue().Path());
#if defined(__linux__) || (defined(__APPLE__) && TARGET_OS_OSX)
    CheckShortSpoolWrite(parent.GetValue().Path());
#endif
}

}  // namespace XOS::Common::Tests
