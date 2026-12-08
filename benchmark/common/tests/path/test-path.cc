/**
 * @file test-path.cc
 * @brief Checks Python os.path behavior for lexical and native path operations.
 */

#include "../../../../common/path/path.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/path/detail.h"
#include "../../../../common/files/enumerator.h"
#include "../../../../common/files/file.h"
#include "../../../../common/files/temporary-directory.h"
#include "../../../../common/files/util.h"
#include "../../../../common/functional/scope-exit.h"

#include <cstdlib>
#include <optional>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace XOS::Common::Tests {
namespace {

/**
 * @brief Exercise roots, trailing separators, drive-relative paths and borrowed input types.
 */
void CheckLexicalPaths() {
    using namespace XOS::Common::Path;
    const std::filesystem::path native("alpha");
    const std::string           beta("beta");
    const std::string_view      empty;
    const char* const           missing = nullptr;
    const PathView              emptyArgument(missing);
    const PathView              textArgument(beta);
    CHECK(emptyArgument.GetText().empty() && emptyArgument.GetNativePath() == nullptr);
    CHECK(textArgument.GetText().data() == beta.data() && textArgument.GetText() == beta);
    CHECK(
        XOS::Common::Path::Detail::IsSeparator('/') &&
        !XOS::Common::Path::Detail::IsSeparator('x'));
#ifdef _WIN32
    CHECK(Join(native, beta, empty) == "alpha\\beta\\");
    CHECK(Join("C:\\root", "\\part", "tail") == "C:\\part\\tail");
    CHECK(Join("C:", "leaf") == "C:leaf");
    CHECK(Join("C:\\root", "d:leaf") == "d:leaf");
    CHECK(Join("//host/share", "leaf") == "//host/share\\leaf");
    CHECK(SplitDrive("//host/share/a") == Parts("//host/share", "/a"));
    CHECK(SplitRoot("C:/a") == (RootParts{"C:", "/", "a"}));
    CHECK(Split("C:/dir///") == Parts("C:/dir", ""));
    CHECK(NormPath("C:/base/./a/../") == "C:\\base");
    CHECK(NormCase("C:/A/B") == "c:\\a\\b");
    CHECK(IsAbs("//host/share") && IsAbs("C:/a") && !IsAbs("/a") && !IsAbs("C:a"));
    CHECK(IsReserved("C:/AUX.txt") && IsReserved("name:stream") && !IsReserved(".."));
    CHECK(CommonPath({"C:/Alpha/Foo", "c:/alpha/Other"}).GetValue() == "C:\\Alpha");
    const auto different = RelPath("C:/foo", "D:/bar");
    CHECK(!different && different.GetError() == std::errc::cross_device_link);
#else
    CHECK(Join(native, beta, empty) == "alpha/beta/");
    CHECK(Join("a/", "/reset", "/final", "p") == "/final/p");
    CHECK(SplitRoot("//a") == (RootParts{"", "//", "a"}));
    CHECK(SplitRoot("///a") == (RootParts{"", "/", "//a"}));
    CHECK(SplitDrive("C:/a") == Parts("", "C:/a"));
    CHECK(Split("///") == Parts("///", ""));
    CHECK(Split("dir///name") == Parts("dir", "name"));
    CHECK(NormPath("//a//b/.//../") == "//a");
    CHECK(NormPath("///../../a") == "/a");
    CHECK(NormCase("A/B") == "A/B");
    CHECK(IsAbs("/a") && !IsAbs("x/a") && !IsReserved("name:stream"));
    CHECK(CommonPath({"/usr/lib", "/usr/local/lib"}).GetValue() == "/usr");
    CHECK(RelPath("/x/a/child", "/x/b").GetValue() == "../a/child");
#endif
    CHECK(SplitExt("foo.tar.gz") == Parts("foo.tar", ".gz"));
    CHECK(SplitExt("plain") == Parts("plain", ""));
    CHECK(SplitExt("...file") == Parts("...file", ""));
    CHECK(SplitExt("...file.") == Parts("...file", "."));
    CHECK(SplitExt("/x/.profile") == Parts("/x/.profile", ""));
    CHECK(BaseName("dir/") == "" && DirName("dir/") == "dir");
    CHECK(NormPath("") == "." && NormPath("a/..") == ".");
    CHECK(CommonPrefix({"extra", "extract", "ex"}) == "ex");
    CHECK(CommonPrefix({"alpha", "beta", "gamma"}).empty());
    CHECK(CommonPrefix({"test-é", "test-ê"}) == "test-");
    CHECK(CommonPrefix({"test-🖌", "test-🖋"}) == "test-");
    const std::string_view malformed = "test-\xc3x";
    CHECK(CommonPrefix({"test-é", malformed}) == "test-");
    CHECK(CommonPrefix({malformed, "test-é"}) == "test-");
    CHECK(CommonPrefix({"test-é\x80x", "test-ê\x80y"}) == "test-");
    CHECK(CommonPrefix({malformed, "test-\xc3y"}) == "test-\xc3");
    CHECK(CommonPrefix({}).empty() && !CommonPath({}));
    CHECK(!CommonPath({"/absolute", "relative"}) && !RelPath(""));
    CHECK(CommonPath({"alpha", "beta", "gamma"}).GetValue().empty());
    const std::array nativePaths{std::filesystem::path("dir/a"), std::filesystem::path("dir/b")};
    CHECK(CommonPath(nativePaths).GetValue() == "dir");
}

/**
 * @brief Verify variable expansion, environment round trips and platform quoting behavior.
 */
void CheckExpansion() {
    using namespace XOS::Common::Path;
#ifdef _WIN32
    CHECK(SetEnvironmentVariableW(L"COMMON_PATH_TEST_VALUE", L"known") != 0);
    const ScopeExit restore(
        []() noexcept { SetEnvironmentVariableW(L"COMMON_PATH_TEST_VALUE", nullptr); });
    CHECK(ExpandVars("'%COMMON_PATH_TEST_VALUE%'") == "'%COMMON_PATH_TEST_VALUE%'");
    CHECK(ExpandVars("%COMMON_PATH_TEST_VALUE%/%%/$$") == "known/%/$");
#else
    CHECK(setenv("COMMON_PATH_TEST_VALUE", "known", 1) == 0);
    const ScopeExit restore([]() noexcept { unsetenv("COMMON_PATH_TEST_VALUE"); });
    CHECK(ExpandVars("'$COMMON_PATH_TEST_VALUE'") == "'known'");
#endif
    CHECK(ExpandVars("a/${COMMON_PATH_TEST_VALUE}/$COMMON_PATH_TEST_VALUE") == "a/known/known");
    CHECK(ExpandVars("${COMMON_PATH_TEST_VALUE") == "${COMMON_PATH_TEST_VALUE");
    CHECK(ExpandVars("$COMMON_PATH_TEST_MISSING") == "$COMMON_PATH_TEST_MISSING");
    CHECK(ExpandVars("${}/$") == "${}/$");
    CHECK(
        ExpandVars(std::string_view("${XOS\0INVALID}", 14)) ==
        std::string_view("${XOS\0INVALID}", 14));
    CHECK(ExpandVars("$COMMON_PATH_TEST_VALUE.txt") == "known.txt");
    CHECK(ExpandUser("a/~") == "a/~");
    CHECK(IsAbs(AbsPath("").GetValue()));
}

#ifndef _WIN32
/**
 * @brief Expand a configured POSIX home without altering the spelling of its suffix.
 */
void CheckPosixHomeExpansion() {
    const char* const previous = std::getenv("HOME");
    const auto        saved    = previous ? std::optional<std::string>(previous) : std::nullopt;
    const ScopeExit   restore([&]() noexcept {
        CHECK((saved ? setenv("HOME", saved->c_str(), 1) : unsetenv("HOME")) == 0);
    });
    CHECK(setenv("HOME", "/common-home///", 1) == 0);
    CHECK(Path::ExpandUser("~") == "/common-home");
    CHECK(Path::ExpandUser("~/dir//leaf/") == "/common-home/dir//leaf/");
    CHECK(setenv("HOME", "/", 1) == 0);
    CHECK(Path::ExpandUser("~") == "/" && Path::ExpandUser("~/leaf") == "/leaf");
    CHECK(
        Path::ExpandUser("~xos-common-no-such-user-c66f89/file") ==
        "~xos-common-no-such-user-c66f89/file");
    const std::string_view invalidAccount("~user\0suffix/path", 17);
    CHECK(Path::ExpandUser(invalidAccount) == invalidAccount);
}
#endif

/**
 * @brief Verify symlink and metadata behavior on a disposable filesystem fixture.
 */
void CheckNativePaths() {
    using namespace XOS::Common::Path;
    const auto temporary = TemporaryDirectory::Create();
    CHECK(temporary);
    const auto&                       root   = temporary.GetValue().Path();
    const auto                        file   = root / "file";
    const auto                        absent = root / "missing";
    const std::array<std::uint8_t, 3> content{2, 0, 3};
    CHECK(WriteFileAtomically(file, content));
    CHECK(Exists(file) && LExists(file) && IsFile(file) && IsDir(root));
    CHECK(!Exists(absent) && !LExists(absent) && !IsFile(root) && !IsMount(root));
    CHECK(!Exists(std::string_view("x\0suffix", 8)));
    CHECK(GetSize(file).GetValue() == content.size() && !GetSize(absent));
    CHECK(GetATime(file) && GetMTime(file) && GetCTime(file));
    const auto info = Stat(file);
    CHECK(info && SameStat(info.GetValue(), Stat(file).GetValue()));
    CHECK(SameFile(file, file).GetValue() && !SameFile(file, root).GetValue());
    CHECK(SameFile(absent, file).GetError() == std::errc::no_such_file_or_directory);
    CHECK(SameFile(file, absent).GetError() == std::errc::no_such_file_or_directory);
    CHECK(RelPath(root, root).GetValue() == ".");
    const auto up = std::filesystem::path("..") / "..";
    CHECK(RelPath(root, root / "outer" / "inner").GetValue() == up.string());
    CHECK(RelPath(file, root).GetValue() == "file");
    const auto owner  = File::Open(file);
    const auto second = File::Open(file);
    CHECK(owner && second && Exists(owner.GetValue().GetNativeHandle()));
    CHECK(SameOpenFile(owner.GetValue().GetNativeHandle(), second.GetValue().GetNativeHandle())
              .GetValue());
    CHECK(!Exists(File::invalid_handle_));
    CHECK(
        RealPath(file, RealPathMode::REQUIRE_EXISTING) &&
        !RealPath(absent, RealPathMode::REQUIRE_EXISTING));
    CHECK(RealPath(absent, RealPathMode::ALLOW_MISSING));
#ifndef _WIN32
    CHECK(IsMount("/") && !IsDevDrive(root) && !IsJunction(root));
    CHECK(!IsMount(file) && !IsMount(std::string_view("x\0suffix", 8)));

    std::array<int, 2> sockets{};
    CHECK(::socketpair(AF_UNIX, SOCK_STREAM, 0, sockets.data()) == 0);
    const ScopeExit closeSockets([&]() noexcept {
        ::close(sockets[0]);
        ::close(sockets[1]);
    });
    const auto      socket = Stat(static_cast<std::intptr_t>(sockets[0]));
    CHECK(socket && socket.GetValue().type_ == std::filesystem::file_type::socket);
    std::filesystem::create_directories(root / "outer" / "inner");
    const auto link   = root / "link";
    const auto broken = root / "broken";
    std::filesystem::create_symlink("outer/inner", link);
    std::filesystem::create_symlink("missing", broken);
    CHECK(Exists(link) && IsLink(link) && IsDir(link));
    CHECK(!Exists(broken) && LExists(broken) && IsLink(broken));
    const auto canonical = std::filesystem::canonical(root);
    CHECK(RealPath(link / "..").GetValue() == (canonical / "outer").native());

    // Returning to a resolved directory link does not create another unresolved link chain.
    auto revisited = root;
    for (int visit = 0; visit < 300; ++visit) {
        revisited /= "link/../..";
    }
    const auto repeated = RealPath(revisited / "file", RealPathMode::REQUIRE_EXISTING);
    CHECK(repeated && repeated.GetValue() == (canonical / "file").native());
    const auto missing = RealPath(revisited / "missing", RealPathMode::ALLOW_MISSING);
    CHECK(missing && missing.GetValue() == (canonical / "missing").native());

    CHECK(
        RealPath(broken, RealPathMode::ALLOW_MISSING).GetValue() ==
        (canonical / "missing").native());
    const auto nonDirectory = RealPath(file / "..", RealPathMode::ALLOW_MISSING);
    CHECK(!nonDirectory && nonDirectory.GetError() == std::errc::not_a_directory);
    const auto loop = root / "loop";
    std::filesystem::create_symlink("loop", loop);
    const auto cycle = RealPath(loop, RealPathMode::REQUIRE_EXISTING);
    CHECK(!cycle && cycle.GetError() == std::errc::too_many_symbolic_link_levels);
    CHECK(RealPath(loop).GetValue() == (canonical / "loop").native());

    // Bound long acyclic chains as well as direct cycles.
    std::filesystem::path target("outer/inner");
    for (int index = 0; index < 272; ++index) {
        auto name = "chain-" + std::to_string(index);
        std::filesystem::create_symlink(target, root / name);
        target = std::move(name);
    }
    CHECK(RealPath(root / "chain-15", true).GetValue() == (canonical / "outer" / "inner").native());
    for (const auto mode : {RealPathMode::REQUIRE_EXISTING, RealPathMode::ALLOW_MISSING}) {
        const auto excessive = RealPath(root / target, mode);
        CHECK(!excessive && excessive.GetError() == std::errc::too_many_symbolic_link_levels);
    }
    CHECK(RealPath(root / target));
#endif
}

#if defined(__linux__)
/**
 * @brief Read large sparse file metadata by path, open handle and directory entry.
 */
void CheckLargeFileMetadata() {
    constexpr std::int64_t kLength = (std::int64_t{1} << 31) + 4096;
    const auto             scratch = TemporaryDirectory::Create();
    CHECK(scratch);
    const auto& root     = scratch.GetValue().Path();
    const auto  filename = root / "sparse";
    auto opened = File::Open(filename, {FileAccess::READ_WRITE, FileDisposition::CREATE_EXCLUSIVE});
    CHECK(opened && !opened.GetValue().SetLength(kLength));

    const auto byPath   = Path::GetSize(filename);
    const auto byHandle = Path::Stat(opened.GetValue().GetNativeHandle());
    CHECK(byPath && byPath.GetValue() == kLength);
    CHECK(byHandle && byHandle.GetValue().size_ == kLength);
    CHECK(Path::RealPath(filename, Path::RealPathMode::REQUIRE_EXISTING));

    auto directory =
        FileEnumerator::Open(root, {.error_policy_ = FileEnumerationOptions::ErrorPolicy::STOP});
    CHECK(directory);
    const auto entry = directory.GetValue().Next();
    CHECK(entry && entry.GetValue() && entry.GetValue()->path_ == filename);
    CHECK(entry.GetValue()->type_ == FileEntryType::FILE && entry.GetValue()->size_ == kLength);
}
#endif

}  // namespace

/**
 * @brief Run lexical, expansion and filesystem path regressions.
 */
void TestPath() {
    CheckLexicalPaths();
    CheckExpansion();
#ifndef _WIN32
    CheckPosixHomeExpansion();
#endif
    CheckNativePaths();
#if defined(__linux__)
    CheckLargeFileMetadata();
#endif
}

}  // namespace XOS::Common::Tests
