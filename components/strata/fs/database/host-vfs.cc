/**
 * @file host-vfs.cc
 * @brief Adapt the native LOG volume to the existing striped I/O and fault tracing ABI.
 * @details This private table is never registered with SQLite. A LOG open acquires
 * exclusive ownership for the entire descriptor lifetime, including recovery.
 */

#include "../io-cost.h"
#include "storage.h"

#include "../../platform/volume-file.h"

#include <cerrno>
#include <cstring>
#include <new>

namespace {

using XOS::Strata::Platform::VolumeFile;

/**
 * @brief Storage immediately following the striped wrapper in its single allocation.
 */
struct Descriptor {
    /**
     * @brief First-member dispatch table and its exclusive host file.
     */
    sqlite3_file base_;
    VolumeFile   file_;
};

/**
 * @brief Borrow the platform descriptor until the container closes.
 * @param stream Native file with a Descriptor at its address.
 * @return File for this callback, independent of optional instrumentation.
 */
VolumeFile& Host(sqlite3_file* stream) noexcept {
    return reinterpret_cast<Descriptor*>(stream)->file_;
}

/**
 * @brief Translate platform failures without discarding retryable space errors.
 * @param error Zero or a positive errno from the platform.
 * @param fallback Operation-specific result for unclassified failures.
 * @return Shared storage result code.
 */
int Result(int error, int fallback) noexcept {
    switch (error) {
    case 0:     return SQLITE_OK;
    case EBUSY: return SQLITE_BUSY;
    case ENOSPC:
#ifdef EDQUOT
    case EDQUOT:
#endif
        return SQLITE_FULL;
    case ENOMEM: return SQLITE_NOMEM;
    case EROFS:  return SQLITE_READONLY;
    case EFBIG:  return SQLITE_TOOBIG;
    default:     return fallback;
    }
}

/**
 * @brief Release the descriptor and its exclusive lock.
 * @param stream Native file owned by the closing container.
 * @return Shared storage result code.
 */
int Close(sqlite3_file* stream) {
    stream->pMethods = nullptr;
    return Result(Host(stream).Close(), SQLITE_IOERR_CLOSE);
}

/**
 * @brief Read an entire range or zero-fill the unread suffix on EOF.
 * @param stream Native file.
 * @param output Destination buffer.
 * @param count Number of bytes requested.
 * @param offset Physical byte position.
 * @return Success, a short read, or an I/O error.
 */
int Read(sqlite3_file* stream, void* output, int count, sqlite3_int64 offset) {
    const int copied = Host(stream).Read(output, count, offset);
    if (copied < 0) {
        return Result(-copied, SQLITE_IOERR_READ);
    }
    if (copied < count) {
        std::memset(static_cast<char*>(output) + copied, 0, count - copied);
        return SQLITE_IOERR_SHORT_READ;
    }
    return SQLITE_OK;
}

/**
 * @brief Transfer the complete range to the host.
 * @param stream Native file.
 * @param input Source buffer.
 * @param count Number of bytes to store.
 * @param offset Physical byte position.
 * @return Shared storage result code.
 */
int Write(sqlite3_file* stream, const void* input, int count, sqlite3_int64 offset) {
    return Result(Host(stream).Write(input, count, offset), SQLITE_IOERR_WRITE);
}

/**
 * @brief Set the host EOF after the container checks its live extents.
 * @param stream Native file.
 * @param length Physical size in bytes.
 * @return Shared storage result code.
 */
int Truncate(sqlite3_file* stream, sqlite3_int64 length) {
    return Result(Host(stream).Truncate(length), SQLITE_IOERR_TRUNCATE);
}

/**
 * @brief Order private LOG payload writes or fully synchronize a published state.
 * @param stream Native file.
 * @param flags Only the pre-publication step of the standalone LOG uses NORMAL.
 * @return Shared storage result code.
 */
int Sync(sqlite3_file* stream, [[maybe_unused]] int flags) {
    STRATA_IO_STAGE(SYNC);

#ifdef __APPLE__
    if (flags == SQLITE_SYNC_NORMAL) {
        return Result(Host(stream).Order(), SQLITE_IOERR_FSYNC);
    }
#endif
    return Result(Host(stream).Sync(), SQLITE_IOERR_FSYNC);
}

/**
 * @brief Inspect the physical file length.
 * @param stream Native file.
 * @param length Receives the byte length.
 * @return Success or an inspection error.
 */
int Size(sqlite3_file* stream, sqlite3_int64* length) {
    *length = Host(stream).Size();
    return *length < 0 ? SQLITE_IOERR_FSTAT : SQLITE_OK;
}

/**
 * @brief Only the six physical operations used by the LOG container are exposed.
 */
constexpr sqlite3_io_methods kMethods{
    .iVersion  = 1,
    .xClose    = Close,
    .xRead     = Read,
    .xWrite    = Write,
    .xTruncate = Truncate,
    .xSync     = Sync,
    .xFileSize = Size,
};

/**
 * @brief Open and lock one LOG volume before exposing any file callbacks.
 * @param vfs Process-local dispatcher.
 * @param path Absolute UTF-8 host path.
 * @param stream Aligned storage supplied by the striped container.
 * @param flags Main file creation and write access.
 * @param actual Receives the effective flags when present.
 * @return Success or an open failure without a retained descriptor.
 */
int Open(
    [[maybe_unused]] sqlite3_vfs* vfs,
    const char*                   path,
    sqlite3_file*                 stream,
    int                           flags,
    int*                          actual) {
    constexpr int kRequired = SQLITE_OPEN_MAIN_DB | SQLITE_OPEN_READWRITE;
    if (!path || (flags & kRequired) != kRequired) {
        return SQLITE_CANTOPEN;
    }
    auto*      descriptor = new (stream) Descriptor{};
    const auto error      = descriptor->file_.Open(path, (flags & SQLITE_OPEN_CREATE) != 0);
    if (error) {
        return Result(error, SQLITE_CANTOPEN);
    }
    descriptor->base_.pMethods = &kMethods;
    if (actual) {
        *actual = flags;
    }
    return SQLITE_OK;
}

}

/**
 * @brief Supply the private open callback to the container and recovery observers.
 * @return Process-lifetime callback table.
 */
extern "C" sqlite3_vfs* StrataVfs(void) {
    static sqlite3_vfs vfs{
        .iVersion = 1,
        .szOsFile = sizeof(Descriptor),
        .zName    = "strata-host",
        .xOpen    = Open,
    };
    return &vfs;
}

/**
 * @brief Borrow the platform handle for a read-only mapping of the same locked file.
 * @param file Native descriptor from this adapter.
 * @return Borrowed handle or minus one for an unknown dispatcher.
 */
extern "C" intptr_t StrataNativeHandle(sqlite3_file* file) {
    return file && file->pMethods == &kMethods ? Host(file).handle_ : -1;
}
