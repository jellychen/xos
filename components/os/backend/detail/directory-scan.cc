/**
 * @file directory-scan.cc
 * @brief Implements directory scans through the native filesystem or C runtime.
 */

#include "../../filesystem.h"
#include "native-path.h"

#ifdef NXR_OS_HAS_LIBC_DIRECTORY_SCAN
#include <dirent.h>
#endif

namespace XOS::OS {

/**
 * @brief Owns native directory iteration state until the scan ends.
 */
struct DirectoryScan::State {
#ifdef NXR_OS_HAS_LIBC_DIRECTORY_SCAN
    /**
     * @brief Open directory handle and its original lookup path.
     */
    std::unique_ptr<DIR, decltype(&::closedir)> cursor_{nullptr, &::closedir};
    std::string                                 path_;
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

#ifdef NXR_OS_HAS_LIBC_DIRECTORY_SCAN
    for (;;) {
        errno             = 0;
        const auto* entry = ::readdir(state_->cursor_.get());
        if (!entry) {
            const int error = errno;
            state_.reset();
            return error ? Return::Failure(std::error_code(error, std::generic_category()))
                         : Return::Success(std::nullopt);
        }
        const std::string_view name(entry->d_name);
        if (name != "." && name != "..") {
            return Return::Success(XOS::Common::Path::Detail::MakeNative(
                XOS::Common::Path::Join(state_->path_, name)));
        }
    }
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
#ifdef NXR_OS_HAS_LIBC_DIRECTORY_SCAN
    auto state   = std::make_unique<DirectoryScan::State>();
    state->path_ = XOS::Common::Path::Detail::Text(path).Get();
    if (state->path_.find('\0') != std::string::npos) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    state->cursor_.reset(::opendir(state->path_.c_str()));
    if (!state->cursor_) {
        return Return::Failure(Detail::ErrnoError());
    }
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
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
#endif
        auto scan = ScanDir(path);
        if (!scan) {
            return Return::Failure(scan.GetError());
        }
        std::vector<std::string> names;
        for (;;) {
            const auto entry = scan.GetValue().Next();
            if (!entry) {
                return Return::Failure(entry.GetError());
            }
            if (!entry.GetValue()) {
                return Return::Success(std::move(names));
            }
            const auto text = XOS::Common::Path::Detail::EncodeNative(*entry.GetValue());
            names.push_back(XOS::Common::Path::BaseName(text));
        }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    } catch (const std::system_error& error) {
        return Return::Failure(error.code());
    }
#endif
}

}  // namespace XOS::OS
