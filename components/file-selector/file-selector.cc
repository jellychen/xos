/**
 * @file file-selector.cc
 * @brief Validates dialog settings and enforces the same selection rules on every backend.
 */

#include "file-selector.h"
#include "platform/native.h"
#include "../../common/strings/utf8.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace XOS::FileSelector {
namespace {

/**
 * @brief Fold only ASCII letters without changing the process locale.
 * @param value Native code unit, possibly outside ASCII.
 * @return Lowercase ASCII or the unchanged code unit.
 */
constexpr auto Fold(int value) noexcept {
    return value >= 'A' && value <= 'Z' ? value + ('a' - 'A') : value;
}

/**
 * @brief Reject empty segments, separators and native glob or filter-list operators.
 * @param extension One borrowed user filter.
 * @return True for one or more nonempty portable suffix segments.
 */
bool IsExtension(const std::string& extension) noexcept {
    /*
     * Dots delimit compound suffixes. A leading, trailing or repeated dot leaves an empty part.
     */
    bool empty = true;
    for (const char unit : Detail::Suffix(extension)) {
        if (unit == '.' && !empty) {
            empty = true;
        } else if (
            (Fold(unit) >= 'a' && Fold(unit) <= 'z') || (unit >= '0' && unit <= '9') ||
            unit == '_' || unit == '-' || unit == '+') {
            empty = false;
        } else {
            return false;
        }
    }
    return !empty;
}

/**
 * @brief Prevent path truncation at native string boundaries.
 * @param path Borrowed starting directory or returned path.
 * @return True for an absolute, NUL-free path.
 */
bool IsPath(const std::filesystem::path& path) noexcept {
    return path.is_absolute() && path.native().find(std::filesystem::path::value_type{}) ==
                                     std::filesystem::path::string_type::npos;
}

/**
 * @brief Validate all input before allocating native resources or opening a window.
 * @param mode Requested item type and count.
 * @param options Borrowed portable settings.
 * @return True if these settings can be passed to any implementation.
 */
bool IsValid(Mode mode, const Options& options) noexcept {
    if (options.title_.find('\0') != std::string::npos || !Common::IsValidUtf8(options.title_) ||
        (!options.initial_directory_.empty() && !IsPath(options.initial_directory_))) {
        return false;
    }

    /*
     * Folder dialogs cannot apply a file filter. Reject unknown modes before dispatch as well.
     */
    switch (mode) {
    case Mode::FOLDER: return options.extensions_.empty();
    case Mode::FILE:
    case Mode::FILES:
        return std::all_of(options.extensions_.begin(), options.extensions_.end(), IsExtension);
    }
    return false;
}

/**
 * @brief Enforce cardinality and exact suffixes even when a picker allows typed filenames.
 * @param mode Validated item type and count.
 * @param extensions Borrowed file filters.
 * @param selection Native result transferred without copying its paths.
 * @return Entire selection or a single error. Never release a partial batch.
 */
Selection Check(Mode mode, const std::vector<std::string>& extensions, Selection&& selection) {
    if (!selection) {
        return std::move(selection);
    }

    /*
     * A cancelled dialog must report cancellation explicitly. Empty success is a backend error.
     */
    const auto& paths = selection.GetValue();
    if (paths.empty() || (mode != Mode::FILES && paths.size() != 1)) {
        return Detail::Fail(std::errc::io_error);
    }

    /*
     * Inspect the final component in place. Directory names must never satisfy a file filter.
     */
    for (const auto& path : paths) {
        if (!IsPath(path)) {
            return Detail::Fail(std::errc::io_error);
        }
        if (mode == Mode::FOLDER) {
            continue;
        }

        /*
         * A trailing separator, "." or ".." denotes a directory even without a filter.
         * Inspect native code units so no path conversion or filesystem access is needed.
         */
        const std::basic_string_view<std::filesystem::path::value_type> native(path.native());
#ifdef _WIN32
        const auto name = native.substr(native.find_last_of(L"/\\") + 1);
#else
        const auto name = native.substr(native.rfind('/') + 1);
#endif
        if (!path.has_filename() ||
            (name.size() <= 2 && name.find_first_not_of('.') == name.npos)) {
            return Detail::Fail(std::errc::io_error);
        }
        if (!Detail::Matches(name, extensions)) {
            return Detail::Fail(std::errc::invalid_argument);
        }
    }
    return std::move(selection);
}

/**
 * @brief Run one validated desktop request on the calling UI thread.
 * @param mode Requested item type and count.
 * @param options Settings borrowed through dismissal.
 * @return Checked selection or the first validation or backend error.
 * @throws std::bad_alloc If the picker cannot allocate storage.
 */
Selection Select(Mode mode, const Options& options) {
    if (!IsValid(mode, options)) {
        return Detail::Fail(std::errc::invalid_argument);
    }
    return Check(mode, options.extensions_, Detail::SelectNative(mode, options));
}

/**
 * @brief Extract a single path after cardinality validation.
 * @param selection Checked single-item result transferred by the caller.
 * @return Moved path or the original error.
 */
PathResult Single(Selection&& selection) {
    if (!selection) {
        return PathResult::Failure(selection.GetError());
    }
    return PathResult::Success(std::move(selection.GetValue().front()));
}

}

/**
 * @brief Remove only the optional prefix, leaving invalid characters for validation.
 * @param extension Borrowed extension or simple wildcard.
 * @return Borrowed suffix body.
 */
std::string_view Detail::Suffix(std::string_view extension) noexcept {
    if (extension.starts_with("*.")) {
        return extension.substr(2);
    }
    return extension.starts_with('.') ? extension.substr(1) : extension;
}

/**
 * @brief Compare native filename tails directly without conversion or allocation.
 * @param name Borrowed filename component.
 * @param extensions Validated suffix alternatives.
 * @return True on the first full match or when filtering is disabled.
 */
bool Detail::Matches(
    std::basic_string_view<std::filesystem::path::value_type> name,
    const std::vector<std::string>&                           extensions) noexcept {
    for (const auto& extension : extensions) {
        /*
         * Require a stem and a literal dot. A hidden file named ".png" has no extension.
         */
        const auto suffix = Suffix(extension);
        if (name.size() > suffix.size() + 1 && name[name.size() - suffix.size() - 1] == '.' &&
            std::equal(suffix.rbegin(), suffix.rend(), name.rbegin(), [](char expected, auto unit) {
                return Fold(expected) == Fold(unit);
            })) {
            return true;
        }
    }
    return extensions.empty();
}

/**
 * @brief Pick one existing file on the desktop UI thread.
 * @param options Settings borrowed until dismissal.
 * @return The chosen path or the picker error.
 * @throws std::bad_alloc If the picker cannot allocate storage.
 */
PathResult SelectFile(const Options& options) {
    return Single(Select(Mode::FILE, options));
}

/**
 * @brief Pick one or more existing files on the desktop UI thread.
 * @param options Settings borrowed until dismissal.
 * @return Owned paths in native order or the picker error.
 * @throws std::bad_alloc If the picker cannot allocate storage.
 */
Selection SelectFiles(const Options& options) {
    return Select(Mode::FILES, options);
}

/**
 * @brief Pick one existing directory on the desktop UI thread.
 * @param options Settings borrowed until dismissal.
 * @return The chosen directory or the picker error.
 * @throws std::bad_alloc If the picker cannot allocate storage.
 */
PathResult SelectFolder(const Options& options) {
    return Single(Select(Mode::FOLDER, options));
}

/**
 * @brief Dispatch to a per-request host, a document delegate or the desktop modal picker.
 * @param mode Requested item type and count.
 * @param options Settings borrowed during submission.
 * @param complete Receiver transferred to the active request.
 * @param host Optional adapter borrowed during submission.
 * @throws std::bad_alloc If the picker cannot allocate storage.
 * @throws Any exception from the application adapter.
 */
void Present(Mode mode, const Options& options, Completion complete, const Host& host) {
    if (!complete) {
        return;
    }
#if !defined(XOS_FILE_SELECTOR_UIKIT)
    /*
     * Modal selection needs no retained request state.
     */
    if (!host) {
        complete(Select(mode, options));
        return;
    }
#endif
    if (!IsValid(mode, options)) {
        complete(Detail::Fail(std::errc::invalid_argument));
        return;
    }

    /*
     * Copies of the host callback share one receiver. Consume it before invoking user code
     * so a second UI event or a reentrant dismissal cannot deliver the same request twice.
     */
    auto receiver = std::make_shared<Completion>(std::move(complete));
    Completion checked = [mode, extensions = options.extensions_, receiver](Selection selection) {
        if (auto done = std::exchange(*receiver, {})) {
            done(Check(mode, extensions, std::move(selection)));
        }
    };
    if (host) {
        host(mode, options, std::move(checked));
        return;
    }
#if defined(XOS_FILE_SELECTOR_UIKIT)
    Detail::PresentNative(mode, options, std::move(checked));
#endif
}

}
