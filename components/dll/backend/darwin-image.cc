/**
 * @file darwin-image.cc
 * @brief Pins the source file across Darwin library loads and export enumeration.
 */

#include "darwin-image.h"
#include "platform.h"

#include <cstdlib>

#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

namespace XOS::Dll::Detail {

namespace {

/**
 * @brief Compare file identity and metadata relevant to the contents.
 * @param first Original file status.
 * @param second Current file status from a path or descriptor.
 * @return True for matching file identity, size and modification time.
 */
bool SameFile(const struct stat& first, const struct stat& second) noexcept {
    // Comparing ctime would also invalidate atomic renames or removal of a directory entry.
    return first.st_dev == second.st_dev && first.st_ino == second.st_ino &&
           first.st_size == second.st_size &&
           first.st_mtimespec.tv_sec == second.st_mtimespec.tv_sec &&
           first.st_mtimespec.tv_nsec == second.st_mtimespec.tv_nsec;
}

}  // namespace

/**
 * @brief Check for loader path overrides that can redirect absolute dlopen paths.
 * @return True when the environment supplies an alternate library lookup path or suffix.
 */
bool HasDyldPathOverrides() noexcept {
    constexpr const char* kOverrides[]{
        "DYLD_LIBRARY_PATH",
        "DYLD_FRAMEWORK_PATH",
        "DYLD_VERSIONED_LIBRARY_PATH",
        "DYLD_VERSIONED_FRAMEWORK_PATH",
        "DYLD_FALLBACK_LIBRARY_PATH",
        "DYLD_FALLBACK_FRAMEWORK_PATH",
        "DYLD_IMAGE_SUFFIX",
        "DYLD_ROOT_PATH",
    };
    // The public dlopen handle cannot identify the file chosen after a search override.
    for (const char* name : kOverrides) {
        if (const char* value = std::getenv(name); value && *value) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Drop dyld ownership and then release the associated inspection descriptor.
 */
DarwinImage::~DarwinImage() {
    if (handle_) {
        dlclose(handle_);
    }
    ReleaseFile();
}

/**
 * @brief Pin only regular files whose path can be associated with the loader request.
 * @param path Absolute library path used by dlopen.
 */
void DarwinImage::CaptureFile(const std::filesystem::path& path) noexcept {
    if (HasDyldPathOverrides()) {
        return;
    }
    // Nonblocking open prevents an unexpected FIFO from blocking metadata capture.
    file_ = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (file_ >= 0 && (fstat(file_, &original_) != 0 || !S_ISREG(original_.st_mode))) {
        ReleaseFile();
    }
}

/**
 * @brief Confirm that the requested path still identifies the captured file after dlopen.
 * @param path Absolute library path used by dlopen.
 */
void DarwinImage::ConfirmFile(const std::filesystem::path& path) noexcept {
    struct stat current{};
    if (file_ >= 0 && (stat(path.c_str(), &current) != 0 || !SameFile(original_, current))) {
        ReleaseFile();
    }
}

/**
 * @brief Verify that the descriptor still names unchanged backing bytes.
 * @return True when the descriptor can be used for export inspection.
 */
bool DarwinImage::HasUnmodifiedFile() const noexcept {
    struct stat current{};
    return file_ >= 0 && fstat(file_, &current) == 0 && SameFile(original_, current);
}

/**
 * @brief Check the pinned descriptor before reusing previously read metadata.
 * @param handle Borrowed non-null Darwin image.
 * @return Success or a diagnostic when its backing file changed.
 */
Result<void> ValidateCachedExports(void* handle) {
    if (!static_cast<const DarwinImage*>(handle)->HasUnmodifiedFile()) {
        return Result<void>::Failure("Mach-O file changed after loading");
    }
    return Result<void>::Success();
}

/**
 * @brief Release owned metadata state while keeping the dyld handle intact.
 */
void DarwinImage::ReleaseFile() noexcept {
    if (file_ >= 0) {
        close(file_);
        file_ = -1;
    }
}

}  // namespace XOS::Dll::Detail
