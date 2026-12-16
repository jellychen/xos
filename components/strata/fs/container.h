/**
 * @file container.h
 * @brief Byte addressing for two independently growing streams in one host file.
 */

#ifndef STRATA_FS_CONTAINER_H
#define STRATA_FS_CONTAINER_H

#include "database/database.h"

#include "../platform/read-window.h"

namespace XOS::Strata::Detail {

/**
 * @brief Host bytes reserved for the Strata format and index length.
 */
constexpr Number kHeader = 4096;

/**
 * @brief Distance between successive index regions, in bytes.
 */
constexpr Number kStripe = 2LL << 20;

/**
 * @brief Bytes reserved for metadata at the start of each stripe.
 */
constexpr Number kMetadata = 256LL << 10;

/**
 * @brief Bytes available for payload in each stripe.
 */
constexpr Number kContent = kStripe - kMetadata;

/**
 * @brief Maximum length of the content stream in bytes.
 */
constexpr Number kCapacity = 1LL << 51;

/**
 * @brief Addressing limit for the metadata stream before SQLite limits.
 */
constexpr Number kIndexCapacity = 1LL << 45;

/**
 * @brief Private VFS control that returns the current wrapper.
 */
constexpr int kContainerControl = 10273;

/**
 * @brief SQLite file wrapper. The underlying VFS handle follows this object in SQLite memory.
 */
struct Container {
    /**
     * @brief SQLite dispatch table. Must be first for the VFS downcast.
     */
    sqlite3_file base_;

    /**
     * @brief Underlying native descriptor in the same SQLite allocation.
     */
    sqlite3_file* host_;

    /**
     * @brief Logical metadata length, or minus one before the first locked read.
     */
    Number index_;

    /**
     * @brief Session byte ceiling on physical addresses, zero for automatic growth.
     */
    Number limit_;

    /**
     * @brief The log records its own committed length in alternating root sectors.
     */
    bool logged_ = false;

    /**
     * @brief The parent catalog owns the physical lock for a nested workspace.
     */
    bool shared_host_ = false;

    /**
     * @brief A shared stream can retire only a bounded suffix per transaction.
     */
    bool trim_pending_ = false;

    /**
     * @brief Root sectors remain private until the outer LOG commits both barriers.
     */
    bool joint_root_ = false;

    /**
     * @brief Optional logical content tail to publish with a joint root and its extent map.
     */
    Number trim_on_commit_ = -1;

    /**
     * @brief A successful full sync covers all native writes since the current request began.
     * @details Cleared on entry to each explicit durability request and before any host mutation.
     */
    bool synced_ = false;

    /**
     * @brief Write to the native descriptor and invalidate any earlier durability proof.
     * @param bytes Source bytes for the complete physical write.
     * @param count Number of bytes to write.
     * @param offset Physical host offset.
     * @return Native SQLite status.
     */
    int WriteHost(const void* bytes, int count, Number offset) {
        synced_ = false;
        return host_->pMethods->xWrite(host_, bytes, count, offset);
    }

#ifndef STRATA_NO_METADATA
    /**
     * @brief Borrowed content checksum accumulator during a WAL writer transaction.
     */
    Metadata::WalPayload* wal_ = nullptr;

    /**
     * @brief Tentative layout and protected content high water until the next publication.
     */
    Metadata::Layout layout_;
    Number           content_end_ = 0;
#endif

    /**
     * @brief A read-only view, never held across a write or visible to callers.
     */
    Platform::ReadWindow window_;

    /**
     * @brief Try to copy verified host bytes through a bounded read-only view.
     * @param output Destination owned by the caller.
     * @param size Required length.
     * @param offset Physical file offset.
     * @return True if copied, false to fall back to native reads.
     */
    bool MappedRead(void* output, int size, Number offset);

    /**
     * @brief Split a native request at physical stripe boundaries.
     * @param metadata True for index bytes, false for the file data arena.
     * @param writing True to write input bytes, false to read them.
     * @param buffer Borrowed transfer buffer spanning size bytes.
     * @param size Byte count of the native transfer.
     * @param offset Nonnegative stream offset in bytes.
     * @return SQLite result code.
     */
    int Transfer(bool metadata, bool writing, void* buffer, int size, Number offset);

#ifndef STRATA_NO_SQLITE
    /**
     * @brief Initialize the cached metadata length from the locked host file.
     * @return SQLite result code.
     */
    int Length();

    /**
     * @brief Change the logical metadata length without cutting off content stripes.
     * @param length Length in bytes.
     * @return SQLite result code.
     */
    int Resize(Number length);
#endif

    /**
     * @brief Locate one byte using the active format and physical extent map.
     * @param metadata True for the index stream.
     * @param offset Logical byte position.
     * @return Physical host offset, or minus one for an unmapped metadata byte.
     */
    [[nodiscard]] Number Position(bool metadata, Number offset) const noexcept;

    /**
     * @brief Query the native host file length.
     * @return Current byte length.
     */
    Number PhysicalSize() const;

    /**
     * @brief Compute the minimum physical length for the current pair of committed streams.
     * @param tail First free content byte. Requires an initialized metadata length.
     * @return Exclusive end of all referenced bytes.
     */
    [[nodiscard]] Number CommittedSize(Number tail) const noexcept;

    /**
     * @brief Truncate only beyond both committed streams.
     * @param tail First unused byte of the committed content stream.
     * @return SQLite status from the native filesystem.
     */
    int Trim(Number tail);
};

/**
 * @brief Translate a logical byte position into a striped physical offset.
 * @param metadata True for index bytes, false for the file data arena.
 * @param offset Nonnegative stream offset in bytes.
 * @param logged Select the balanced metadata and content stripes for paged volumes.
 * @return Physical byte address in the host file.
 */
Number Address(bool metadata, Number offset, bool logged = false) noexcept;

/**
 * @brief Register the wrapper VFS once without changing the system default.
 * @return Process-lifetime VFS name.
 */
const char* RegisterContainer();

/**
 * @brief Recover the borrowed container for the main metadata database.
 * @param db Open SQLite connection borrowed for this call.
 * @return Borrowed storage valid until the database closes.
 */
Container& Backing(Database& db);

#ifndef STRATA_NO_METADATA
/**
 * @brief Open the shared striped adapter without creating a SQLite database connection.
 * @param name VFS filename retained by the caller through CloseLogFile.
 * @param file Receives an exclusive wrapper on success, otherwise null.
 * @param stream Optional locked workspace stream supplied by the outer directory.
 * @param create Allow creation on ordinary opens, never on inspection.
 * @return SQLite VFS status.
 */
int OpenLogFile(
    const char*    name,
    sqlite3_file*& file,
    sqlite3_file*  stream = nullptr,
    bool           create = true);

/**
 * @brief Release the exclusive host lock and the wrapper allocation.
 * @param file Log volume descriptor or null.
 */
void CloseLogFile(sqlite3_file* file) noexcept;
#endif

}

#endif
