/**
 * @file pages.cc
 * @brief Sparse immutable pages with lossless compression and verified sharing.
 */

#include "pages.h"

#include "arena.h"
#include "byte-scan.h"
#include "cipher.h"
#include "container.h"
#include "history.h"
#include "links.h"
#include "page-hash.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace XOS::Strata::Detail {

namespace {

/**
 * @brief Compute the same candidate key for one arbitrary prefix or patch.
 * @param bytes Borrowed plaintext.
 * @return Stable fingerprint, followed by a byte comparison before sharing.
 */
Number Fingerprint(ByteView bytes) {
    return Fingerprints<1>(bytes, bytes.size()).front();
}

/**
 * @brief Negative raw sizes encode a bounded delta depth and a 24-bit page offset.
 */
constexpr Number kDeltaUnit = 1LL << 24;

/**
 * @brief Decode the chain length from a negative payload tag without signed overflow.
 * @param tag Raw payload length, zero for ciphertext or negative for a delta.
 * @return Number of delta records above the base page.
 */
Number Depth(Number tag) noexcept {
    return tag < 0 ? static_cast<Number>((0 - static_cast<std::uint64_t>(tag)) / kDeltaUnit) : 0;
}

/**
 * @brief Read an ordinary payload and verify its original size and fingerprint.
 * @param engine Locked storage state borrowed for this operation.
 * @param row Current metadata row containing the payload location.
 * @param slices Optional candidate only for an ordinary descriptor read.
 * @param page Logical page number for the candidate.
 * @param encoded Destination for an independent compressed frame after verification.
 * @return Verified bytes before zero extension.
 */
Bytes Decode(
    Engine&      engine,
    const Row&   row,
    SliceRecord* slices  = nullptr,
    Number       page    = -1,
    Bytes*       encoded = nullptr) {
    auto       data = Fetch(engine, row.Int(1), row.Int(4));
    const auto tag  = row.Int(2);
    const auto size = SpanIndex::Length(tag);
    auto&      db   = engine.db_;
    if (db.error_ || size <= 0 || size > engine.options_.page_size_ ||
        data.size() > static_cast<std::size_t>(size)) {
        db.Fail(EIO);
        return {};
    }
    bool checkpoint = slices && tag == size && size > static_cast<Number>(SliceRecord::width_) &&
                      SliceRecord::Supports(engine.options_.page_size_);
    /*
     * A checked extent can carry independent starting states even across
     * commits. Require the current row to name the same bytes and final
     * fingerprint. This never substitutes a cached value for a disk read.
     */
    const bool known =
        checkpoint && slices->page_ == page && slices->offset_ == row.Int(1) &&
        slices->length_ == size && slices->stored_ == data.size() &&
        slices->states_[(size - 1) / SliceRecord::width_] == static_cast<std::uint64_t>(row.Int(3));
    if (slices) {
        slices->page_         = -1;
        slices->length_       = static_cast<std::uint32_t>(size);
        slices->stored_       = static_cast<std::uint32_t>(data.size());
        slices->ends_.front() = 0;
    }
    if (tag >= SpanIndex::unit_) {
        if (!SpanIndex::Decode(engine, row, data)) {
            db.Fail(EIO);
            return {};
        }
    } else if (data.size() < static_cast<std::size_t>(size)) {
#ifdef STRATA_NO_COMPRESSION
        db.Fail(ENOTSUP);
        return {};
#else
        Bytes     plain(size);
        const int error =
            engine.codec_.Decode(data, plain, engine.options_, checkpoint ? slices : nullptr);
        checkpoint = checkpoint && slices->ends_.front() != 0;
        if (error) {
            db.Fail(error);
            return {};
        }
        data.swap(plain);
        if (encoded) {
            encoded->swap(plain);
        }
#endif
    }

    /*
     * Save intermediate states of the same hash while doing the mandatory
     * complete-page comparison. A failed read must never publish a record.
     */
    if (checkpoint) {
        const bool valid =
            known ? VerifyIntervals(data, *slices, 0)
                  : Fingerprints<1, true>(data, data.size(), {slices}).front() == row.Int(3);
        if (!valid) {
            db.Fail(EIO);
            return {};
        }
        slices->epoch_  = engine.epoch_.load(std::memory_order_relaxed);
        slices->offset_ = row.Int(1);
        slices->page_   = page;
    } else if (Fingerprint(data) != row.Int(3)) {
        if (encoded) {
            encoded->clear();
        }
        db.Fail(EIO);
        return {};
    }
    return data;
}

/**
 * @brief Each patch stores the source offset, length, destination and expected checksum.
 */
using Patch   = std::array<Number, 4>;
using Patches = std::array<Patch, kDeltaLimit>;

/**
 * @brief Follow a bounded delta chain while validating every predecessor.
 * @param engine Locked volume.
 * @param id Top payload identity.
 * @param row Top payload on entry, raw base on success.
 * @param patches Destination in oldest-to-newest order.
 * @return Positive depth, or minus one for an invalid or incomplete chain.
 */
Number ResolveDeltas(Engine& engine, Number id, Row& row, Patches& patches) {
    STRATA_IO_STAGE(MAP);

    auto&      db    = engine.db_;
    const auto depth = Depth(row.Int(2));
    if (!depth || depth > kDeltaLimit) {
        return -1;
    }

    /*
     * Descending identities and exact depth tags rule out cycles. Check
     * the tag before negation and every range before pointer arithmetic.
     */
    for (Number i = depth; i > 0; --i) {
        const auto tag = row.Int(2);
        if (Depth(tag) != i || row.Int(4) <= 0) {
            return -1;
        }
        const auto start = (-tag) % kDeltaUnit;
        if (row.Int(4) > engine.options_.page_size_ - start) {
            return -1;
        }
        patches[i - 1] = {row.Int(1), row.Int(4), start, row.Int(3)};
        if (!db.Read(Data(Table::BASE, id), row) || row.Value().size() != 8 || row.Int() <= 0 ||
            row.Int() >= id) {
            return -1;
        }
        id = row.Int();
        if (!db.Read(Data(Table::PAYLOAD, id), row) || row.Value().size() != 40) {
            return -1;
        }
    }
    return depth;
}

/**
 * @brief Fetch physically adjacent edits in runs of at most one page.
 * @param engine Locked reader without a pending output run.
 * @param output Unpublished base bytes, already extended to cover each destination.
 * @param edits Checked page-relative or group-relative edits in replay order.
 * @return Host status. The caller must discard all output on failure.
 */
int ApplyPatches(Engine& engine, std::span<unsigned char> output, std::span<const Patch> edits) {
    auto&      scratch = engine.compressed_;
    const auto span    = engine.options_.page_size_;
    while (!edits.empty()) {
        const auto offset = edits.front()[0];
        if (offset < 0 || offset >= engine.tail_) {
            return SQLITE_IOERR;
        }
        Number      total = 0;
        std::size_t count = 0;
        for (const auto& patch : edits) {
            const auto [source, size, start, checksum] = patch;
            if (source != offset + total || size > span - total) {
                break;
            }
            if (size <= 0 || size > engine.tail_ - source || start < 0 ||
                start > static_cast<Number>(output.size()) - size) {
                return SQLITE_IOERR;
            }
            total += size;
            ++count;
        }
        if (!count) {
            return SQLITE_IOERR;
        }

        /*
         * Adjacent extents can still describe overlapping edits. Retain
         * their original order and verify each original checksum separately.
         */
        scratch.resize(total);
        const auto status =
            Backing(engine.db_)
                .Transfer(false, false, scratch.data(), static_cast<int>(total), offset);
        if (status != SQLITE_OK) {
            return status;
        }
        for (const auto& [source, size, start, checksum] : edits.first(count)) {
            const auto bytes = ByteView(scratch).subspan(source - offset, size);
            if (Fingerprint(bytes) != checksum) {
                return SQLITE_IOERR;
            }
            std::memcpy(output.data() + start, bytes.data(), bytes.size());
        }
        edits = edits.subspan(count);
    }
    return SQLITE_OK;
}

/**
 * @brief Resolve ordinary page deltas from oldest to newest without recursive row allocations.
 * @param engine Locked reader or transaction.
 * @param id Current payload identity.
 * @param row Payload record overwritten with each predecessor.
 * @param range Optional interval eligible for a read from a single verified patch.
 * @return Verified bytes or an empty vector on direct delivery or failure.
 */
Bytes Replay(Engine& engine, Number id, Row& row, PageRange* range = nullptr) {
    Patches    patches;
    auto&      db    = engine.db_;
    const auto depth = ResolveDeltas(engine, id, row, patches);
    if (depth < 0) {
        db.Fail(EIO);
        return {};
    }

    /*
     * Inspect the newest overlapping patch first. Partial coverage requires
     * full replay, even if an older patch would cover the entire request.
     * Verify the whole selected patch before touching the caller's buffer.
     */
    if (range && !range->output_.empty()) {
        for (Number i = depth; i > 0; --i) {
            const auto [offset, size, start, checksum] = patches[i - 1];
            const auto first                           = static_cast<std::size_t>(start);
            const auto end                             = static_cast<std::size_t>(start + size);
            const auto count                           = range->output_.size();
            if (range->start_ >= end || (range->start_ < first && count <= first - range->start_)) {
                continue;
            }
            if (range->start_ < first || count > end - range->start_) {
                break;
            }
            const auto patch = Fetch(engine, offset, size);
            if (db.error_ || Fingerprint(patch) != checksum) {
                db.Fail(EIO);
                return {};
            }
            std::memcpy(range->output_.data(), patch.data() + (range->start_ - first), count);
            range->served_ = true;
            return {};
        }
    }

    /*
     * A base may omit a zero suffix. Resize with zeros before applying each patch.
     */
    SliceRecord* checkpoints = nullptr;
    Number       base        = -1;
#ifndef STRATA_NO_CACHE
    if (range && engine.payload_slices_.Active() && engine.Output().empty()) {
        /*
         * Only the immutable base owns these checkpoints. A later patch
         * changes the visible bytes and is always validated independently.
         */
        base = Field(row.Key(), 1);
        checkpoints =
            engine.payload_slices_.Slot(base, engine.epoch_.load(std::memory_order_relaxed));
        range->expensive_ = row.Int(2) > row.Int(4);
    }
#endif
    auto bytes = Decode(engine, row, checkpoints, base);
    if (range && depth > 1 && engine.Output().empty() && !db.error_) {
        auto edits = std::span(patches).first(depth);
        for (const auto& patch : edits) {
            const auto end = static_cast<std::size_t>(patch[2] + patch[1]);
            if (end > bytes.size()) {
                bytes.resize(end);
            }
        }
        if (!db.Check(ApplyPatches(engine, bytes, edits))) {
            return {};
        }
        return bytes;
    }
    for (Number i = 0; i < depth && !db.error_; ++i) {
        auto [offset, size, start, checksum] = patches[i];
        auto patch                           = Fetch(engine, offset, size);
        if (db.error_ || Fingerprint(patch) != checksum) {
            db.Fail(EIO);
            return {};
        }
        auto end = static_cast<std::size_t>(start + size);
        if (bytes.size() < end) {
            bytes.resize(end);
        }
        std::memcpy(bytes.data() + start, patch.data(), patch.size());
    }
    return bytes;
}

/**
 * @brief Share an identical ordinary page or allocate a new optional compressed payload.
 * @param engine Locked storage state borrowed for this operation.
 * @param bytes Borrowed page bytes.
 * @param fingerprint Precomputed fingerprint for these exact bytes.
 * @param pinned Source belongs to one deferred file until the end of its merge.
 * @param frame Optional independent compressed frame decoded into these exact bytes.
 * @param location Receives a direct extent for a new independent payload.
 * @param checkpoints Intermediate states of this exact plaintext from the writer.
 * @return Row identifier of the shared payload.
 */
Number Intern(
    Engine&                             engine,
    ByteView                            bytes,
    Number                              fingerprint,
    bool                                pinned      = false,
    ByteView                            frame       = {},
    PageLocation*                       location    = nullptr,
    [[maybe_unused]] const SliceRecord* checkpoints = nullptr) {
    STRATA_IO_STAGE(PAGE);

    auto& db = engine.db_;
#ifndef STRATA_NO_DEDUPLICATION
    Number match = 0;
    db.Scan(Data(Table::HASH, fingerprint, bytes.size()), [&](const Row& candidate) {
        auto id = Field(candidate.Key(), 17);
        Row  row;
        if (!db.Need(Data(Table::PAYLOAD, id), row, 40)) {
            return false;
        }
        if (std::ranges::equal(Decode(engine, row), bytes)) {
            match = id;
            return false;
        }
        return true;
    });
    if (match || db.error_) {
        return match;
    }
#endif

    /*
     * Reuse scratch capacity across writes. The candidate cannot outlive this call.
     */
    auto& compressed = engine.compressed_;
    compressed.clear();
    if (!frame.empty()) {
        compressed.assign(frame.begin(), frame.end());
    }
#ifndef STRATA_NO_COMPRESSION
    else if (engine.options_.compression_) {
        const int error = engine.codec_.Encode(bytes, compressed, engine.options_);
        if (error) {
            db.Fail(error);
            return 0;
        }
    }
#endif
    const auto id    = NewId(engine);
    Number     parts = 0;
#ifndef STRATA_NO_DEDUPLICATION
    if (engine.options_.packed_log_ && engine.options_.span_deduplication_ && !db.error_) {
        parts = engine.spans_.Encode(engine, id, bytes, compressed);
    }
#endif
    if (db.error_) {
        return 0;
    }
    const auto tag = static_cast<Number>(bytes.size()) + parts * SpanIndex::unit_;
    auto       stored =
        !compressed.empty() && compressed.size() < bytes.size() ? ByteView(compressed) : bytes;
    auto offset = Allocate(engine, stored, pinned && stored.data() == bytes.data());
    if (location && !parts) {
        location->offset_      = offset;
        location->stored_      = static_cast<std::uint32_t>(stored.size());
        location->fingerprint_ = fingerprint;
    }
    db.Put(Data(Table::PAYLOAD, id), Data(0, offset, tag, fingerprint, stored.size()));
    db.Put(Data(Table::HASH, fingerprint, bytes.size(), id));
    db.Put(Data(Table::OFFSET, offset), Data(id));

#ifndef STRATA_NO_CACHE
    /*
     * Prime only independent immutable payloads. These unpublished hints
     * carry no authority over visibility. A reader must first resolve the
     * committed row and validate its identity, address, lengths and hash.
     * Abort discards these hints. A disconnected engine rejects all reads.
     */
    if (checkpoints && !parts && !db.error_) {
        const auto epoch = engine.epoch_.load(std::memory_order_relaxed);
        if (auto* slot = engine.payload_slices_.Slot(id, epoch + 1)) {
            slot->page_         = -1;
            slot->length_       = static_cast<std::uint32_t>(bytes.size());
            slot->stored_       = static_cast<std::uint32_t>(stored.size());
            slot->ends_.front() = 0;
            bool independent    = stored.size() == bytes.size();
#if defined(STRATA_HAS_ZSTD) && !defined(STRATA_NO_COMPRESSION)
            if (!independent && engine.options_.zstd_) {
                independent = PageCodec::IndexFrames(stored, *slot);
            }
#endif
            if (independent) {
                slot->states_ = checkpoints->states_;
                slot->epoch_  = epoch + 1;
                slot->offset_ = offset;
                slot->page_   = id;
            }
        }
    }
#endif
    return id;
}

}

/**
 * @brief Require a direct, verified base for every composite span.
 * @param engine Locked volume.
 * @param id Previously allocated payload identifier.
 * @param required Reject an invalid persistent edge, but tolerate an obsolete hint.
 * @return Checked bytes or an empty result for stale hints and storage failures.
 */
Bytes ReadDirectPage(Engine& engine, Number id, bool required) {
    Row   row;
    auto& db = engine.db_;
    if (!db.Read(Data(Table::PAYLOAD, id), row) || row.Value().size() != 40 || row.Int() <= 0 ||
        row.Int(2) <= 0 || row.Int(2) > engine.options_.page_size_) {
        if (required) {
            db.Fail(EIO);
        }
        return {};
    }
    return Decode(engine, row);
}

/**
 * @brief Read the covering slices and verify the rolling hash before exposing their bytes.
 * @param engine Locked reader with the same file revision and transaction epoch.
 * @param entry Previously verified raw page or sequence of independent frames.
 * @param start In-page byte position.
 * @param count Requested byte count within the page.
 * @param output Destination left untouched on an I/O or checksum error.
 * @return True on success. A false result sets a sticky database error.
 */
bool ReadSlices(
    Engine&            engine,
    const SliceRecord& entry,
    std::size_t        start,
    std::size_t        count,
    unsigned char*     output) {
    STRATA_IO_STAGE(PAGE);

    const auto span   = engine.options_.page_size_;
    auto&      db     = engine.db_;
    const auto frames = entry.ends_.front() != 0;
    const auto stored = entry.stored_;
    if (!SliceRecord::Supports(span) || entry.length_ > span || !count || start >= entry.length_ ||
        count > entry.length_ - start || entry.page_ < 0 || entry.offset_ < 0 || !stored ||
        stored > entry.length_ || frames != (stored < entry.length_) ||
        entry.offset_ > engine.tail_ - stored ||
        entry.epoch_ != engine.epoch_.load(std::memory_order_relaxed) || (entry.epoch_ & 1) ||
        !engine.Output().empty()) {
        db.Fail(EIO);
        return false;
    }

    /*
     * Bound the endpoint before calculating the inclusive slice indices.
     */
    constexpr auto kWidth = SliceRecord::width_;
    const auto     unit   = frames ? SliceRecord::frame_bytes_ : kWidth;
    const auto     begin  = start / unit;
    const auto     end    = (start + count - 1) / unit;
    const auto     first  = begin * (unit / kWidth);
    const auto     stop   = std::min<std::size_t>((end + 1) * unit, entry.length_);
    const auto     size   = stop - begin * unit;
    auto&          bytes  = engine.page_;
    bytes.resize(size);
    if (frames) {
#ifdef STRATA_HAS_ZSTD
        if (!engine.options_.zstd_) {
            db.Fail(EIO);
            return false;
        }

        /*
         * Only the covering frames are fetched. Validate offsets before
         * subtraction and verify every decoded slice prior to copying out.
         */
        const auto lo = begin ? entry.ends_[begin - 1] : 0;
        const auto hi = entry.ends_[end];
        if (hi <= lo || hi > stored) {
            db.Fail(EIO);
            return false;
        }
        auto& input = engine.compressed_;
        input.resize(hi - lo);
        if (!db.Check(
                Backing(db).Transfer(false, false, input.data(), hi - lo, entry.offset_ + lo))) {
            return false;
        }
        if (const auto error = engine.codec_.Decode(input, bytes, engine.options_)) {
            db.Fail(error);
            return false;
        }
#else
        db.Fail(ENOTSUP);
        return false;
#endif
    } else {
        const auto offset = entry.offset_ + static_cast<Number>(first * kWidth);
        if (!db.Check(
                Backing(db).Transfer(false, false, bytes.data(), static_cast<int>(size), offset))) {
            return false;
        }
    }

    /*
     * Every covered slice must reproduce its saved end state, starting
     * from the state before the first requested byte range.
     */
    if (!VerifyIntervals(bytes, entry, first)) {
        db.Fail(EIO);
        return false;
    }
    std::memcpy(output, bytes.data() + start % unit, count);
#ifndef STRATA_NO_PERF
    if (current_profile) {
        ++current_profile->slice_hits_;
    }
#endif
    return true;
}

/**
 * @brief Read and validate an ordinary stored page or delta chain without consulting file caches.
 * @param engine Locked volume.
 * @param id Payload identifier.
 * @param entry Ordinary payload record. May be replaced by its base during replay.
 * @return True on a successful decode and checksum comparison.
 */
bool VerifyPayload(Engine& engine, Number id, Row& entry) {
    const auto decoded = entry.Int(2) < 0 ? Replay(engine, id, entry) : Decode(engine, entry);
    return !engine.db_.error_ && !decoded.empty();
}

#ifndef STRATA_NO_COMPRESSION
namespace {

/**
 * @brief Expand a contiguous run of independent frames in the existing read window.
 * @param engine Locked reader owning the codec and one page of scratch space.
 * @param data Unpublished group containing encoded payloads at the beginning.
 * @param starts Per-page relative input offsets followed by the total stored size.
 * @param records Unpublished page indices receiving any independent frame boundaries.
 * @param span Exact logical length of each page.
 * @return False on any decoder error, leaving the speculative window unpublished.
 */
bool ExpandGroup(
    Engine&                                        engine,
    unsigned char*                                 data,
    const std::array<std::size_t, kPageGroup + 1>& starts,
    const std::array<SliceRecord*, kPageGroup>&    records,
    std::size_t                                    span) {
    /*
     * Every stored length is at most one page. Expanding backward preserves
     * all unread frames. A decoder must never see overlapping input and output.
     */
    for (std::size_t i = kPageGroup; i-- > 0;) {
        const auto  size        = starts[i + 1] - starts[i];
        auto* const destination = data + i * span;
        const auto* source      = data + starts[i];
        if (size == span) {
            if (source != destination) {
                std::memmove(destination, source, span);
            }
            continue;
        }
        if (starts[i + 1] > i * span) {
            engine.compressed_.assign(source, source + size);
            source = engine.compressed_.data();
        }
        if (engine.codec_.Decode(
                {source, size},
                {destination, span},
                engine.options_,
                span == 65536 ? records[i] : nullptr)) {
            return false;
        }
    }
    return true;
}

}
#endif

/**
 * @brief Verify adjacent ordinary pages in parallel after observing sequential reads.
 * @param engine Locked reader with an even write epoch.
 * @param path Current visible file.
 * @param version Exact file revision.
 * @param page First logical page to fetch.
 * @param index Current revision's bounded checkpoint table and read-ahead buffer.
 * @return Verified page start or null when the caller must service only its own request.
 */
const unsigned char*
LoadGroup(Engine& engine, View path, Number version, Number page, SliceIndex& index) {
    STRATA_IO_STAGE(PAGE);

    /*
     * Resolve one layout leaf. Require adjacent, independently encoded full
     * base pages even when visible pages carry additional edits.
     */
    const auto                     span   = engine.options_.page_size_;
    const auto                     length = static_cast<Number>(kPageGroup) * span;
    std::array<Number, kPageGroup> ids{}, expected{};
    if (!SliceRecord::Supports(span) || !ResolvePages(engine, path, version, page, ids)) {
        return nullptr;
    }
    std::array<Patch, kPageGroup * kDeltaLimit> patches;
    std::size_t                                 patchCount = 0;
    std::array<Number, kPageGroup>              depths{};
    std::array<std::size_t, kPageGroup + 1>     starts{};
    Number                                      offset = 0;
    Row                                         row;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        if (!ids[i] || !engine.db_.Read(Data(Table::PAYLOAD, ids[i]), row) ||
            row.Value().size() != 40) {
            return nullptr;
        }
        if (row.Int(2) < 0) {
            Patches pageEdits;
            depths[i] = ResolveDeltas(engine, ids[i], row, pageEdits);
            for (Number j = 0; j < depths[i]; ++j) {
                auto& patch = patches[patchCount++];
                patch       = pageEdits[j];
                patch[2] += static_cast<Number>(i) * span;
            }
        }
        const auto stored  = row.Int(4);
        const auto address = row.Int(1);
        if (depths[i] < 0 || row.Int(2) != span || stored <= 0 || stored > span || address < 0 ||
            address > engine.tail_ - stored) {
            return nullptr;
        }
        if (stored != span) {
#ifdef STRATA_NO_COMPRESSION
            return nullptr;
#else
            if (!engine.options_.compressed_readahead_) {
                return nullptr;
            }
#endif
        }
        if (!i) {
            offset = address;
        } else if (address - offset != static_cast<Number>(starts[i])) {
            return nullptr;
        }
        starts[i + 1] = starts[i] + static_cast<std::size_t>(stored);
        expected[i]   = row.Int(3);
    }

    /*
     * A speculative I/O or checksum error must not poison a request for
     * an earlier healthy page. Retry just the caller's page on this path.
     */
    auto* data = index.Prepare();
    if (!data ||
        Backing(engine.db_).Transfer(false, false, data, static_cast<int>(starts.back()), offset) !=
            SQLITE_OK) {
        return nullptr;
    }
    /*
     * Collect frame boundaries while expanding the window in place. Never
     * publish a candidate before all page fingerprints and patches agree.
     */
    std::array<SliceRecord*, kPageGroup> records{};
    for (std::size_t i = 0; i < records.size(); ++i) {
        auto& record          = records[i];
        record                = index.Slot(page + static_cast<Number>(i));
        record->page_         = -1;
        record->ends_.front() = 0;
        const auto size       = starts[i + 1] - starts[i];
        record->length_       = static_cast<std::uint32_t>(span);
        record->stored_       = static_cast<std::uint32_t>(size);
    }
#ifndef STRATA_NO_COMPRESSION
    const bool compressed = starts.back() != static_cast<std::size_t>(length);
    if (compressed && !ExpandGroup(engine, data, starts, records, static_cast<std::size_t>(span))) {
        return nullptr;
    }
#endif
    const ByteView view(data, static_cast<std::size_t>(length));
    if (Fingerprints<kPageGroup, true>(view, span, records) != expected) {
        return nullptr;
    }

    /*
     * Reconstruct edited pages directly inside the unpublished window.
     * A bad patch invalidates the entire speculative read. Base checkpoints
     * cannot stand in for the final contents of a page with deltas.
     */
    if (patchCount && ApplyPatches(
                          engine,
                          {data, static_cast<std::size_t>(length)},
                          std::span(patches).first(patchCount)) != SQLITE_OK) {
        return nullptr;
    }

    /*
     * All four pages agreed with their persisted hashes. Publish them
     * together under the same lock that excludes writes and collection.
     */
    const auto epoch = engine.epoch_.load(std::memory_order_relaxed);
    for (std::size_t i = 0; i < records.size(); ++i) {
        /*
         * A base with additional edits cannot represent the visible page.
         */
        const auto& record = *records[i];
        if (depths[i] || (record.stored_ != record.length_ && !record.ends_.front())) {
            continue;
        }
        records[i]->epoch_  = epoch;
        records[i]->offset_ = offset + static_cast<Number>(starts[i]);
        records[i]->page_   = page + static_cast<Number>(i);
#ifndef STRATA_NO_CACHE
        if (auto* slot = engine.payload_slices_.Slot(ids[i], epoch)) {
            *slot       = *records[i];
            slot->page_ = ids[i];
        }
#endif
    }
    index.Publish(page);
#ifndef STRATA_NO_PERF
    if (current_profile) {
        ++current_profile->read_groups_;
#ifndef STRATA_NO_COMPRESSION
        current_profile->compressed_groups_ += compressed;
#endif
        if (std::ranges::any_of(depths, [](auto depth) { return depth > 0; })) {
            ++current_profile->delta_groups_;
        }
    }
#endif
    return data;
}

/**
 * @brief Publish adjacent ordinary pages in order using the existing per-page representation.
 * @param engine Current writer.
 * @param path Canonical file name.
 * @param page First logical page.
 * @param bytes Exactly kPageGroup complete ordinary pages in logical order.
 * @param pinned True only for a deferred file whose source stays fixed through FlushContent.
 * @return False without side effects if any page requires trailing zero trimming.
 */
bool StoreGroup(Engine& engine, const std::string& path, Number page, ByteView bytes, bool pinned) {
    STRATA_IO_STAGE(PAGE);

    const auto span = static_cast<std::size_t>(engine.options_.page_size_);
    if (bytes.size() != kPageGroup * span) {
        return false;
    }
    for (std::size_t i = 1; i <= kPageGroup; ++i) {
        if (!bytes[i * span - 1]) {
            return false;
        }
    }
    std::array<SliceRecord*, kPageGroup> hints{};
#ifndef STRATA_NO_CACHE
    std::array<SliceRecord, kPageGroup> records;
    if (engine.payload_slices_.Active() && SliceRecord::Supports(span)) {
        for (std::size_t i = 0; i < kPageGroup; ++i) {
            hints[i] = &records[i];
        }
    }
#endif
    const auto hashes = hints.front() ? Fingerprints<kPageGroup, true>(bytes, span, hints)
                                      : Fingerprints<kPageGroup>(bytes, span);
    for (std::size_t i = 0; i < kPageGroup && !engine.db_.error_; ++i) {
        const auto id =
            Intern(engine, bytes.subspan(i * span, span), hashes[i], pinned, {}, nullptr, hints[i]);
        if (!engine.db_.error_) {
            MapPage(engine, path, page + static_cast<Number>(i), id, false);
        }
    }
    return true;
}

/**
 * @brief Retain a small ordinary overwrite as a checked delta on an existing page.
 * @param engine Current writer with inherited block links.
 * @param path Absolute path of the ordinary file.
 * @param page Logical page number.
 * @param start Byte offset inside the page.
 * @param bytes Nonempty replacement bytes contained in the same page.
 * @param remaining Upper bound on edits still to append, including this one.
 * @return True if handled or failed, false when the caller must materialize a full page.
 */
bool StoreDelta(
    Engine&            engine,
    const std::string& path,
    Number             page,
    Number             start,
    ByteView           bytes,
    Number             remaining) {
    STRATA_IO_STAGE(PAGE);

    /*
     * Leave full-page deduplication and compression in charge of large writes.
     * Detached files have no history. Avoid pinning parents for those writes.
     */
    if (engine.options_.retention_ <= 1 || !path.starts_with('/') ||
        bytes.size() > static_cast<std::size_t>(engine.options_.page_size_ / 8)) {
        return false;
    }
    auto&    db = engine.db_;
    DeltaMap delta;
    Number   base = 0;
    if (!ResolvePages(engine, path, engine.seq_, page, {&base, 1}, &delta) || !base) {
        return db.error_ != 0;
    }
    Row row;
    if (!db.Need(Data(Table::PAYLOAD, base), row, 40)) {
        return true;
    }
    auto depth = Depth(row.Int(2));
    if (row.Int() <= 0 || row.Int() == kMax) {
        db.Fail(EIO);
        return true;
    }
    /*
     * If the whole run cannot fit, materialize once from the original
     * chain. Do not append a prefix that would immediately be read back.
     */
    if (remaining < 1 || remaining > kDeltaLimit - depth || !row.Int(2)) {
        return false;
    }

    /*
     * Charge the new leaf edge once. MapPage transfers the original base
     * reference or acquires a new one when the inherited leaf is shared.
     */
    auto id     = NewId(engine);
    auto offset = Allocate(engine, bytes);
    if (!db.error_) {
        auto tag = -((depth + 1) * kDeltaUnit + start);
        db.Put(Data(Table::PAYLOAD, id), Data(1, offset, tag, Fingerprint(bytes), bytes.size()));
        db.Put(Data(Table::OFFSET, offset), Data(id));
        db.Put(Data(Table::BASE, id), Data(base));
        MapPage(engine, path, page, id, false, &delta);
    }
    return true;
}

/**
 * @brief Read a sparse page and verify its payload when present.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param version Exact revision owning the page links, resolved before this call.
 * @param page Zero-based logical page number.
 * @param id Public key identifier, empty for an ordinary page.
 * @param slices Optional destination for a validated prefix's intermediate hashes.
 * @param encoded Optional owner for a verified independent compressed frame.
 * @param location Optional physical location of an independently verified full page.
 * @param range Optional ordinary read. A served range must never enter the full-page LRU.
 * @return Decoded prefix, empty for a hole, a directly served range or failure.
 */
Bytes Load(
    Engine&            engine,
    const std::string& path,
    Number             version,
    Number             page,
    const std::string& id,
    SliceRecord*       slices,
    Bytes*             encoded,
    PageLocation*      location,
    PageRange*         range) {
    STRATA_IO_STAGE(PAGE);

    auto& db      = engine.db_;
    auto  payload = ResolvePage(engine, path, version, page);
    Row   row;
    if (!payload || !db.Need(Data(Table::PAYLOAD, payload), row, 40)) {
        return {};
    }
    if (!id.empty()) {
        if (!engine.keys_) {
            db.Fail(ENOTSUP);
            return {};
        }
        auto encrypted = Fetch(engine, row.Int(1), row.Int(4));
        if (db.error_) {
            return {};
        }
        auto plain = Crypt(db, *engine.keys_, id, encrypted, false);
        if (plain.size() > static_cast<std::size_t>(engine.options_.page_size_)) {
            db.Fail(EIO);
            return {};
        }
        return plain;
    }
    if (row.Int(2) < 0) {
        return Replay(engine, payload, row, range);
    }
#ifndef STRATA_NO_CACHE
    /*
     * A payload ID is scoped to its volume generation. Check the physical
     * location, lengths and final hash as well. A request spanning
     * implicit zeros falls back to the ordinary zero-extending read.
     */
    bool shared = false;
    if (range && engine.payload_slices_.Active() && row.Int(2) <= engine.options_.page_size_ &&
        row.Int(2) > static_cast<Number>(SliceRecord::width_) && row.Int(4) > 0 &&
        row.Int(4) <= row.Int(2) && SliceRecord::Supports(engine.options_.page_size_) &&
        engine.Output().empty()) {
        const auto epoch = engine.epoch_.load(std::memory_order_relaxed);
        if (auto* slot = engine.payload_slices_.Slot(payload, epoch)) {
            const auto last = (static_cast<std::size_t>(row.Int(2)) - 1) / SliceRecord::width_;
            if (slot->page_ == payload && slot->offset_ == row.Int(1) &&
                slot->stored_ == row.Int(4) && slot->length_ == row.Int(2) &&
                range->start_ + range->output_.size() <= slot->length_ &&
                slot->states_[last] == static_cast<std::uint64_t>(row.Int(3)) &&
                range->output_.size() <= static_cast<std::size_t>(row.Int(2) / 2)) {
                /*
                 * GC or a later transaction may have advanced the epoch.
                 * The current row above still names this exact extent. Each
                 * decoded slice is verified again before delivery.
                 */
                slot->epoch_   = epoch;
                range->served_ = ReadSlices(
                    engine, *slot, range->start_, range->output_.size(), range->output_.data());
                return {};
            }
            shared = true;
            slices = slot;
            page   = payload;
        }
    }
#endif
    auto result = Decode(engine, row, slices, page, encoded);
#ifndef STRATA_NO_CACHE
    if (range && engine.payload_slices_.Active() && !db.error_) {
        range->indexed_   = shared && slices->page_ == payload;
        range->expensive_ = row.Int(2) > row.Int(4) && result.size() >= 4 * SliceRecord::width_;
    }
#endif
    if (location && !db.error_ && row.Int(2) < SpanIndex::unit_) {
        location->offset_      = row.Int(1);
        location->fingerprint_ = row.Int(3);
        location->stored_      = static_cast<std::uint32_t>(row.Int(4));
        location->size_        = static_cast<std::uint32_t>(result.size());
    }
    return result;
}

/**
 * @brief Store a complete ordinary file after publishing a revision without links.
 * @param engine Exclusive writer.
 * @param path Canonical live path.
 * @param bytes Verified final contents of the only page.
 * @param fingerprint Fingerprint of the complete logical image.
 * @param frame Optional encoded source of the same image.
 * @return Direct payload address when it covers the complete file, otherwise an empty hint.
 */
[[nodiscard]] PageLocation
StoreReplacement(Engine& engine, View path, ByteView bytes, Number fingerprint, ByteView frame) {
    if (!bytes.empty() && !bytes.back()) {
        bytes = bytes.first(StoredPrefix(bytes));
        if (!bytes.empty()) {
            MapReplacement(engine, path, Intern(engine, bytes, Fingerprint(bytes)));
        }
        return {};
    }
    PageLocation location;
    if (!bytes.empty()) {
        MapReplacement(engine, path, Intern(engine, bytes, fingerprint, false, frame, &location));
    }
    return location;
}

/**
 * @brief Copy only the touched segment and leaf maps before replacing a page.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param page Zero-based logical page number.
 * @param bytes Borrowed page bytes. Trailing zeroes are omitted on disk.
 * @param id Public key identifier, empty for an ordinary page.
 * @param truncate Drop later pages within this segment.
 */
void Store(
    Engine&            engine,
    const std::string& path,
    Number             page,
    ByteView           bytes,
    const std::string& id,
    bool               truncate) {
    STRATA_IO_STAGE(PAGE);

    auto& db = engine.db_;
    if (!bytes.empty() && !bytes.back()) {
        bytes = bytes.first(StoredPrefix(bytes));
    }

    /*
     * Protected payloads have no fingerprint and never enter the deduplication index.
     */
    Number payload = 0;
    if (!bytes.empty()) {
        if (id.empty()) {
#ifndef STRATA_NO_CACHE
            if (engine.payload_slices_.Active() && bytes.size() > SliceRecord::width_ &&
                bytes.size() <= static_cast<std::size_t>(engine.options_.page_size_) &&
                SliceRecord::Supports(engine.options_.page_size_)) {
                SliceRecord hint;
                const auto  hash = Fingerprints<1, true>(bytes, bytes.size(), {&hint}).front();
                payload          = Intern(engine, bytes, hash, false, {}, nullptr, &hint);
            } else
#endif
            {
                payload = Intern(engine, bytes, Fingerprint(bytes));
            }
        } else {
            if (!engine.keys_) {
                db.Fail(ENOTSUP);
                return;
            }
            auto ciphertext = Crypt(db, *engine.keys_, id, bytes, true);
            if (db.error_) {
                return;
            }
            auto start = Allocate(engine, ciphertext);
            payload    = NewId(engine);
            db.Put(Data(Table::PAYLOAD, payload), Data(0, start, 0, 0, ciphertext.size()));
            db.Put(Data(Table::OFFSET, start), Data(payload));
        }
    }
    if (!db.error_) {
        MapPage(engine, path, page, payload, truncate);
    }
}

/**
 * @brief Truncate shared maps safely and preserve sparse zero extension.
 * @param engine Locked storage state borrowed for this operation.
 * @param path Absolute path within the volume.
 * @param size New logical byte length.
 * @param allowWal Permit a recoverable WAL append for non-synchronous descriptions.
 */
void Resize(Engine& engine, const std::string& path, Number size, bool allowWal) {
    if (size < 0 || size > engine.options_.max_file_size_) {
        engine.db_.Fail(size < 0 ? EINVAL : EFBIG);
        return;
    }

    /*
     * Preserve the old revision as the source of all unaffected references.
     */
    auto info = Get(engine, path);
    if (engine.db_.error_ || IsDirectory(info)) {
        engine.db_.Fail(EISDIR);
        return;
    }

    if (size == info.size_) {
        return;
    }

    /*
     * A private copy of the cache node stays valid across Publish and is discarded on failure.
     */
    auto cached = engine.cache_.extract(path);
    if (cached) {
        engine.cached_ -= cached.mapped().size();
    }

    engine.Change(
        [&] {
            auto previous = info.size_;
            info.size_    = size;
            info.source_  = 0;
            Publish(engine, path, info);

            if (size < previous && size % engine.options_.block_size_) {
                /*
                 * Publish already skipped the removed segments. The final retained segment still
                 * needs a private leaf so a later extension cannot expose bytes beyond the new end.
                 */
                auto page   = size / engine.options_.page_size_;
                auto prefix = static_cast<std::size_t>(size % engine.options_.page_size_);

                /*
                 * When the old EOF was page-aligned, replacing the last few
                 * bytes with zeroes is sufficient. There can be no later page
                 * to detach. Retain the base through the existing delta edge so
                 * a later extension yields zeros and snapshots see the old tail.
                 */
                static constexpr std::array<unsigned char, 4096> kZeros{};

                const auto removed = previous - size;
                const bool patched =
                    prefix && info.key_.empty() && previous % engine.options_.page_size_ == 0 &&
                    removed <= static_cast<Number>(kZeros.size()) &&
                    removed < engine.options_.page_size_ &&
                    StoreDelta(engine, path, page, prefix, ByteView(kZeros).first(removed));
                if (!patched) {
                    Bytes    bytes;
                    ByteView retained;
                    if (prefix && cached) {
                        const auto& image = cached.mapped();
                        if (image.size() != static_cast<std::uint64_t>(previous)) {
                            engine.db_.Fail(EIO);
                            return;
                        }
                        retained = ByteView(image).subspan(size - prefix, prefix);
                    } else if (prefix) {
                        bytes    = Load(engine, path, engine.seq_, page, info.key_);
                        retained = ByteView(bytes).first(std::min(bytes.size(), prefix));
                    }
                    Store(engine, path, page, retained, info.key_, true);
                }
            }

            Touch(engine, path);
        },
        allowWal);

    /*
     * Shrinking a vector and reinserting an extracted map node require no allocations.
     */
    if (!engine.db_.error_ && cached && size > 0 &&
        static_cast<std::uint64_t>(size) <= cached.mapped().size()) {
        cached.mapped().resize(size);
        engine.cache_.insert(std::move(cached));
        engine.cached_ += size;
    }
}

}
