/**
 * @file ram-fs.cc
 * @brief Directory and page ownership for the kernel's in-memory text files.
 */

#include "kernel/ram-fs.h"

#include "abi/file.h"
#include "abi/syscall.h"
#include "fs/vfs.h"
#include "kernel/console.h"
#include "kernel/page-pool.h"
#include "kernel/text.h"

namespace XOS::MiniOS::Detail {
namespace {

// Maximum name storage including the NUL terminator.
constexpr size_t kNameCapacity = 32;

/**
 * @brief One directory slot, owning a page while the slot is occupied.
 */
struct File {
    /**
     * @brief Case-sensitive file name, valid while the entry owns a page.
     */
    char name_[kNameCapacity];

    /**
     * @brief Allocated page, or null when the slot is free.
     */
    Page* page_;
    /** @brief Byte length independent of any embedded NULs. */
    size_t size_;
    /** @brief Independent open file descriptions still borrowing this entry. */
    unsigned opens_;
};

// One directory slot per page, so either resource can be reused on deletion.
constinit File g_files[kPageCount]{};

/**
 * @brief Validates a single flat directory name.
 * @param name NUL-terminated candidate.
 * @return True for a supported, non-reserved name.
 */
bool IsValidName(const char* name) noexcept {
    if (*name == '\0' || MatchesText(name, ".") || MatchesText(name, "..")) {
        return false;
    }

    // The fixed directory has room for at most kNameCapacity - 1 name bytes.
    for (size_t index = 0; name[index] != '\0'; ++index) {
        const char character = name[index];
        const bool letter =
            (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
        const bool digit = character >= '0' && character <= '9';
        if (index >= kNameCapacity - 1 ||
            !(letter || digit || character == '.' || character == '_' || character == '-')) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Finds the occupied slot that matches a name.
 * @param name NUL-terminated name to find.
 * @return Borrowed directory entry, or null when there is no match.
 */
File* FindEntry(const char* name) noexcept {
    for (File& file : g_files) {
        if (file.page_ != nullptr && file.name_[0] && MatchesText(file.name_, name)) {
            return &file;
        }
    }
    return nullptr;
}

/**
 * @brief Claims an empty directory entry and allocates its storage.
 * @param name Validated NUL-terminated name that fits the entry.
 * @return Newly occupied directory entry, or null when the filesystem is full.
 */
File* CreateEntry(const char* name) noexcept {
    for (File& file : g_files) {
        if (file.page_ == nullptr) {
            // An allocation failure must leave the directory slot unoccupied.
            file.page_ = AllocatePage();
            if (file.page_ == nullptr) {
                return nullptr;
            }
            CopyText(file.name_, name);
            return &file;
        }
    }
    return nullptr;
}

}  // namespace

/**
 * @brief Validates input before allocating or changing a file.
 * @param name NUL-terminated file name.
 * @param text NUL-terminated replacement content.
 * @return Write result, including the reason for a rejected write.
 */
FileWriteResult WriteFile(const char* name, const char* text) noexcept {
    if (!IsValidName(name)) {
        return FileWriteResult::INVALID_NAME;
    }

    // Limit the scan to one page before attempting to copy.
    size_t length = 0;
    while (length < kPageSize && text[length] != '\0') {
        ++length;
    }
    if (length == kPageSize) {
        return FileWriteResult::TOO_LARGE;
    }

    // Overwriting a file keeps its existing page, even when storage is full.
    File* file = FindEntry(name);
    if (file == nullptr) {
        file = CreateEntry(name);
    }
    if (file == nullptr) {
        return FileWriteResult::FULL;
    }
    CopyText(file->page_->bytes_, text);
    file->size_ = length;
    return FileWriteResult::WRITTEN;
}

/**
 * @brief Resolves a file name to its current text.
 * @param name NUL-terminated lookup key.
 * @return Borrowed content, or null if the file is absent.
 */
const char* FindFile(const char* name) noexcept {
    const File* file = FindEntry(name);
    return file != nullptr ? file->page_->bytes_ : nullptr;
}

/**
 * @brief Removes a directory entry and releases its page.
 * @param name NUL-terminated file name.
 * @return True when a live entry was found and removed.
 */
bool RemoveFile(const char* name) noexcept {
    File* file = FindEntry(name);
    if (file == nullptr) {
        return false;
    }
    file->name_[0] = 0;
    if (!file->opens_) {
        ReleasePage(*file->page_);
        *file = {};
    }
    return true;
}

/**
 * @brief Prints names in directory slot order, skipping unused entries.
 */
void ListFiles() noexcept {
    for (const File& file : g_files) {
        if (file.page_ != nullptr && file.name_[0]) {
            WriteText(file.name_);
            WriteCharacter('\n');
        }
    }
}

int OpenRamNode(const char* name, unsigned flags, VfsNode& node) noexcept {
    using namespace Abi;
    if (!IsValidName(name) || ((flags & kTruncate) && (flags & kAccessMask) == kReadOnly)) {
        return -kInvalid;
    }
    File* file = FindEntry(name);
    if (file && (flags & kCreate) && (flags & kExclusive)) {
        return -kExists;
    }
    if (!file) {
        if (!(flags & kCreate)) {
            return -kNoEntry;
        }
        file = CreateEntry(name);
        if (!file) {
            return -kNoSpace;
        }
    }
    if (flags & kTruncate) {
        file->size_            = 0;
        file->page_->bytes_[0] = 0;
    }
    ++file->opens_;
    node = {
        file,
        [](const void* object) noexcept { return static_cast<const File*>(object)->size_; },
        [](const void* object) noexcept -> const void* {
            return static_cast<const File*>(object)->page_->bytes_;
        },
        [](const void* object, size_t offset, const void* data, size_t length) noexcept
            -> intptr_t {
            auto& file = *static_cast<File*>(const_cast<void*>(object));
            if (!length) {
                return 0;
            }
            if (offset >= kPageSize - 1) {
                return -kFileTooLarge;
            }
            const size_t room  = kPageSize - 1 - offset;
            const size_t count = length < room ? length : room;
            char*        bytes = file.page_->bytes_;
            if (offset > file.size_) {
                __builtin_memset(bytes + file.size_, 0, offset - file.size_);
            }
            __builtin_memcpy(bytes + offset, data, count);
            if (file.size_ < offset + count) {
                file.size_        = offset + count;
                bytes[file.size_] = 0;
            }
            return count;
        },
        [](const void* object) noexcept {
            auto& file = *static_cast<File*>(const_cast<void*>(object));
            if (!--file.opens_ && !file.name_[0]) {
                ReleasePage(*file.page_);
                file = {};
            }
        }};
    return 0;
}

int UnlinkRamNode(const char* name) noexcept {
    return RemoveFile(name) ? 0 : -Abi::kNoEntry;
}

}  // namespace XOS::MiniOS::Detail
