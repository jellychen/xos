/**
 * @file file-tests.cc
 * @brief Tests native path handling, open modes, descriptors, and code-file hooks.
 */

#include "test-support.h"

#include <components/io/native-platform.h>

#ifndef NXR_IO_GENERIC
#include <array>
#include <cstdlib>
#include <random>

#ifdef NXR_IO_WINDOWS_CRT
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#ifdef NXR_IO_POSIX_SIGNALS
#include <signal.h>
#endif
#include <unistd.h>
#endif
#endif

namespace XOS::IO::Test {

#ifndef NXR_IO_GENERIC
namespace {

/**
 * @brief Name used to test portable Unicode paths.
 */
constexpr char8_t kFileName[] = u8"\u6d41-\U0001f9ea.txt";

/**
 * @brief Check for the file independently of the module being tested.
 * @param path Fixture path.
 * @return True if the fixture exists.
 */
bool PathExists(const std::filesystem::path& path) {
#ifdef __wasi__
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0;
#else
    return std::filesystem::exists(path);
#endif
}

/**
 * @brief Join a fixture directory and a single relative child name.
 * @param directory Absolute directory supplied by the test host.
 * @param name Relative fixture name.
 * @return Joined path.
 */
std::filesystem::path ChildPath(
    const std::filesystem::path& directory,
    const std::filesystem::path& name) {
#ifdef __wasi__
    auto joined = directory.native();
    if (!joined.ends_with('/')) {
        joined.push_back('/');
    }
    joined.append(name.native());
    return std::filesystem::path(std::move(joined));
#else
    return directory / name;
#endif
}

/**
 * @brief Owns an isolated directory for filesystem assertions.
 */
class TemporaryDirectory {
public:

    /**
     * @brief Atomically create a private per-test directory name.
     * @throws std::runtime_error If no candidate can be used.
     */
    TemporaryDirectory() {
#ifdef __wasi__
        const char* const           configured = std::getenv("TMPDIR");
        const std::filesystem::path root(configured ? configured : "/tmp");
#else
        const auto root = std::filesystem::temp_directory_path();
#endif
        std::random_device random;
        for (unsigned attempt = 0; attempt < 32; ++attempt) {
            path_ = ChildPath(root, "nxr-io-test-" + std::to_string(random()));
#ifdef __wasi__
            if (::mkdir(path_.c_str(), 0700) == 0) {
                return;
            }
            const std::error_code error(errno, std::generic_category());
#else
            std::error_code error;
            if (std::filesystem::create_directory(path_, error)) {
                return;
            }
#endif
            Require(!error || error == std::errc::file_exists, error.message());
        }
        Require(false, "could not create a unique temporary directory");
    }

    /**
     * @brief Remove test files after their streams have been destroyed.
     */
    ~TemporaryDirectory() {
#ifdef __wasi__
        const auto file = ChildPath(path_, kFileName);
        static_cast<void>(::unlink(file.c_str()));
        static_cast<void>(::rmdir(path_.c_str()));
#else
        std::error_code error;
        std::filesystem::remove_all(path_, error);
#endif
    }

    /**
     * @brief Return the isolated directory path.
     * @return Borrowed native path valid for the fixture lifetime.
     */
    const std::filesystem::path& GetPath() const noexcept {
        return path_;
    }

private:

    /**
     * @brief Directory owned by the fixture.
     */
    std::filesystem::path path_;
};

/**
 * @brief Return virtual code bytes to prove the hook participates in opening.
 * @param path Absolute path supplied by OpenCode.
 * @return Memory code stream, or a permission error for the denied fixture.
 */
Result<std::unique_ptr<BinaryIOBase>> OpenCodeFixture(const std::filesystem::path& path) {
#ifdef __wasi__
    const bool denied = path.native().ends_with("/denied");
#else
    const bool denied = path.filename() == "denied";
#endif
    if (denied) {
        return Result<std::unique_ptr<BinaryIOBase>>::Failure(
            std::make_error_code(std::errc::permission_denied));
    }
    return Result<std::unique_ptr<BinaryIOBase>>::Success(
        std::make_unique<BytesIO>(AsBytes("virtual code")));
}

/**
 * @brief Check file dispatch and errors with a portable Unicode filename.
 * @param path Native path in the fixture directory.
 * @throws std::runtime_error On a failed file assertion.
 */
void CheckPath(const std::filesystem::path& path) {
    const auto invalid = Open(path, "rw");
    Require(!invalid && !PathExists(path), "validate modes before creating files");
    const auto unbufferedText = OpenText(path, "w", {.buffering_ = 0});
    Require(!unbufferedText && !PathExists(path), "reject raw text without creating files");

    OpenOptions options;
    options.buffering_     = 4;
    options.text_.newline_ = Newline::CRLF;
    auto       text        = Take(OpenText(path, "x", options));
    const auto written     = text->Write(U"\u00e9\n");
    Require(
        written.count_ == 2 && !written.error_ && !text->Close(), "encode and close a new file");
    const auto duplicate = OpenBinary(path, "xb");
    Require(
        !duplicate && duplicate.GetError() == std::errc::file_exists,
        "exclusive open preserves file");

    auto raw = Take(OpenBinary(path, "rb", {.buffering_ = 0}));
    Require(dynamic_cast<FileIO*>(raw.get()) != nullptr, "zero capacity selects raw I/O");
    Require(
        AsChars(Take(raw->ReadAll())) == "\xc3\xa9\r\n" && !raw->Close(),
        "raw file exposes encoded bytes");

    auto append = Take(OpenBinary(path, "ab+", {.buffering_ = 4}));
    Require(Take(append->Seek(0)) == 0, "allow seeking in append-update mode");
    Require(
        append->Write(AsBytes("end")).count_ == 3 && !append->Close(), "append through a buffer");
    auto code = Take(OpenCode(path));
    Require(
        AsChars(Take(code->Read())) == "\xc3\xa9\r\nend" && !code->Close(),
        "append respects the physical end");
    auto  generic = Take(Open(path));
    auto* reader  = dynamic_cast<TextIOBase*>(generic.get());
    Require(reader && Take(reader->Read()) == U"\u00e9\nend", "untyped open defaults to text");
}

/**
 * @brief Verify a borrowed wrapper leaves a raw descriptor live after close.
 * @param path Existing native path.
 * @throws std::runtime_error On a failed ownership assertion.
 */
void CheckDescriptor(const std::filesystem::path& path) {
    auto       owner = Take(FileIO::Open(path, Take(ParseMode("rb+"))));
    const auto fd    = Take(owner->GetDescriptor());
#ifdef NXR_IO_POSIX_SIGNALS
    Require((::fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0, "path descriptor is non-inheritable");
#endif
    auto borrowed = Take(OpenBinary(fd, "rb", {.buffering_ = 0, .close_descriptor_ = false}));
    Require(
        AsChars(Take(borrowed->Read(2))) == "\xc3\xa9",
        "wrapped descriptor shares its native cursor");
    Require(!borrowed->Close() && Take(owner->Tell()) == 2, "borrowed close preserves descriptor");
    Require(
        Take(owner->Truncate(4)) == 4 && Take(owner->Tell()) == 2,
        "native truncate preserves cursor");
    for (const int capacity : {0, 8}) {
        auto append =
            Take(OpenBinary(fd, "ab+", {.buffering_ = capacity, .close_descriptor_ = false}));
        Require(Take(append->Seek(0)) == 0, "seek borrowed append descriptor");
        const auto result = append->Write(AsBytes("X"));
        Require(result.count_ == 1 && !result.error_ && !append->Close(), "append one byte");
        Require(
            Take(owner->Seek(0)) == 0 && AsChars(Take(owner->ReadAll())) == "\xc3\xa9\r\nX",
            "append preserves existing bytes after seek");
        Require(Take(owner->Truncate(4)) == 4, "restore fixture length");
    }
    // Seek beyond 32 bits without extending the fixture, including on 32-bit hosts.
    constexpr std::int64_t kWideOffset = std::int64_t{1} << 33;
    Require(
        Take(owner->Seek(kWideOffset)) == kWideOffset && Take(owner->Tell()) == kWideOffset,
        "raw seek retains a full 64-bit file offset");
    const auto invalid = FileIO::FromDescriptor(-1, Take(ParseMode("rb")));
    Require(
        !invalid && invalid.GetError() == std::errc::invalid_argument,
        "reject invalid descriptors");

#ifdef NXR_IO_WINDOWS_CRT
    const int duplicate = ::_dup(fd);
#elif defined(NXR_IO_WASM_FILES)
    const int duplicate = ::open(path.c_str(), O_RDONLY);
#else
    const int duplicate = ::dup(fd);
#endif
    Require(duplicate >= 0, "duplicate a live descriptor");
    auto adopted = Take(OpenBinary(duplicate));
    Require(!adopted->Close(), "close an adopted descriptor");
    const auto closed = FileIO::FromDescriptor(duplicate, Take(ParseMode("rb")), false);
    Require(
        !closed && closed.GetError() == std::errc::bad_file_descriptor,
        "closing an adopted stream closes its native descriptor");
#ifdef NXR_IO_WINDOWS_CRT
    const auto stale = FileIO::Open(
        path, Take(ParseMode("rb")), [](const std::filesystem::path&, int) {
            return Result<int>::Success((std::numeric_limits<int>::max)());
        });
    Require(!stale && stale.GetError() == std::errc::bad_file_descriptor,
            "reject an invalid custom opener descriptor without a CRT assertion");
#endif
}

/**
 * @brief Check a real nonblocking native pipe on platforms with POSIX descriptors.
 * @throws std::runtime_error On a failed pipe assertion.
 */
void CheckPipe() {
#ifdef NXR_IO_POSIX_SIGNALS
    std::array<int, 2> descriptors{};
    Require(::pipe(descriptors.data()) == 0, "create pipe");
    auto read  = Take(FileIO::FromDescriptor(descriptors[0], Take(ParseMode("rb"))));
    auto write = Take(FileIO::FromDescriptor(descriptors[1], Take(ParseMode("wb"))));
    Require(::fcntl(descriptors[0], F_SETFL, O_NONBLOCK) == 0, "set native nonblocking mode");
    const auto unsupported = OpenBinary(descriptors[0], "rb+");
    Require(
        !unsupported && IsUnsupported(unsupported.GetError()),
        "reject buffered random access on a pipe");
    const auto blocked = read->Read(10);
    Require(
        !blocked && WouldBlock(blocked.GetError()),
        "failed wrapper leaves the native descriptor open");
    Require(!read->IsSeekable() && !read->Seek(0), "pipe cannot seek");
    const auto resized = write->Truncate(0);
    Require(!resized && IsUnsupported(resized.GetError()), "pipe cannot be truncated");
    const auto sent = write->Write(AsBytes("pipe"));
    Require(sent.count_ == 4 && !sent.error_, "write native pipe data");
    Require(AsChars(Take(read->Read(10))) == "pipe", "raw read can be short");
    Require(!write->Close() && Take(read->Read(10)).empty(), "empty native read signals EOF");

    // Exercise the default signal disposition even if the test launcher ignored SIGPIPE.
    struct sigaction action{};
    action.sa_handler = SIG_DFL;
    static_cast<void>(sigemptyset(&action.sa_mask));
    Require(::sigaction(SIGPIPE, &action, nullptr) == 0, "enable the default SIGPIPE action");
    Require(::pipe(descriptors.data()) == 0, "create a second pipe");
    auto brokenReader = Take(FileIO::FromDescriptor(descriptors[0], Take(ParseMode("rb"))));
    auto brokenWriter = Take(FileIO::FromDescriptor(descriptors[1], Take(ParseMode("wb"))));
    Require(!brokenReader->Close(), "close the receiving pipe endpoint");
    const auto broken = brokenWriter->Write(AsBytes("pipe"));
    Require(
        broken.count_ == 0 && broken.error_ == std::errc::broken_pipe,
        "a broken pipe reports EPIPE without terminating the host");
#endif
}

}  // namespace
#endif

/**
 * @brief Verify file opening, descriptor lifetime, and code hook dispatch.
 * @throws std::runtime_error On any failed filesystem assertion.
 */
void TestFiles() {
    Require(
        IsUnsupported(std::make_error_code(std::errc::function_not_supported)) &&
            IsUnsupported(std::make_error_code(std::errc::not_supported)) &&
            !IsUnsupported(std::make_error_code(std::errc::permission_denied)),
        "distinguish missing system capabilities from denied access");
#ifdef NXR_IO_GENERIC
    Require(IsCurrentSystemSupported() == SystemSupport::UNSUPPORTED, "no native file backend");
    const auto unsupported = [](const auto& result) {
        return !result && result.GetError() == std::errc::operation_not_supported;
    };
#if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__)
    const std::filesystem::path path("C:/virtual");
#else
    const std::filesystem::path path("/virtual");
#endif
    const auto mode = Take(ParseMode("rb"));
    Require(unsupported(FileIO::Open(path, mode)), "raw path open is unsupported");
    Require(unsupported(FileIO::FromDescriptor(0, mode)), "raw descriptor open is unsupported");
    Require(unsupported(Open(path)) && unsupported(Open(0)), "untyped file opens are unsupported");
    Require(unsupported(OpenBinary(path)) && unsupported(OpenBinary(0)), "no binary files");
    Require(unsupported(OpenText(path)) && unsupported(OpenText(0)), "no text files");
    Require(unsupported(OpenCode(path)), "native code files are unsupported");
    const auto invalid = OpenBinary(-1);
    Require(!invalid && invalid.GetError() == std::errc::invalid_argument, "validate descriptors");
    const auto invalidMode = Open(path, "rw");
    Require(
        !invalidMode && invalidMode.GetError() == std::errc::invalid_argument, "validate modes");
    OpenOptions options;
    options.opener_ = [](const std::filesystem::path&, int) {
        return Result<int>::Failure(std::make_error_code(std::errc::permission_denied));
    };
    Require(unsupported(OpenBinary(path, "rb", options)), "never acquire an unusable descriptor");
    auto code = Take(OpenCode(path, [](const std::filesystem::path&) {
        return Result<std::unique_ptr<BinaryIOBase>>::Success(
            std::make_unique<BytesIO>(AsBytes("virtual code")));
    }));
    Require(AsChars(Take(code->Read())) == "virtual code", "memory code hook remains available");
#else
#ifdef NXR_IO_WASM_FILES
    Require(IsCurrentSystemSupported() == SystemSupport::PARTIALLY_SUPPORTED, "host filesystem");
#else
    Require(IsCurrentSystemSupported() == SystemSupport::SUPPORTED, "native file backend");
#endif
    const TemporaryDirectory directory;
    const auto               path = ChildPath(directory.GetPath(), kFileName);
    CheckPath(path);
    CheckDescriptor(path);
    CheckPipe();
    Require(!OpenCode("relative", OpenCodeFixture), "open-code requires an absolute path");
    auto code = Take(OpenCode(ChildPath(directory.GetPath(), "virtual"), OpenCodeFixture));
    Require(
        AsChars(Take(code->Read())) == "virtual code", "return virtual code supplied by the hook");
    const auto denied = OpenCode(ChildPath(directory.GetPath(), "denied"), OpenCodeFixture);
    Require(!denied && denied.GetError() == std::errc::permission_denied, "preserve hook failure");
#endif
}

}  // namespace XOS::IO::Test
