/**
 * @file tree.cc
 * @brief Copies, moves and removes directory trees under explicit link policies.
 */

#include "shutil.h"
#include "detail.h"
#include "../util.h"
#include "../../functional/scope-exit.h"
#include "../../path/detail.h"
#include "../../thread/scoped-blocking-call.h"

#include <algorithm>

namespace XOS::Common::Shutil {
namespace {

using namespace Detail;
namespace Fs = std::filesystem;

/**
 * @brief Check whether an existing destination ancestor aliases the source directory.
 * @param root Native identity of the source directory.
 * @param destination Proposed output path.
 * @return Empty code for disjoint paths or an error for nested copies or inaccessible ancestors.
 */
std::error_code CheckSeparate(const Path::FileStat& root, const NativePath& destination) {
    std::error_code error;
    auto            current = Fs::absolute(destination, error);
    if (error) {
        return error;
    }
    while (!current.empty()) {
        const auto info = Path::Stat(current);
        if (info && Path::SameStat(root, info.GetValue())) {
            return Error(std::errc::invalid_argument);
        }
        if (!info && info.GetError() != std::errc::no_such_file_or_directory &&
            info.GetError() != std::errc::not_a_directory) {
            return info.GetError();
        }
        auto parent = current.parent_path();
        if (parent == current) {
            break;
        }
        current = std::move(parent);
    }
    return {};
}

/**
 * @brief Copy one directory and its selected descendants.
 * @param from Existing directory.
 * @param to Output directory.
 * @param options Borrowed tree settings.
 * @param ancestors Identity stack for link cycle detection.
 * @return Empty code on success or the first failing operation.
 */
std::error_code CopyDirectory(
    const NativePath&            from,
    const NativePath&            to,
    const TreeOptions&           options,
    std::vector<Path::FileStat>& ancestors) {
    const auto identity = Path::Stat(from);
    if (!identity) {
        return identity.GetError();
    }
    if (ancestors.size() == 256 ||
        std::any_of(ancestors.begin(), ancestors.end(), [&identity](const Path::FileStat& value) {
            return Path::SameStat(value, identity.GetValue());
        })) {
        return Error(std::errc::too_many_symbolic_link_levels);
    }
    ancestors.push_back(identity.GetValue());
    const ScopeExit        leave([&ancestors]() noexcept { ancestors.pop_back(); });
    std::error_code        error;
    Fs::directory_iterator entries(from, error);
    if (error) {
        return error;
    }
    std::vector<NativePath> ignored;
    if (options.ignore_) {
        std::vector<NativePath> names;
        auto                    scan = entries;
        for (; scan != Fs::directory_iterator(); scan.increment(error)) {
            if (error) {
                return error;
            }
            names.push_back(scan->path().filename());
        }
        if (error) {
            return error;
        }
        ignored = options.ignore_(from, names);
        entries = Fs::directory_iterator(from, error);
        if (error) {
            return error;
        }
    }
    const bool created = Fs::create_directories(to, error);
    if (error) {
        return error;
    }
    if (!created && !options.dirs_exist_ok_) {
        return Error(std::errc::file_exists);
    }

    for (; entries != Fs::directory_iterator(); entries.increment(error)) {
        if (error) {
            return error;
        }
        const auto& source = entries->path();
        const auto  name   = source.filename();
        if (std::find(ignored.begin(), ignored.end(), name) != ignored.end()) {
            continue;
        }
        const auto target = to / name;
        const bool link   = Path::IsLink(source) || Path::IsJunction(source);
        if (link && options.symlinks_) {
            Fs::copy_symlink(source, target, error);
            if (!error) {
                error = CopyStat(source, target, false);
            }
        } else {
            const auto status = entries->status(error);
            if (link && options.ignore_dangling_symlinks_ &&
                (error == std::errc::no_such_file_or_directory ||
                 status.type() == Fs::file_type::not_found)) {
                error.clear();
                continue;
            }
            if (!error) {
                if (Fs::is_directory(status)) {
                    if (link) {
                        const auto identity = Path::Stat(source);
                        if (!identity) {
                            return identity.GetError();
                        }
                        if (const auto nested = CheckSeparate(identity.GetValue(), target)) {
                            return nested;
                        }
                    }
                    error = CopyDirectory(source, target, options, ancestors);
                } else {
                    const auto copy = options.copy_function_
                                          ? options.copy_function_(source, target)
                                          : Copy2(source, target);
                    if (!copy) {
                        error = copy.GetError();
                    }
                }
            }
        }
        if (error) {
            return error;
        }
    }
    // Set timestamps after all child creates have completed.
    return error ? error : CopyStat(from, to);
}

/**
 * @brief Remove redundant trailing separators before testing for a link.
 * @param path Path to trim in place.
 */
void TrimTrailingSeparators(NativePath& path) {
    while (!path.empty() && !path.has_filename()) {
        auto parent = path.parent_path();
        if (parent == path) {
            break;
        }
        path = std::move(parent);
    }
}

}  // namespace

/**
 * @brief Copy a directory tree using name filtering, cycle detection and native metadata.
 * @param source Source directory.
 * @param destination Exact output directory.
 * @param options Borrowed tree options.
 * @return Output path or an error.
 */
FileResult CopyTree(Path::PathView source, Path::PathView destination, const TreeOptions& options) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  sourceStorage;
        NativePath  targetStorage;
        const auto& from = Path::Detail::BorrowNative(source, sourceStorage);
        const auto& to   = Path::Detail::BorrowNative(destination, targetStorage);
        if (!IsValidFilePath(from) || !IsValidFilePath(to)) {
            return FileResult::Failure(Error(std::errc::invalid_argument));
        }
        const auto root = Path::Stat(from);
        if (!root) {
            return FileResult::Failure(root.GetError());
        }
        if (const auto unsafe = CheckSeparate(root.GetValue(), to)) {
            return FileResult::Failure(unsafe);
        }
        std::vector<Path::FileStat> ancestors;
        const auto                  error = CopyDirectory(from, to, options, ancestors);
        return error ? FileResult::Failure(error) : FileResult::Success(to);
    } catch (const Fs::filesystem_error& error) {
        return FileResult::Failure(error.code());
    }
}

/**
 * @brief Remove the named directory tree and reject a symlink root.
 * @param path Directory to remove.
 * @param ignoreErrors Suppress filesystem errors.
 * @return Empty code or a filesystem error.
 */
std::error_code RmTree(Path::PathView path, bool ignoreErrors) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    std::error_code          error;
    try {
        NativePath  native;
        const auto& borrowed = Path::Detail::BorrowNative(path, native);
        if (&borrowed != &native) {
            native = borrowed;
        }
        TrimTrailingSeparators(native);
        if (!IsValidFilePath(native) || native == native.root_path() || native.filename() == "." ||
            native.filename() == "..") {
            error = Error(std::errc::invalid_argument);
        } else {
            const auto status = Fs::symlink_status(native, error);
            if (!error && !Fs::is_directory(status)) {
                error = Error(
                    Fs::exists(status) ? std::errc::not_a_directory
                                       : std::errc::no_such_file_or_directory);
            } else if (!error && Path::IsJunction(native)) {
                error = Error(std::errc::not_a_directory);
            } else if (!error) {
                Fs::remove_all(native, error);
            }
        }
    } catch (const Fs::filesystem_error& failure) {
        error = failure.code();
    }
    return ignoreErrors ? std::error_code{} : error;
}

/**
 * @brief Prefer native rename and perform a copy followed by removal across volumes.
 * @param source File, directory or link.
 * @param destination Exact target or directory.
 * @param copyFunction Optional override for cross-device file copies.
 * @return Destination or a filesystem error.
 */
FileResult
Move(Path::PathView source, Path::PathView destination, const CopyCallback& copyFunction) {
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    try {
        NativePath  sourceStorage;
        NativePath  targetStorage;
        const auto& from = Path::Detail::BorrowNative(source, sourceStorage);
        const auto& to   = Path::Detail::BorrowNative(destination, targetStorage);
        if (!IsValidFilePath(from) || !IsValidFilePath(to)) {
            return FileResult::Failure(Error(std::errc::invalid_argument));
        }
        auto target = to;
        if (Path::IsDir(to)) {
            const auto same = Path::SameFile(from, to);
            if (same && same.GetValue() && !Path::IsLink(from)) {
                return FileResult::Success(to);
            }
            auto name = from;
            TrimTrailingSeparators(name);
            target /= name.filename();
            if (target == to || Path::LExists(target)) {
                return FileResult::Failure(Error(std::errc::file_exists));
            }
        }
        std::error_code error;
        Fs::rename(from, target, error);
        if (!error) {
            return FileResult::Success(std::move(target));
        }
        if (error != std::errc::cross_device_link) {
            return FileResult::Failure(error);
        }

        const bool link = Path::IsLink(from) || Path::IsJunction(from);
        if (!link && Path::IsDir(from)) {
            TreeOptions options;
            options.symlinks_      = true;
            options.copy_function_ = copyFunction;
            const auto copied      = CopyTree(from, target, options);
            if (!copied) {
                return copied;
            }
            error = RmTree(from);
        } else {
            error.clear();
            if (link) {
                Fs::copy_symlink(from, target, error);
            } else {
                const auto copied = copyFunction ? copyFunction(from, target) : Copy2(from, target);
                if (!copied) {
                    return copied;
                }
            }
            if (!error) {
                Fs::remove(from, error);
            }
        }
        return error ? FileResult::Failure(error) : FileResult::Success(std::move(target));
    } catch (const Fs::filesystem_error& error) {
        return FileResult::Failure(error.code());
    }
}

}  // namespace XOS::Common::Shutil
