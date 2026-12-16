/**
 * @file container.cc
 * @brief Interleaved metadata and content streams over an exclusive host file.
 */

#include "container.h"

#include "profile.h"
#ifndef STRATA_NO_METADATA
#include "workspace-file.h"
#endif

#include <algorithm>
#include <array>
#include <cstring>
#include <new>

namespace XOS::Strata::Detail {

/**
 * @brief Translate a logical byte position into a striped physical offset.
 * @param metadata True for index bytes, false for the file data arena.
 * @param offset Nonnegative stream offset in bytes.
 * @param logged Select the balanced stripes of the paged volume format.
 * @return Physical byte address in the host file.
 */
Number Address(bool metadata, Number offset, bool logged) noexcept {
    /*
     * Translate offsets separately because the two streams have different stripe widths.
     */
    const auto index = logged ? kStripe / 2 : kMetadata;
    const auto unit  = metadata ? index : kStripe - index;
    return kHeader + offset / unit * kStripe + (metadata ? 0 : index) + offset % unit;
}

/**
 * @brief Resolve a checked logical position under the open volume's layout.
 * @param metadata Select the index stream.
 * @param offset Nonnegative logical byte position.
 * @return Absolute file offset or minus one for an unmapped index.
 */
Number Container::Position(bool metadata, Number offset) const noexcept {
#ifndef STRATA_NO_METADATA
    if (layout_.count_) {
        Number     length   = 1;
        const auto position = layout_.Locate(metadata, offset, length);
        return position < 0 ? -1 : kHeader + position;
    }
#endif
    return Address(metadata, offset, logged_);
}

/**
 * @brief Query the native host file length.
 * @return Current byte length.
 */
Number Container::PhysicalSize() const {
    /*
     * The native length includes both streams and any sparse address gaps.
     */
    sqlite3_int64 size = 0;
    if (host_->pMethods->xFileSize(host_, &size) != SQLITE_OK) {
        return -1;
    }

    return size;
}

#ifndef STRATA_NO_SQLITE
/**
 * @brief Initialize the cached metadata length from the locked host file.
 * @return SQLite result code.
 */
int Container::Length() {
    if (index_ >= 0) {
        return SQLITE_OK;
    }

    /*
     * The native length includes both streams and any sparse address gaps.
     */
    sqlite3_int64 size   = 0;
    int           result = host_->pMethods->xFileSize(host_, &size);
    if (result != SQLITE_OK) {
        return result;
    }

    if (!size) {
        index_ = 0;
        return SQLITE_OK;
    }

    /*
     * The first eight bytes identify the format. The next eight hold the index length.
     */
    std::array<unsigned char, 16> header{};
    result = host_->pMethods->xRead(host_, header.data(), header.size(), 0);

    if (result != SQLITE_OK) {
        return result;
    }

    if (std::memcmp(header.data(), "STRATA02", 8)) {
        return SQLITE_NOTADB;
    }

    /*
     * Decode the little-endian length before accepting the address range.
     */
    std::uint64_t length = 0;
    for (int i = 15; i >= 8; --i) {
        length = (length << 8) | header[i];
    }

    if (length > kIndexCapacity) {
        return SQLITE_CORRUPT;
    }

    index_ = static_cast<Number>(length);
    return SQLITE_OK;
}

/**
 * @brief Change the logical metadata length without cutting off content stripes.
 * @param length Length in bytes.
 * @return SQLite result code.
 */
int Container::Resize(Number length) {
    if (length < 0 || length > kIndexCapacity) {
        return SQLITE_FULL;
    }

    /*
     * The first eight bytes identify the format. The next eight hold the index length.
     */
    std::array<unsigned char, 16> header{};
    std::memcpy(header.data(), "STRATA02", 8);
    for (int i = 0; i < 8; ++i) {
        header[8 + i] = static_cast<unsigned char>(length >> (8 * i));
    }

    if (window_.address_ && !window_.Release()) {
        return SQLITE_IOERR_MMAP;
    }
    int result = WriteHost(header.data(), header.size(), 0);
    if (result == SQLITE_OK) {
        index_ = length;
    }

    return result;
}
#endif

/**
 * @brief Copy within a live view, checking the physical EOF on every new mapping.
 * @param output Caller buffer.
 * @param size Byte count.
 * @param offset Host offset after stripe translation.
 * @return False for the ordinary native read path.
 */
bool Container::MappedRead(void* output, int size, Number offset) {
    if (!window_.address_ || offset < window_.offset_ ||
        offset - window_.offset_ > window_.length_ - size) {
        if (!window_.Release() ||
            !window_.Map(StrataNativeHandle(host_), offset, size, PhysicalSize())) {
            return false;
        }
    }
    const auto* base = static_cast<const unsigned char*>(window_.address_);
    std::memcpy(output, base + (offset - window_.offset_), size);
    return true;
}

/**
 * @brief Split a native request at physical stripe boundaries.
 * @param metadata True for index bytes, false for the file data arena.
 * @param writing True to write input bytes, false to read them.
 * @param buffer Borrowed transfer buffer spanning size bytes.
 * @param size Byte count of the native transfer.
 * @param offset Nonnegative stream offset in bytes.
 * @return SQLite result code.
 */
int Container::Transfer(bool metadata, bool writing, void* buffer, int size, Number offset) {
#ifdef STRATA_IO_COSTS
    IoScope ioScope(IoScope::Stream(metadata));
#endif
    /*
     * Bound the request before addition to avoid signed overflow at extreme offsets.
     */
    Number capacity = metadata ? kIndexCapacity : kCapacity;
    if (size < 0 || offset < 0 || offset > capacity - size) {
        return SQLITE_FULL;
    }

    if (writing && window_.address_ && !window_.Release()) {
        return SQLITE_IOERR_MMAP;
    }
    if (metadata) {
#ifndef STRATA_NO_SQLITE
        int result = Length();
        if (result != SQLITE_OK) {
            return result;
        }
#endif

        if (!writing && offset + size > index_) {
            std::memset(buffer, 0, size);
            if (offset < index_) {
                const auto partial =
                    Transfer(true, false, buffer, static_cast<int>(index_ - offset), offset);

                if (partial != SQLITE_OK) {
                    return partial;
                }
            }

            return SQLITE_IOERR_SHORT_READ;
        }
    }

    /*
     * Translate offsets separately because the two streams have different stripe widths.
     */
#ifndef STRATA_NO_METADATA
    if (writing && layout_.count_) {
        if (metadata) {
            layout_.Grow(offset + size, content_end_);
        } else {
            content_end_ = std::max(content_end_, offset + size);
        }
    }
    if (wal_ && writing && !metadata) {
        wal_->Append(offset, static_cast<const unsigned char*>(buffer), size);
    }
#endif
    auto unit  = logged_ ? kStripe / 2 : (metadata ? kMetadata : kContent);
    auto bytes = static_cast<unsigned char*>(buffer);
    while (size > 0) {
        /*
         * Stop at each stripe boundary even if the caller supplied a contiguous buffer.
         * Only SQLite's Unix writer needs a bound below its 0x1ffff mask.
         * Native LOG files can transfer an entire coalesced run in one call.
         */
#if !defined(_WIN32) && !defined(STRATA_NO_SQLITE)
        constexpr Number kTransferLimit = 124 * 1024;
#else
        constexpr Number kTransferLimit = kContent;
#endif
        Number span = std::min<Number>(size, kTransferLimit);
        Number address;
#ifndef STRATA_NO_METADATA
        if (layout_.count_) {
            address = layout_.Locate(metadata, offset, span);
            if (address < 0 || span <= 0) {
                return SQLITE_CORRUPT;
            }
            address += kHeader;
        } else
#endif
        {
            address = Address(metadata, offset, logged_);
            span    = std::min(span, unit - offset % unit);
        }
        const auto length = static_cast<int>(span);
        if (writing && limit_ && address + length > limit_) {
            return SQLITE_FULL;
        }

#ifndef STRATA_NO_PERF
        auto start = Timestamp();
#endif
        int result = SQLITE_OK;
        if (writing) {
            result = WriteHost(bytes, length, address);
        } else if (
            !window_.limit_ || (metadata && !logged_) || !MappedRead(bytes, length, address)) {
            result = host_->pMethods->xRead(host_, bytes, length, address);
        }
        if (result != SQLITE_OK) {
            return result;
        }

#ifndef STRATA_NO_PERF
        if (metadata && current_profile) {
            if (writing) {
                current_profile->index_write_ += Timestamp() - start;
                current_profile->index_write_bytes_ += length;
            } else {
                current_profile->index_read_ += Timestamp() - start;
                current_profile->index_read_bytes_ += length;
            }
        }
        if (!metadata && !writing && current_profile && !shared_host_) {
            ++current_profile->reads_;
            current_profile->read_bytes_ += length;
        }
        if (!metadata && writing && current_profile) {
            if (address != current_profile->end_) {
                ++current_profile->runs_;
            }
            current_profile->end_ = address + length;
            ++current_profile->writes_;
            current_profile->bytes_ += length;
            current_profile->content_ += Timestamp() - start;
        }
#endif
        bytes += length;
        offset += length;
        size -= length;
    }

    if (metadata && writing && offset > index_) {
#ifndef STRATA_NO_SQLITE
        if (!logged_) {
            return Resize(offset);
        }
#endif

        index_ = offset;
    }
    return SQLITE_OK;
}

/**
 * @brief Preserve the last byte of each stream, including noncontiguous metadata stripes.
 * @param tail Exclusive committed content end under the volume lock.
 * @return Minimum host length holding both committed streams.
 */
Number Container::CommittedSize(Number tail) const noexcept {
    return std::max(
        index_ ? Position(true, index_ - 1) + 1 : kHeader,
        tail ? Position(false, tail - 1) + 1 : kHeader);
}

/**
 * @brief Truncate only beyond both committed streams.
 * @param tail First unused byte of the committed content stream.
 * @return SQLite status from the native filesystem.
 */
int Container::Trim(Number tail) {
#ifndef STRATA_NO_SQLITE
    int status = Length();
    if (status) {
        return status;
    }
#endif

    /*
     * Preserve the final occupied byte of both streams before shortening the host file.
     */
    const auto end     = CommittedSize(tail);
    auto       current = PhysicalSize();
    if (current < 0) {
        return SQLITE_IOERR;
    }
    if (end < current && window_.address_ && !window_.Release()) {
        return SQLITE_IOERR_MMAP;
    }
    trim_pending_ = false;
    if (end >= current) {
        return SQLITE_OK;
    }
    /*
     * Trimming is advisory. An oversized virtual host preserves every
     * committed byte, and limits catalog retirement to 64 one-MiB mappings
     * per call. Recompute the boundary after each intervening write.
     */
    constexpr Number kSlice = 64LL << 20;
    trim_pending_           = shared_host_ && current - end > kSlice;
    synced_                 = false;
    return host_->pMethods->xTruncate(host_, trim_pending_ ? current - kSlice : end);
}

namespace {

/**
 * @brief Recover the enclosing container from its first member.
 * @param file SQLite-owned file wrapper for the active connection.
 * @return Borrowed wrapper with the same lifetime as file.
 */
Container& File(sqlite3_file* file) {
    return *reinterpret_cast<Container*>(file);
}

/**
 * @brief Close the underlying native database handle.
 * @param file SQLite-owned file wrapper for the active connection.
 * @return SQLite result code.
 */
int Close(sqlite3_file* file) {
    /*
     * Delegate to the embedded native descriptor without recursively invoking this wrapper.
     */
    auto       host     = File(file).host_;
    const auto released = File(file).window_.Release();
    const auto status   = host->pMethods->xClose(host);
    return released ? status : SQLITE_IOERR_MMAP;
}

#ifndef STRATA_NO_SQLITE
/**
 * @brief Read from the metadata stream and zero-fill short reads.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param buffer Borrowed transfer buffer spanning size bytes.
 * @param size Byte count of the native transfer.
 * @param offset Nonnegative stream offset in bytes.
 * @return SQLite result code.
 */
int Read(sqlite3_file* file, void* buffer, int size, sqlite3_int64 offset) {
    return File(file).Transfer(true, false, buffer, size, offset);
}

/**
 * @brief Write only to the metadata stripe of the main database.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param buffer Borrowed transfer buffer spanning size bytes.
 * @param size Byte count of the native transfer.
 * @param offset Nonnegative stream offset in bytes.
 * @return SQLite result code.
 */
int Write(sqlite3_file* file, const void* buffer, int size, sqlite3_int64 offset) {
    return File(file).Transfer(true, true, const_cast<void*>(buffer), size, offset);
}

/**
 * @brief Update the logical index size without truncating payloads.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param length Length in bytes.
 * @return SQLite result code.
 */
int Truncate(sqlite3_file* file, sqlite3_int64 length) {
    return File(file).Resize(length);
}
#endif

/**
 * @brief Flush index and content together through the native handle.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param flags Flags supplied by the SQLite pager.
 * @return SQLite result code.
 */
int Sync(sqlite3_file* file, int flags) {
    /*
     * Delegate to the embedded native descriptor without recursively invoking this wrapper.
     */
    auto& container = File(file);
    auto* host      = container.host_;
#ifndef STRATA_NO_PERF
    const auto start = Timestamp();
#endif
    const int result  = host->pMethods->xSync(host, flags);
    container.synced_ = result == SQLITE_OK && flags == SQLITE_SYNC_FULL;
#ifndef STRATA_NO_PERF
    if (current_profile && !container.shared_host_) {
        current_profile->sync_ += Timestamp() - start;
        ++current_profile->syncs_;
    }
#endif
    return result;
}

#ifndef STRATA_NO_SQLITE
/**
 * @brief Read the metadata length visible to SQLite.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param size Receives the logical index length.
 * @return SQLite result code.
 */
int Size(sqlite3_file* file, sqlite3_int64* size) {
    /*
     * Keep cached logical state associated with this open descriptor.
     */
    auto& container = File(file);
    int   result    = container.Length();
    *size           = container.index_;
    return result;
}

/**
 * @brief Acquire the native SQLite lock for the container.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param level SQLite lock level requested by the pager.
 * @return SQLite result code.
 */
int Lock(sqlite3_file* file, int level) {
    /*
     * Keep cached logical state associated with this open descriptor.
     */
    auto& container = File(file);
    return container.host_->pMethods->xLock(container.host_, level);
}

/**
 * @brief Release a native lock and invalidate the cached size on full release.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param level SQLite lock level requested by the pager.
 * @return SQLite result code.
 */
int Unlock(sqlite3_file* file, int level) {
    /*
     * Keep cached logical state associated with this open descriptor.
     */
    auto& container = File(file);
    if (level == SQLITE_LOCK_NONE) {
        if (container.window_.address_ && !container.window_.Release()) {
            return SQLITE_IOERR_MMAP;
        }
        container.index_ = -1;
    }

    return container.host_->pMethods->xUnlock(container.host_, level);
}

/**
 * @brief Probe for a competing reserved writer.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param locked Receives the native reserved-lock status.
 * @return SQLite result code.
 */
int Reserved(sqlite3_file* file, int* locked) {
    /*
     * Delegate to the embedded native descriptor without recursively invoking this wrapper.
     */
    auto host = File(file).host_;
    return host->pMethods->xCheckReservedLock(host, locked);
}

/**
 * @brief Handle container-specific requests and prevent direct mapped access.
 * @param file SQLite-owned file wrapper for the active connection.
 * @param op SQLite file control operation code.
 * @param value Driver-specific control argument.
 * @return SQLite result code.
 */
int Control(sqlite3_file* file, int op, void* value) {
    if (op == kContainerControl) {
        *static_cast<Container**>(value) = &File(file);
        return SQLITE_OK;
    }

    if (op == SQLITE_FCNTL_SIZE_HINT || op == SQLITE_FCNTL_CHUNK_SIZE ||
        op == SQLITE_FCNTL_MMAP_SIZE) {
        return SQLITE_NOTFOUND;
    }

    /*
     * Delegate to the embedded native descriptor without recursively invoking this wrapper.
     */
    auto host = File(file).host_;
    return host->pMethods->xFileControl(host, op, value);
}

/**
 * @brief Query the underlying host sector size.
 * @param file SQLite-owned file wrapper for the active connection.
 * @return Native sector size in bytes.
 */
int Sector(sqlite3_file* file) {
    /*
     * Delegate to the embedded native descriptor without recursively invoking this wrapper.
     */
    auto host = File(file).host_;
    return host->pMethods->xSectorSize(host);
}

/**
 * @brief Advertise conservative storage guarantees to SQLite.
 * @param file SQLite-owned file wrapper for the active connection.
 * @return Zero to request conservative SQLite journaling.
 */
int Characteristics([[maybe_unused]] sqlite3_file* file) {
    return 0;
}

/**
 * @brief Version-one SQLite callbacks. Direct mmap and WAL bypass are intentionally disabled.
 */
constexpr sqlite3_io_methods kMethods = {
    1,
    Close,
    Read,
    Write,
    Truncate,
    Sync,
    Size,
    Lock,
    Unlock,
    Reserved,
    Control,
    Sector,
    Characteristics,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr};
#else
/**
 * @brief LOG opens acquire their lock directly and transfer bytes on the host descriptor.
 */
constexpr sqlite3_io_methods kMethods{.iVersion = 1, .xClose = Close, .xSync = Sync};
#endif

/**
 * @brief Native VFS borrowed for the life of the registered wrapper.
 */
sqlite3_vfs* parentVfs = nullptr;

/**
 * @brief Wrap the main database and delegate journal files to the native VFS.
 * @param wrapperVfs Registered VFS adapter selected by SQLite.
 * @param name Native filename supplied by SQLite, null for anonymous files.
 * @param file SQLite storage for the wrapper and embedded native handle.
 * @param flags Flags supplied by the SQLite pager.
 * @param actual Optional output for the effective native open flags.
 * @return SQLite result code.
 */
int Open(
    [[maybe_unused]] sqlite3_vfs* wrapperVfs,
    const char*                   name,
    sqlite3_file*                 file,
    int                           flags,
    int*                          actual) {
#ifndef STRATA_NO_SQLITE
    if (!(flags & SQLITE_OPEN_MAIN_DB)) {
        return parentVfs->xOpen(parentVfs, name, file, flags, actual);
    }
#endif

    /*
     * SQLite supplies storage for both the wrapper and the original native file object.
     */
    auto wrapper    = new (file) Container{};
    wrapper->host_  = reinterpret_cast<sqlite3_file*>(wrapper + 1);
    wrapper->index_ = -1;
    int result      = parentVfs->xOpen(parentVfs, name, wrapper->host_, flags, actual);
    if (result == SQLITE_OK) {
        wrapper->base_.pMethods = &kMethods;
    }

    return result;
}

/**
 * @brief Derive the container VFS from the native SQLite implementation.
 * @return Native VFS descriptor with the custom main file callback.
 */
sqlite3_vfs Create() {
    parentVfs = StrataVfs();
    if (!parentVfs) {
        return {};
    }

    /*
     * Keep native journal and path handling and replace only the main file callbacks.
     */
    auto vfs  = *parentVfs;
    vfs.pNext = nullptr;
#ifndef STRATA_NO_SQLITE
    vfs.zName = "xos-strata-02";
#endif
    vfs.szOsFile += sizeof(Container);
    vfs.xOpen = Open;
    return vfs;
}

}

/**
 * @brief Register the wrapper VFS once without changing the system default.
 * @return Process-lifetime VFS name.
 */
const char* RegisterContainer() {
    /*
     * Register once, retaining static storage for all native callbacks.
     */
    static auto vfs = Create();
#ifndef STRATA_NO_SQLITE
    static int result = parentVfs ? StrataRegister(&vfs) : SQLITE_ERROR;
    return result == SQLITE_OK ? vfs.zName : nullptr;
#else
    return vfs.zName;
#endif
}

/**
 * @brief Recover the borrowed container for the main metadata database.
 * @param db Open SQLite connection borrowed for this call.
 * @return Borrowed storage valid until the database closes.
 */
Container& Backing(Database& db) {
    return File(db.file_);
}

#ifndef STRATA_NO_METADATA
/**
 * @brief Release the exclusive host lock and the wrapper allocation.
 * @param file Log volume descriptor or null.
 */
void CloseLogFile(sqlite3_file* file) noexcept {
    if (file) {
#ifndef STRATA_NO_SQLITE
        if (!File(file).shared_host_) {
            file->pMethods->xUnlock(file, SQLITE_LOCK_NONE);
        }
#endif

        file->pMethods->xClose(file);
        ::operator delete(file);
    }
}

/**
 * @brief Open the shared striped adapter without creating a SQLite database connection.
 * @param name VFS filename retained by the caller through CloseLogFile.
 * @param file Receives an exclusive wrapper on success, otherwise null.
 * @param stream Optional locked workspace stream supplied by the outer directory.
 * @param create Allow creation on ordinary opens, never on inspection.
 * @return SQLite VFS status.
 */
int OpenLogFile(const char* name, sqlite3_file*& file, sqlite3_file* stream, bool create) {
    file = nullptr;
    if (stream) {
        auto* container = new (std::nothrow) Container{};
        if (!container) {
            return SQLITE_NOMEM;
        }
        container->base_.pMethods = &kMethods;
        container->host_          = stream;
        container->logged_        = true;
        container->shared_host_   = true;
        container->joint_root_    = WorkspaceFile::Joint(stream);
        file                      = &container->base_;
        return SQLITE_OK;
    }
    if (!RegisterContainer()) {
        return SQLITE_CANTOPEN;
    }
    const auto bytes   = sizeof(Container) + parentVfs->szOsFile;
    auto*      storage = ::operator new(bytes, std::nothrow);
    if (!storage) {
        return SQLITE_NOMEM;
    }
    std::memset(storage, 0, bytes);
    auto* handle = static_cast<sqlite3_file*>(storage);
    int   flags  = SQLITE_OPEN_MAIN_DB | SQLITE_OPEN_READWRITE | (create ? SQLITE_OPEN_CREATE : 0);
    int   actual = 0;
    int   status = Open(nullptr, name, handle, flags, &actual);
    if (status != SQLITE_OK) {
        ::operator delete(storage);
        return status;
    }

#ifndef STRATA_NO_SQLITE
    /*
     * Acquire the same native locks as an exclusive B-tree. Never inspect roots
     * before locking and reject silent read-only fallback at open time.
     */
    status = (actual & SQLITE_OPEN_READONLY) ? SQLITE_READONLY
                                             : handle->pMethods->xLock(handle, SQLITE_LOCK_SHARED);
    if (status == SQLITE_OK) {
        status = handle->pMethods->xLock(handle, SQLITE_LOCK_EXCLUSIVE);
    }
    if (status != SQLITE_OK) {
        CloseLogFile(handle);
        return status;
    }
#endif

    File(handle).logged_ = true;
    File(handle).index_  = 0;
    file                 = handle;
    return SQLITE_OK;
}
#endif

}
