/**
 * @file directory-scan.cc
 * @brief Implements directory scans through the native filesystem or C runtime.
 */

#include "../../filesystem.h"
#include "native-path.h"

#if defined(NXR_OS_HAS_LIBC_DIRECTORY_SCAN) || defined(NXR_OS_HAS_POSIX)
#include <dirent.h>
#endif

namespace XOS::OS {

#if defined(NXR_OS_HAS_LIBC_DIRECTORY_SCAN) || defined(NXR_OS_HAS_POSIX)
namespace {

using DirectoryStream = std::unique_ptr<DIR, decltype(&::closedir)>;

/**
 * @brief Open a validated native directory, retaining ownership through iteration errors.
 * @param native Native directory path.
 * @return Owning directory stream or an error.
 */
Result<DirectoryStream> OpenDirectory(const std::filesystem::path& native) {
    if (native.empty() || native.native().find('\0') != std::string::npos) {
        return Result<DirectoryStream>::Failure(
            std::make_error_code(
                native.empty() ? std::errc::no_such_file_or_directory
                               : std::errc::invalid_argument));
    }
    DIR* stream;
    do {
        stream = ::opendir(native.c_str());
    } while (!stream && errno == EINTR);
    return stream ? Result<DirectoryStream>::Success(DirectoryStream(stream, &::closedir))
                  : Result<DirectoryStream>::Failure(Detail::ErrnoError());
}

/**
 * @brief Advance past dot entries and interrupted reads, preserving native filename bytes.
 * @param stream Open directory stream.
 * @return Name borrowed until the next read, an empty view at EOF, or a native error.
 */
Result<std::string_view> ReadName(DIR* stream) {
    for (;;) {
        errno             = 0;
        const auto* entry = ::readdir(stream);
        if (entry) {
            const std::string_view name(entry->d_name);
            if (name != "." && name != "..") {
                return Result<std::string_view>::Success(name);
            }
        } else if (errno != EINTR) {
            return errno ? Result<std::string_view>::Failure(Detail::ErrnoError())
                         : Result<std::string_view>::Success(std::string_view{});
        }
    }
}

}  // namespace
#endif

/**
 * @brief Owns native directory iteration state until the scan ends.
 */
struct DirectoryScan::State {
#if defined(NXR_OS_HAS_LIBC_DIRECTORY_SCAN) || defined(NXR_OS_HAS_POSIX)
    /**
     * @brief Open directory handle and its original lookup path.
     */
    DirectoryStream       cursor_;
    std::filesystem::path path_;
#elif defined(NXR_OS_HAS_NATIVE)
    /**
     * @brief Native filesystem cursor. The next read advances it after a previous delivery.
     */
    std::filesystem::directory_iterator cursor_;
    bool                                advance_ = false;
#endif
};

/**
 * @brief Take ownership of another scan.
 * @param other Owner to move from.
 */
DirectoryScan::DirectoryScan(DirectoryScan&& other) noexcept = default;

/**
 * @brief Release the current cursor and take ownership of another scan.
 * @param other Owner to move from.
 * @return This scan.
 */
DirectoryScan& DirectoryScan::operator=(DirectoryScan&& other) noexcept = default;

/**
 * @brief Release the directory cursor.
 */
DirectoryScan::~DirectoryScan() = default;

/**
 * @brief Adopt native scan state.
 * @param state Cursor and associated state.
 */
DirectoryScan::DirectoryScan(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {
}

/**
 * @brief Read the next entry while preserving native failure conditions.
 * @return Owned entry path, empty at end of scan, or an error.
 */
Result<std::optional<std::filesystem::path>> DirectoryScan::Next() {
    using Return = Result<std::optional<std::filesystem::path>>;
    if (!state_) {
        return Return::Success(std::nullopt);
    }

#if defined(NXR_OS_HAS_LIBC_DIRECTORY_SCAN) || defined(NXR_OS_HAS_POSIX)
    const auto name = ReadName(state_->cursor_.get());
    if (!name || name.GetValue().empty()) {
        state_.reset();
        return name ? Return::Success(std::nullopt) : Return::Failure(name.GetError());
    }
    return Return::Success(
        XOS::Common::Path::Detail::MakeNative(
            XOS::Common::Path::Join(state_->path_, name.GetValue())));
#elif defined(NXR_OS_HAS_NATIVE)
    if (state_->advance_) {
        std::error_code error;
        state_->cursor_.increment(error);
        if (error) {
            state_.reset();
            return Return::Failure(error);
        }
    }
    if (state_->cursor_ == std::filesystem::directory_iterator{}) {
        state_.reset();
        return Return::Success(std::nullopt);
    }
    auto entry       = state_->cursor_->path();
    state_->advance_ = true;
    return Return::Success(std::move(entry));
#else
    return Detail::Unsupported<std::optional<std::filesystem::path>>();
#endif
}

/**
 * @brief Start a directory scan on the selected backend.
 * @param path Borrowed directory path.
 * @return Owned scan or a native error.
 */
Result<DirectoryScan> ScanDir([[maybe_unused]] XOS::Common::Path::PathView path) {
    using Return = Result<DirectoryScan>;
#if defined(NXR_OS_HAS_LIBC_DIRECTORY_SCAN) || defined(NXR_OS_HAS_POSIX)
    auto native =
        path.GetNativePath() ? *path.GetNativePath() : std::filesystem::path(path.GetText());
    auto stream = OpenDirectory(native);
    if (!stream) {
        return Return::Failure(stream.GetError());
    }
    auto state = std::make_unique<DirectoryScan::State>(
        DirectoryScan::State{std::move(stream).GetValue(), std::move(native)});
    return Return::Success(DirectoryScan(std::move(state)));
#elif defined(NXR_OS_HAS_NATIVE)
    return Detail::WithPath<DirectoryScan>(path, [](const auto& native) {
        auto            state = std::make_unique<DirectoryScan::State>();
        std::error_code error;
        state->cursor_ = std::filesystem::directory_iterator(native, error);
        return error ? Return::Failure(error) : Return::Success(DirectoryScan(std::move(state)));
    });
#else
    return Detail::Unsupported<DirectoryScan>();
#endif
}

/**
 * @brief List the native names in a directory.
 * @param path Borrowed directory path.
 * @return Owned base names in enumeration order or a native error.
 */
Result<std::vector<std::string>> ListDir(XOS::Common::Path::PathView path) {
    using Return = Result<std::vector<std::string>>;
#if defined(NXR_OS_HAS_LIBC_DIRECTORY_SCAN) || defined(NXR_OS_HAS_POSIX)
    std::filesystem::path scratch;
    auto stream = OpenDirectory(XOS::Common::Path::Detail::BorrowNative(path, scratch));
    if (!stream) {
        return Return::Failure(stream.GetError());
    }
    std::vector<std::string> names;
    for (;;) {
        const auto name = ReadName(stream.GetValue().get());
        if (!name || name.GetValue().empty()) {
            return name ? Return::Success(std::move(names)) : Return::Failure(name.GetError());
        }
        names.emplace_back(name.GetValue());
    }
#elif defined(NXR_OS_HAS_NATIVE)
    return Detail::WithPath<std::vector<std::string>>(path, [](const auto& native) {
        std::vector<std::string> names;
        std::error_code          error;
        for (std::filesystem::directory_iterator cursor(native, error), end;
             !error && cursor != end;
             cursor.increment(error)) {
            names.push_back(XOS::Common::Path::Detail::EncodeNative(cursor->path().filename()));
        }
        return error ? Return::Failure(error) : Return::Success(std::move(names));
    });
#else
    static_cast<void>(path);
    return Detail::Unsupported<std::vector<std::string>>();
#endif
}

}  // namespace XOS::OS
