/**
 * @file io.cc
 * @brief Descriptor validation, atomic appends and sparse range transfers.
 */

#include "io.h"

#include "arena.h"
#include "history.h"
#include "pages.h"
#include "page-hash.h"

#include <algorithm>
#include <cstring>
#include <fcntl.h>

namespace XOS::Strata::Detail {

/**
 * @brief Resolve a descriptor while holding the engine mutex.
 * @param engine Locked storage state borrowed for this operation.
 * @param fd Open private descriptor owned by this volume.
 * @return Borrowed description valid while the lock and handle are held.
 */
Handle* Lookup(Engine& engine, int fd) {
    /*
     * An invalid descriptor must not implicitly create a new open description.
     */
    auto* handle = engine.handles_.Find(fd);
    if (!handle) {
        engine.db_.Fail(EBADF);
    }
    return handle;
}

#ifndef STRATA_NO_CACHE
namespace {

/**
 * @brief Return clean images incrementally when the shared read cache needs space.
 * @param engine Locked workspace with no outstanding writeback.
 * @param available Current bytes left after complete images and shared indexes.
 * @param target Desired bytes including slots that are already occupied.
 * @param limit Maximum number of images to remove during this call.
 * @return Remaining allowance for page slots, without changing the workspace grant.
 */
Number ReleaseImages(Engine& engine, Number available, Number target, unsigned limit) {
    for (unsigned i = 0; i < limit && available < target && !engine.cache_.empty(); ++i) {
        const auto entry  = engine.cache_.begin();
        const auto length = static_cast<Number>(entry->second.size());
        engine.cached_ -= length;
        available += length;
        engine.cache_.erase(entry);
    }
    return available;
}

/**
 * @brief Retain hash checkpoints when alternating between more bytes than the cache can hold.
 * @param engine Locked workspace with an eligible ordinary read.
 */
void ReserveCheckpoints(Engine& engine) {
    const auto limit = engine.CacheLimit();
    const auto span  = engine.options_.page_size_;
    if (engine.payload_slices_.Active() || engine.handles_.Active().size() < 2 ||
        limit < 32 * span || engine.bytes_ <= limit || engine.buffered_.pending_) {
        return;
    }

    /*
     * A freshly reopened workspace starts with a small grant. Size the
     * index for the known working set when space is still free. Leave at
     * least three quarters of the grant to decoded pages, and evict clean
     * images only for the original minimum reservation.
     */
    constexpr Number kCapacity = 8 << 20;
    const auto       minimum   = std::min(kCapacity, limit / 32);
    const auto pages = engine.bytes_ / span + static_cast<Number>(engine.handles_.Active().size());
    const auto demand =
        std::min<Number>(pages, kCapacity) * 2 * static_cast<Number>(sizeof(SliceRecord));
    const auto freeBytes =
        ReleaseImages(engine, limit - engine.cached_ - engine.buffered_.images_, minimum, 32);
    const auto budget = std::max(minimum, std::min({demand, kCapacity, limit / 4, freeBytes}));
    if (freeBytes >= budget) {
        const auto charge = engine.payload_slices_.Reserve(budget);
        engine.cached_ += charge;
        engine.read_cache_.Trim((freeBytes - charge) / span);
    }
}

}
#endif

/**
 * @brief Route an operation across page boundaries using a single revision.
 * @param engine Locked storage state borrowed for this operation.
 * @param fd Open private descriptor owned by this volume.
 * @param output Destination buffer for reads, null during writes.
 * @param input Borrowed write source, null on reads.
 * @param count Requested byte count.
 * @param offset Nonnegative stream offset in bytes.
 * @param writing True to write input bytes, false to read them.
 * @param positioned True to use offset without advancing the descriptor cursor.
 * @return Transferred byte count.
 */
Number Transfer(
    Engine&     engine,
    int         fd,
    void*       output,
    const void* input,
    std::size_t count,
    Number      offset,
    bool        writing,
    bool        positioned) {
    /*
     * Validate access before consuming a cache entry or updating any cursor.
     */
    auto* description = Lookup(engine, fd);
    if (!description) {
        return -1;
    }
    auto& handle = *description;
    if ((handle.flags_ & 3) == (writing ? O_RDONLY : O_WRONLY)) {
        return engine.db_.Fail(EBADF);
    }
    if (count && !(writing ? input : output)) {
        return engine.db_.Fail(EFAULT);
    }

    /*
     * The descriptor can refer to a detached object rather than a public name.
     */
    auto& path = handle.path_;

#ifndef STRATA_NO_CACHE
#ifndef STRATA_NO_COMPRESSION
    /*
     * Pending writers have already been checked by the descriptor entry point.
     * A packed hit requires both the original file generation and a live ticket.
     */
    const auto& hint = handle.location_;
    if (!writing && hint.frame_ && count >= hint.size_ && !(positioned ? offset : handle.offset_) &&
        hint.epoch_ == engine.PageEpoch()) {
        const auto frame = engine.frames_.Find(hint.frame_, hint.stored_);
        if (!frame.empty()) {
            const auto error = engine.codec_.Decode(
                frame, {static_cast<unsigned char*>(output), hint.size_}, engine.options_);
            if (error) {
                return engine.db_.Fail(error);
            }
            if (!positioned) {
                handle.offset_ += hint.size_;
            }
            return hint.size_;
        }
    }
#endif
    auto hit = engine.cache_.find(path);
    if (!writing && hit != engine.cache_.end()) {
        if (!positioned) {
            offset = handle.offset_;
        }

        if (offset < 0) {
            return engine.db_.Fail(EINVAL);
        }

        /*
         * Clip cached reads to EOF. Positioned reads leave the cursor unchanged.
         */
        auto& bytes  = hit->second;
        auto  start  = std::min<std::size_t>(bytes.size(), offset);
        auto  length = std::min(bytes.size() - start, count);
        if (length) {
            std::memcpy(output, bytes.data() + start, length);
        }

        if (!positioned) {
            handle.offset_ += length;
        }

        return length;
    }

#ifndef STRATA_NO_COMPRESSION
    /*
     * Decode a verified independent frame straight into a full-read destination.
     * A partial read still uses the regular page path with the cached head.
     */
    if (!writing && !engine.encoded_.empty() && !(positioned ? offset : handle.offset_)) {
        const auto frame = engine.encoded_.find(path);
        if (frame != engine.encoded_.end()) {
            const auto& entry  = frame->second;
            const auto  length = static_cast<std::size_t>(entry.head_.size_);
            if (count >= length) {
                const auto error = engine.codec_.Decode(
                    entry.bytes_, {static_cast<unsigned char*>(output), length}, engine.options_);
                if (error) {
                    return engine.db_.Fail(error);
                }
                if (!positioned) {
                    handle.offset_ += length;
                }
                return static_cast<Number>(length);
            }
        }
    }
#endif

    /*
     * A descriptor can outlive its cached bytes. Follow its verified location
     * only while no writer to that file, checkout or relocation has invalidated it.
     * Fetch still checks the physical bounds and the plaintext hash is required.
     */
    const auto& location = handle.location_;
    if (!writing && location.stored_ && count >= location.size_ &&
        !(positioned ? offset : handle.offset_) && location.epoch_ == engine.PageEpoch()) {
        auto data = Fetch(engine, location.offset_, location.stored_);
        if (engine.db_.error_) {
            return -1;
        }
        std::span<unsigned char> destination(static_cast<unsigned char*>(output), location.size_);
        if (location.stored_ == location.size_) {
            std::memcpy(output, data.data(), location.size_);
        } else {
#ifndef STRATA_NO_COMPRESSION
            const auto error = engine.codec_.Decode(data, destination, engine.options_);
            if (error) {
                return engine.db_.Fail(error);
            }
#else
            return engine.db_.Fail(ENOTSUP);
#endif
        }
        if (Fingerprints<1>(destination, location.size_).front() != location.fingerprint_) {
            return engine.db_.Fail(EIO);
        }
        if (!positioned) {
            handle.offset_ += location.size_;
        }
        return location.size_;
    }
#endif

    /*
     * Resolve EOF under the write lock to make append atomic across descriptors.
     */
    Version info;
#ifndef STRATA_NO_CACHE
    if (writing || !handle.location_.Lookup(info, engine.PageEpoch()))
#endif
    {
        info = Get(engine, path);
#ifndef STRATA_NO_CACHE
        /*
         * Cache only complete live heads. Reset stale addresses and frame
         * tickets before binding a descriptor to the new generation.
         */
        if (!writing && !engine.db_.error_ && engine.options_.cache_bytes_ && info.version_ &&
            info.identity_ && info.size_ > 0 && info.size_ <= UINT32_MAX && info.key_.empty() &&
            !IsDirectory(info) && path.starts_with('/') && !(engine.PageEpoch() & 1)) {
            handle.location_ = {};
            handle.location_.Capture(info, engine.PageEpoch());
        }
#endif
    }
    if (IsDirectory(info)) {
        return engine.db_.Fail(EISDIR);
    }

    if (!positioned) {
        offset = writing && (handle.flags_ & O_APPEND) ? info.size_ : handle.offset_;
    }

    if (offset < 0 || count > static_cast<std::size_t>(kMax - offset)) {
        return engine.db_.Fail(EINVAL);
    }

    if (!writing) {
        count = std::min<std::size_t>(count, std::max<Number>(0, info.size_ - offset));
    }

    if (!count) {
        return 0;
    }

#ifndef STRATA_NO_CACHE
    /*
     * Partial descriptor reads after reopening have no file image. Cache verified page
     * prefixes only for ordinary live paths using the budget left by complete files.
     */
    const auto& window = engine.buffered_.files_.front();
    if (!writing && !engine.buffered_.pending_ && window.Split() &&
        window.version_ == info.version_ && window.path_ == path) {
        window.CopyOut(static_cast<unsigned char*>(output), count, offset);
        if (!positioned) {
            handle.offset_ += count;
        }
        return static_cast<Number>(count);
    }

    if (engine.group_ && !writing && info.key_.empty()) {
        /*
         * Small alternating reads share one LRU across the workspace. Size
         * the grant for the working set instead of the last file alone.
         */
        const auto span  = engine.options_.page_size_;
        const auto used  = static_cast<Number>(engine.read_cache_.Occupied()) * span;
        const auto bytes = std::max<Number>(
            {static_cast<Number>(count),
             32 * span,
             used + span,
             std::min<Number>(engine.bytes_, 8 << 20)});
        engine.CacheLimit(engine.cached_ + engine.buffered_.images_ + bytes);
    }
    if (!writing && info.size_ >= engine.options_.page_size_ && info.key_.empty() &&
        path.starts_with('/') && SliceRecord::Supports(engine.options_.page_size_) &&
        !(engine.epoch_.load(std::memory_order_relaxed) & 1) && engine.Output().empty()) {
        ReserveCheckpoints(engine);
    }
    auto&      recent    = engine.read_cache_;
    const auto span      = engine.options_.page_size_;
    const auto epoch     = engine.epoch_.load(std::memory_order_relaxed);
    const bool eligible  = !writing && info.key_.empty() && path.starts_with('/');
    auto       available = engine.CacheLimit() - engine.cached_ - engine.buffered_.images_;

    /*
     * A directory scan may exceed the grant while each individual file fits.
     * Permit read-ahead only for aligned, full-page requests. Advance still
     * requires two consecutive misses before issuing speculative I/O.
     */
    auto       slots  = eligible && available > 0 ? static_cast<std::size_t>(available / span) : 0;
    const bool shared = engine.payload_slices_.Active();
    const bool indexSlices = eligible && SliceRecord::Supports(span) && !(epoch & 1) &&
                             engine.Output().empty() &&
                             (shared ? info.size_ / span > static_cast<Number>(kPageGroup)
                                     : slots >= 32 && info.size_ > available);
#endif

    /*
     * Walk partial and full pages without allocating the entire requested file.
     */
    if (writing && offset + static_cast<Number>(count) > engine.options_.max_file_size_) {
        return engine.db_.Fail(EFBIG);
    }
    auto original = info.size_;
    auto transfer = [&](const Bytes* image) {
        auto& bytes = engine.page_;
        for (std::size_t done = 0; done < count && !engine.db_.error_;) {
            /*
             * Translate the current byte position into a page and a bounded in-page interval.
             */
            Number      pos   = offset + static_cast<Number>(done);
            Number      page  = pos / engine.options_.page_size_;
            std::size_t start = pos % engine.options_.page_size_;
            auto length = std::min<std::size_t>(count - done, engine.options_.page_size_ - start);

            if (!writing) {
                /*
                 * Copy only the present prefix. A sparse page or a trimmed zero suffix is
                 * served directly without allocating a full zero-filled page.
                 */
                const Bytes* data   = nullptr;
                SliceRecord* slices = nullptr;
#ifndef STRATA_NO_CACHE
                if (slots) {
                    data = recent.Find(path, info.version_, page);
                    if (!data && recent.version_ == info.version_ && recent.path_ == path &&
                        recent.ReadPatch(
                            page,
                            engine.options_.page_size_,
                            start,
                            length,
                            static_cast<unsigned char*>(output) + done)) {
                        done += length;
                        continue;
                    }
                }

                /*
                 * Collection may move an immutable page without changing the
                 * file revision. Only use addresses from this even write epoch.
                 */
                const bool full = length == static_cast<std::size_t>(span);
                const bool sequential =
                    !data && indexSlices && recent.Advance(fd, info.version_, page, full);

                /*
                 * The shared index already covers the first page and random
                 * misses. Only reclaim clean images after observing a stream.
                 */
                if (shared && sequential && slots < kPageGroup + 1 && !engine.buffered_.pending_) {
                    const auto target = static_cast<Number>(kPageGroup + 1) * span;
                    available         = ReleaseImages(engine, available, target, 8);
                    slots = available > 0 ? static_cast<std::size_t>(available / span) : 0;
                }
                if (!data && indexSlices && (!shared || (sequential && slots >= kPageGroup + 1))) {
                    slices         = recent.Slices(path, info.version_, page, span, slots, shared);
                    auto& index    = recent.slices_;
                    auto* verified = index.Find(page, span);
                    /*
                     * Start with the second page of a scan. Retry on the aligned
                     * boundary when a group crosses a leaf or a fragmented page.
                     */
                    if (!verified && sequential && index.CanPrefetch() &&
                        (page % kPageGroup == 0 || (shared && page % kPageGroup == 1)) &&
                        info.size_ / span - page >= static_cast<Number>(kPageGroup)) {
                        verified = LoadGroup(engine, path, info.version_, page, index);
                        if (engine.db_.error_) {
                            return;
                        }
                    }
                    if (verified) {
                        std::memcpy(
                            static_cast<unsigned char*>(output) + done, verified + start, length);
                        done += length;
                        continue;
                    }
                    if (slices && slices->page_ == page && slices->epoch_ == epoch &&
                        start + length <= slices->length_ &&
                        length <= static_cast<std::size_t>(span / 2)) {
                        if (!ReadSlices(
                                engine,
                                *slices,
                                start,
                                length,
                                static_cast<unsigned char*>(output) + done)) {
                            return;
                        }
                        done += length;
                        continue;
                    }
                }
#endif
                Bytes        encoded;
                PageLocation address;
#ifndef STRATA_NO_CACHE
                bool indexed = false;
#endif
                bool small  = false;
                bool locate = false;
#ifndef STRATA_NO_CACHE
                const bool complete = !data && !offset && count == length &&
                                      count == static_cast<std::size_t>(info.size_) &&
                                      count >= 1024 && count <= 16384 && path.starts_with('/') &&
                                      info.key_.empty() && !engine.buffered_.Find(path);
                small  = complete && slots && path.size() <= 120 &&
                         (!engine.payload_slices_.Active() || slots > recent.Occupied() + 1);
                locate = complete && engine.options_.cache_bytes_ && !(epoch & 1) &&
                         engine.Output().empty();
#endif
                if (!data) {
                    PageRange range{
                        start, {static_cast<unsigned char*>(output) + done, length}
                    };
                    auto loaded = Load(
                        engine,
                        path,
                        info.version_,
                        page,
                        info.key_,
                        slices,
                        small ? &encoded : nullptr,
                        locate || small ? &address : nullptr,
                        info.key_.empty() && path.starts_with('/') ? &range : nullptr);
                    if (range.served_) {
                        done += length;
                        continue;
                    }
#ifndef STRATA_NO_CACHE
                    /*
                     * A verified slice needs only its checkpoint on a subsequent
                     * miss. Protect expensive whole decodes from sequential scans.
                     * Limit image eviction to interior, partial reads.
                     */
                    indexed = range.indexed_;
                    if (!indexed && range.expensive_ && !engine.buffered_.pending_ &&
                        pos + static_cast<Number>(length) < info.size_ &&
                        length <= static_cast<std::size_t>(span / 2) &&
                        slots <= recent.Occupied() && available < engine.CacheLimit() * 3 / 4) {
                        const auto target = static_cast<Number>(slots + 1) * span;
                        available         = ReleaseImages(engine, available, target, 8);
                        slots             = static_cast<std::size_t>(available / span);
                    }
#endif
                    bytes = std::move(loaded);
                    data  = &bytes;
                }

                auto destination = static_cast<unsigned char*>(output) + done;
                auto copied = data->size() > start ? std::min(length, data->size() - start) : 0;
                if (copied) {
                    std::memcpy(destination, data->data() + start, copied);
                }
                if (copied < length) {
                    std::memset(destination + copied, 0, length - copied);
                }

#ifndef STRATA_NO_CACHE
                if (engine.db_.error_) {
                    return;
                }
                /*
                 * A full small-file read can occupy just the logical file size
                 * instead of a whole page slot. Index invalidates live images
                 * before any path is rebound. Never admit an uncommitted base,
                 * a private handle, a protected entry or a partial image.
                 */
                if (locate && address.size_ == count) {
                    address.Capture(info, engine.PageEpoch());
                    /*
                     * Large open sets already own a validated name and revision
                     * per descriptor. Pack frames directly and avoid allocating
                     * a second hash entry and Version for each one.
                     */
                    if (small && !encoded.empty() && address.stored_ == encoded.size() &&
                        encoded.size() < count && engine.handles_.Active().size() >= 4096) {
                        const auto before = engine.cached_;
                        address.frame_    = engine.frames_.Add(encoded, available, engine.cached_);
                        if (address.frame_) {
                            small = false;
                            recent.Trim((available - (engine.cached_ - before)) / span);
                        }
                    }
                    handle.location_ = address;
                }
                if (small && bytes.size() == count && !encoded.empty() &&
                    CachedFrame::Charge(encoded) < info.size_) {
                    const auto charge = CachedFrame::Charge(encoded);
                    if (engine.encoded_
                            .try_emplace(
                                path, CachedFrame{info, std::move(encoded), address.fingerprint_})
                            .second) {
                        engine.cached_ += charge;
                        recent.Trim((available - charge) / span);
                    }
                } else if (small && bytes.size() == count && bytes.capacity() <= count) {
                    if (engine.cache_.emplace(path, std::move(bytes)).second) {
                        engine.cached_ += info.size_;
                        recent.Trim((available - info.size_) / span);
                    }
                } else if (
                    !address.frame_ && !indexed && slots && data == &bytes && !bytes.empty()) {
                    recent.Insert(path, info.version_, page, std::move(bytes), slots);
                }
#endif
                done += length;
                continue;
            }

            /*
             * Keep one scratch allocation across pages. A complete replacement or a write
             * beyond the old end does not need the old payload. Otherwise prefer the verified
             * file image extracted before the revision was published.
             */
            auto base  = page * engine.options_.page_size_;
            auto valid = static_cast<std::size_t>(
                std::clamp<Number>(original - base, 0, engine.options_.page_size_));

            /*
             * Full replacements can fingerprint and store the caller's immutable span directly.
             * Small edits can share a retained base through a bounded delta.
             */
            if (!start && length >= valid) {
                auto source = static_cast<const unsigned char*>(input) + done;
                Store(engine, path, page, ByteView(source, length), info.key_);
                done += length;
                continue;
            }

            /*
             * Preserve one version per positioned write while avoiding the 64 KiB
             * read and rewrite for a tiny overwrite of an already mapped page.
             */
            if (valid && info.key_.empty() &&
                StoreDelta(
                    engine,
                    path,
                    page,
                    start,
                    ByteView(static_cast<const unsigned char*>(input) + done, length))) {
                done += length;
                continue;
            }
            if (!valid) {
                bytes.clear();
            } else if (image) {
                if (static_cast<std::uint64_t>(original) != image->size()) {
                    engine.db_.Fail(EIO);
                    return;
                }
                bytes.assign(image->data() + base, image->data() + base + valid);
            } else {
                bytes = Load(engine, path, engine.seq_, page, info.key_);
            }
            if (bytes.size() < start + length) {
                bytes.resize(start + length);
            }

            std::memcpy(
                bytes.data() + start, static_cast<const unsigned char*>(input) + done, length);
            Store(engine, path, page, bytes, info.key_);
            done += length;
        }
    };

    if (writing) {
        const Bytes* image = nullptr;

#ifndef STRATA_NO_CACHE
        /*
         * Retain a cache entry only if the entire resulting image is known.
         */
        auto updated = std::max(info.size_, offset + static_cast<Number>(count));
        bool keep    = path.starts_with('/') && info.key_.empty() &&
                       updated <= engine.CacheLimit(engine.cached_ + updated) &&
                       (hit != engine.cache_.end() || info.size_ == 0 ||
                        (!offset && updated == static_cast<Number>(count)));

        /*
         * Extract the old image before Publish invalidates the path.
         */
        auto cached = engine.cache_.extract(path);
        if (cached) {
            engine.cached_ -= cached.mapped().size();
            image = &cached.mapped();
        }
#endif

        engine.Change(
            [&] {
                info.size_   = std::max(info.size_, offset + static_cast<Number>(count));
                info.source_ = 0;
                Publish(engine, path, info);
                engine.streaming_ = count > static_cast<std::size_t>(engine.options_.page_size_);
                transfer(image);
                engine.streaming_ = false;
                Touch(engine, path);
            },
            !Synchronous(handle.flags_));

#ifndef STRATA_NO_CACHE
        if (keep && !engine.db_.error_) {
            /*
             * Reuse the extracted cache node to avoid reallocating the path and tree entry.
             */
            {
                if (engine.cached_ > engine.CacheLimit() - updated) {
                    engine.ClearImages();
                }

                /*
                 * Patch the private image after the database mutation has succeeded.
                 */
                Bytes contents = cached ? std::move(cached.mapped()) : Bytes{};
                contents.resize(updated);
                std::memcpy(contents.data() + offset, input, count);
                if (cached) {
                    cached.mapped() = std::move(contents);
                    engine.cache_.insert(std::move(cached));
                } else {
                    engine.cache_.emplace(path, std::move(contents));
                }
                engine.cached_ += updated;
                recent.Trim((engine.CacheLimit() - engine.cached_) / engine.options_.page_size_);
            }
        }
#endif
    } else {
        transfer(nullptr);
    }

    if (engine.db_.error_) {
        return -1;
    }
    if (!positioned) {
        handle.offset_ = offset + static_cast<Number>(count);
    }

    return count;
}

}
