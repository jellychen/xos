/**
 * @file installation.cc
 * @brief Enrolls an installation in private application storage on POSIX and WASI.
 */

#include "../../identity.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__wasi__)
#include <wasi/api.h>
#endif

namespace XOS::HardwareCode {
namespace {

/**
 * @brief Reads exactly one token, rejecting truncated or extended files.
 * @param path Private token file owned by the current user.
 * @return Existing seed or no value on access, ownership or format error.
 */
[[nodiscard]] std::optional<Identifier> Load(const char* path) noexcept {
    /*
     * Avoid following a final symlink or blocking on a substituted pipe.
     */
    const int file = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (file < 0) {
        return {};
    }

    /*
     * WASI limits access through preopened directory capabilities instead of UIDs.
     */
    struct stat info{};
    Identifier  seed{};
    const bool  valid = fstat(file, &info) == 0 && S_ISREG(info.st_mode) && info.st_size == 16 &&
#if !defined(__wasi__)
                       info.st_uid == geteuid() && (info.st_mode & 077) == 0 &&
#endif
                       read(file, seed.data(), seed.size()) == 16;
    close(file);
    if (!valid) {
        return {};
    }
    return seed;
}

/**
 * @brief Fills a token exclusively from system entropy.
 * @param seed Destination valid only on success.
 * @return True when all bytes came from the operating system.
 */
[[nodiscard]] bool Generate(Identifier& seed) noexcept {
#if defined(__wasi__)
    return __wasi_random_get(seed.data(), seed.size()) == 0;
#else
    /*
     * Never replace missing entropy with the clock or process ID.
     */
    const int source = open("/dev/urandom", O_RDONLY);
    if (source < 0) {
        return false;
    }

    /*
     * Short reads fail safely before any file is created.
     */
    const auto count = read(source, seed.data(), seed.size());
    close(source);
    return count == 16;
#endif
}
}

/**
 * @brief Uses an exclusive create so concurrent starts never overwrite an existing token.
 * @param product Stable application namespace.
 * @param hash Borrowed digest provider.
 * @return Persistent installation digest or no value on storage or entropy failure.
 */
std::optional<Code> Read(std::string_view product, Hash& hash) noexcept {
    /*
     * The host can select its private data directory before the first request.
     */
    const char* directory = std::getenv("XOS_HARDWARE_CODE_DIR");
    if (!directory) {
#if defined(__wasi__)
        directory = ".";
#elif defined(XOS_HARDWARE_CODE_HARMONY)
        directory = "/data/storage/el2/base/files";
#else
        directory = std::getenv("HOME");
#endif
    }
    if (!directory || !*directory) {
        return {};
    }

    /*
     * Reject truncated paths so distinct private directories cannot alias.
     */
    char      path[4096];
    const int length = std::snprintf(path, sizeof(path), "%s/.xos-install-v1", directory);
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(path)) {
        return {};
    }
    if (const auto seed = Load(path)) {
        return Detail::FromInstallation(product, *seed, hash);
    }

    /*
     * Exclusive creation also protects corrupt files from silent rotation.
     */
    Identifier fresh{};
    if (!Generate(fresh)) {
        return {};
    }

    /*
     * Another process may have won the enrollment race. Read its complete value or retry later.
     */
    const int file = open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (file < 0) {
        if (errno == EEXIST) {
            if (const auto seed = Load(path)) {
                return Detail::FromInstallation(product, *seed, hash);
            }
        }
        return {};
    }

    /*
     * Publish only after the system has accepted the complete token.
     */
    const bool saved = write(file, fresh.data(), fresh.size()) == 16 && fsync(file) == 0;
    if (close(file) != 0 || !saved) {
        unlink(path);
        return {};
    }
    return Detail::FromInstallation(product, fresh, hash);
}
}
