/**
 * @file enumerator.cc
 * @brief Applies portable filtering and error handling to a streaming directory traversal.
 */

#include "enumerator.h"
#include "native-directory.h"
#include "util.h"
#include "../thread/scoped-blocking-call.h"

#include <utility>
#include <vector>

namespace XOS::Common {
namespace {

/**
 * @brief Owns the stream and display path for a directory on the traversal stack.
 */
class Frame final {
public:

    /**
     * @brief Directory handle used for reading and relative descendant opens.
     */
    Detail::NativeDirectory directory_;

    /**
     * @brief Path used to spell returned entries, independent of native handle resolution.
     */
    std::filesystem::path path_;

    /**
     * @brief Open the current entry before the next native read.
     */
    bool descend_ = false;
};

/**
 * @brief Report a single entry or clean completion without a sentinel path.
 */
using NextEntry = Result<std::optional<FileEntry>, std::error_code>;

/**
 * @brief Check that options express a supported single-name search.
 * @param options Values supplied by the caller.
 * @return True when traversal and result filters are coherent.
 */
bool ValidOptions(const FileEnumerationOptions& options) noexcept {
    const auto& pattern      = options.pattern_;
    const bool  validPattern = pattern.find(std::filesystem::path::value_type{}) == pattern.npos &&
#ifdef _WIN32
                              pattern.find_first_of(L"\\/:") == pattern.npos;
#else
                              pattern.find('/') == pattern.npos;
#endif
    const auto types = static_cast<unsigned>(options.types_);
    return validPattern && types != 0 && types <= static_cast<unsigned>(FileEntryType::ALL) &&
           (!options.names_only_ ||
            (!options.recursive_ && options.types_ == FileEntryType::ALL)) &&
           (!options.include_parent_ || !options.recursive_) &&
           (options.folder_search_ == FileEnumerationOptions::FolderSearch::ALL ||
            options.folder_search_ == FileEnumerationOptions::FolderSearch::MATCH_ONLY) &&
           (options.error_policy_ == FileEnumerationOptions::ErrorPolicy::SKIP ||
            options.error_policy_ == FileEnumerationOptions::ErrorPolicy::STOP);
}

}  // namespace

/**
 * @brief Owns the traversal stack, options and any permanent error.
 */
struct FileEnumerator::State {
    /**
     * @brief Frames from the open root to the currently scanned directory.
     */
    std::vector<Frame> frames_;

    /**
     * @brief Filters copied once when opening the root.
     */
    FileEnumerationOptions options_;

    /**
     * @brief Error returned by all subsequent calls after stopping.
     */
    std::error_code error_;

    /**
     * @brief Record a terminal error when requested by the caller's policy.
     * @param error Error reported while advancing the traversal.
     */
    void HandleError(std::error_code error) noexcept {
        if (options_.error_policy_ == FileEnumerationOptions::ErrorPolicy::STOP ||
            error == std::errc::operation_not_supported) {
            error_ = error;
            frames_.clear();
        }
    }
};

/**
 * @brief Open an explicit root and initialize the traversal stack.
 * @param root Caller-selected native path.
 * @param options Entry filters and traversal policy.
 * @return Owning cursor or a validation or system error.
 * @throws std::bad_alloc If the root path, options or cursor cannot be allocated.
 */
Result<FileEnumerator, std::error_code> FileEnumerator::Open(
    const std::filesystem::path&  root,
    const FileEnumerationOptions& options) {
    using Opened = Result<FileEnumerator, std::error_code>;
    if (!IsValidFilePath(root) || !ValidOptions(options)) {
        return Opened::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef __ANDROID__
    if (root.native().starts_with("content://")) {
        return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
#endif
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
#ifdef _WIN32
    // CreateFileW requires a drive root to keep its separator but rejects it on other paths.
    auto native = root;
    while (!native.has_filename() && native.has_relative_path()) {
        native = native.parent_path();
    }
    auto directory = Detail::NativeDirectory::OpenRoot(native);
#else
    auto directory = Detail::NativeDirectory::OpenRoot(root);
#endif
    if (!directory) {
        return Opened::Failure(directory.GetError());
    }
    auto state      = std::make_unique<State>();
    state->options_ = options;
    state->frames_.push_back({std::move(directory).GetValue(), root});
    return Opened::Success(FileEnumerator(std::move(state)));
}

/**
 * @brief Adopt an initialized state.
 * @param state Owned options and starting directory handle.
 */
FileEnumerator::FileEnumerator(std::unique_ptr<State> state) noexcept : state_(std::move(state)) {
}

/**
 * @brief Transfer the complete traversal state.
 * @param other Cursor to consume.
 */
FileEnumerator::FileEnumerator(FileEnumerator&& other) noexcept = default;

/**
 * @brief Replace the complete traversal state.
 * @param other Cursor to consume.
 * @return This cursor.
 */
FileEnumerator& FileEnumerator::operator=(FileEnumerator&& other) noexcept = default;

/**
 * @brief Release all open directory handles.
 */
FileEnumerator::~FileEnumerator() = default;

/**
 * @brief Read selected entries and open descendants lazily.
 * @return Next selected entry, clean end, or the cursor's terminal error.
 * @throws std::bad_alloc If a path or traversal state cannot be allocated.
 */
NextEntry FileEnumerator::Next() {
    if (!state_) {
        return NextEntry::Success(std::nullopt);
    }
    auto&                    state   = *state_;
    const auto&              options = state.options_;
    const ScopedBlockingCall blocking(BlockingType::MAY_BLOCK);
    while (!state.frames_.empty()) {
        auto& frame     = state.frames_.back();
        auto& directory = frame.directory_;
        if (frame.descend_) {
            // Open relative to the live parent. The native operation checks the child again.
            auto child = directory.OpenChild();
            if (!child) {
                frame.descend_ = false;
                state.HandleError(child.GetError());
                continue;
            }
            auto       path        = frame.path_ / directory.CurrentName();
            const auto parentIndex = state.frames_.size() - 1;
            state.frames_.push_back({std::move(child).GetValue(), std::move(path)});
            state.frames_[parentIndex].descend_ = false;
            continue;
        }

        const auto next = directory.Advance();
        if (!next || !next.GetValue()) {
            state.frames_.pop_back();
            if (!next) {
                state.HandleError(next.GetError());
            }
            continue;
        }

        const auto name   = directory.CurrentName();
        const bool dot    = name.size() == 1 && name.front() == '.';
        const bool parent = name.size() == 2 && name[0] == '.' && name[1] == '.';
        if (dot || (parent && !options.include_parent_)) {
            continue;
        }
        const bool matchAllFolders =
            options.folder_search_ == FileEnumerationOptions::FolderSearch::ALL;
        const auto depth      = state.frames_.size() - 1;
        const bool canDescend = options.recursive_ && depth < options.max_depth_;
        const bool matches    = options.pattern_.empty() || (!matchAllFolders && depth != 0) ||
                             directory.Matches(options.pattern_);
        if (!matches && !(canDescend && matchAllFolders)) {
            continue;
        }
        if (options.names_only_) {
            FileEntry entry;
            entry.path_ = frame.path_ / name;
            return NextEntry::Success(std::move(entry));
        }

        auto info = directory.ReadInfo();
        if (!info) {
            state.HandleError(info.GetError());
            continue;
        }
        auto& entry    = info.GetValue();
        frame.descend_ = canDescend && entry.type_ == FileEntryType::DIRECTORY;
        if (matches &&
            (static_cast<unsigned>(entry.type_) & static_cast<unsigned>(options.types_))) {
            entry.path_ = frame.path_ / name;
            return NextEntry::Success(std::move(entry));
        }
    }
    return state.error_ ? NextEntry::Failure(state.error_) : NextEntry::Success(std::nullopt);
}

}  // namespace XOS::Common
