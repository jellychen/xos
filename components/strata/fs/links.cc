/**
 * @file links.cc
 * @brief Reference counting and sparse page-map copy on write.
 */

#include "links.h"

#include "pages.h"

#include <array>

namespace XOS::Strata::Detail {

namespace {

/**
 * @brief Each leaf stores two header words and sixteen payload identifiers.
 */
constexpr std::size_t kLeafBytes = 8 * (kFanout + 2);

/**
 * @brief Replace a fixed-width number in a copied record.
 * @param bytes Writable eight-byte field.
 * @param value New field bits.
 */
void SetField(char* bytes, Number value) {
    Data encoded(value);
    std::memcpy(bytes, View(encoded).data(), 8);
}

/**
 * @brief Update a reference count and release descendants after the final edge disappears.
 * @param engine Exclusive writer.
 * @param type Referenced table.
 * @param id Persistent object identifier.
 * @param delta One for acquisition or minus one for release.
 * @param direct Reject indirect pages when releasing a shared slice.
 */
void Adjust(Engine& engine, Table type, Number id, Number delta, bool direct = false) {
    auto& db = engine.db_;
    Data  key(type, id);
    Row   row;
    auto  size = type == Table::LEAF ? kLeafBytes : type == Table::SEGMENT ? 16 : 40;
    if (!db.Need(key, row, size)) {
        return;
    }
    if (direct && (row.Int(2) <= 0 || row.Int(2) > engine.options_.page_size_)) {
        db.Fail(EIO);
        return;
    }
    auto refs = row.Int();
    if (refs < 0 || refs == kMax || refs + delta < 0) {
        db.Fail(EIO);
        return;
    }
    if (refs + delta) {
        SetField(row.storage_.data + row.storage_.start + row.storage_.key_size, refs + delta);
        db.Put(key, row.Value());
        return;
    }

    /*
     * Children are retained by physical parents, independently of the number of path aliases.
     */
    db.Erase(key);
    if (type == Table::SEGMENT) {
        db.Scan(Data(Table::LAYOUT, id), [&](const Row& layout) {
            Link(engine, layout.Key(), Table::LEAF, 0);
            return true;
        });
    } else if (type == Table::LEAF) {
        for (Number i = 0; i < kFanout; ++i) {
            auto child = row.Int(2 + i);
            if (child) {
                Adjust(engine, Table::PAYLOAD, child, -1);
            }
        }
    } else {
        /*
         * A delta owns one payload edge. Release the chain iteratively to bound
         * stack use even when removing many revisions in one retention change.
         */
        while (row.Int(2) < 0) {
            Data edge(Table::BASE, id);
            Row  base;
            if (!db.Need(edge, base, 8) || base.Int() <= 0 || base.Int() >= id) {
                db.Fail(EIO);
                return;
            }
            db.Erase(edge);
            db.Erase(Data(Table::OFFSET, row.Int(1)));
            engine.retired_.emplace_back(row.Int(1), row.Int(4));
            id = base.Int();
            Data parent(Table::PAYLOAD, id);
            if (!db.Need(parent, row, 40) || row.Int() <= 0) {
                db.Fail(EIO);
                return;
            }
            if (row.Int() > 1) {
                SetField(
                    row.storage_.data + row.storage_.start + row.storage_.key_size, row.Int() - 1);
                db.Put(parent, row.Value());
                return;
            }
            db.Erase(parent);
        }
        if (row.Int(2) > 0) {
            const auto count = row.Int(2) / SpanIndex::unit_;
            if (count > 2 || (count && !engine.options_.packed_log_)) {
                db.Fail(EIO);
                return;
            }
            for (Number i = 0; i < count; ++i) {
                Data key(Table::BASE, id, i);
                Row  edge;
                if (!db.Need(key, edge, 8) || edge.Int() <= 0 || edge.Int() >= id) {
                    db.Fail(EIO);
                    return;
                }
                db.Erase(key);
                Adjust(engine, Table::PAYLOAD, edge.Int(), -1, true);
            }
            db.Erase(Data(Table::HASH, row.Int(3), SpanIndex::Length(row.Int(2)), id));
        }
        db.Erase(Data(Table::OFFSET, row.Int(1)));
        engine.retired_.emplace_back(row.Int(1), row.Int(4));
    }
}
}

/**
 * @brief Allocate a unique node identity within the transaction.
 * @param engine Current writer.
 * @return Positive identifier, zero on overflow.
 */
Number NewId(Engine& engine) {
    if (engine.next_ >= kMax - 1) {
        engine.db_.Fail(EOVERFLOW);
        return 0;
    }
    return ++engine.next_;
}

/**
 * @brief Replace an edge and recursively release only the final owner.
 * @param engine Locked writer.
 * @param key Parent edge key.
 * @param type Target node type.
 * @param target New node identifier or zero to detach.
 */
void Link(Engine& engine, View key, Table type, Number target) {
    auto& db = engine.db_;
    Row   old;
    auto  previous = db.Read(key, old) ? old.Int() : 0;
    if (previous == target) {
        return;
    }
    if (target) {
        Adjust(engine, type, target, 1);
        db.Put(key, Data(target));
    } else {
        db.Erase(key);
    }
    if (previous) {
        Adjust(engine, type, previous, -1);
    }
}

/**
 * @brief Share all retained slots on publication without copying their bytes.
 * @param engine Locked writer.
 * @param path Destination path.
 * @param from Source path.
 * @param version Selected source revision.
 * @param last Highest slot retained after truncation.
 * @param move Transfer private source links and release any truncated suffix.
 * @param split Leave the boundary segment in the retired revision until GC.
 */
void ShareBlocks(
    Engine& engine,
    View    path,
    View    from,
    Number  version,
    Number  last,
    bool    move,
    bool    split) {
    STRATA_IO_STAGE(MAP);

    auto& db = engine.db_;
    Data  prefix(Table::LINK, from, version);
    db.Scan(prefix, [&](const Row& row) {
        auto slot = Field(row.Key(), View(prefix).size());
        if (move) {
            if (slot == last && split) {
                /*
                 * Keep the old segment as a temporary owner while MapPage builds
                 * a private prefix. Its dropped leaves will be released by GC.
                 */
                Link(engine, Data(Table::LINK, path, engine.seq_, slot), Table::SEGMENT, row.Int());
                QueueBlocks(engine, from, version);
                return false;
            }
            if (slot > last) {
                if (engine.options_.reclaim_segments_ && from.starts_with('/')) {
                    QueueBlocks(engine, from, version);
                    return false;
                }
                Link(engine, row.Key(), Table::SEGMENT, 0);
            } else {
                db.Put(Data(Table::LINK, path, engine.seq_, slot), row.Value());
                db.Erase(row.Key());
            }
            return !db.error_;
        }
        if (slot > last) {
            return false;
        }
        Link(engine, Data(Table::LINK, path, engine.seq_, slot), Table::SEGMENT, row.Int());
        return true;
    });
}

/**
 * @brief Release every segment reachable from a removed revision.
 * @param engine Locked writer.
 * @param path Canonical path.
 * @param version Revision being retired.
 */
void DropBlocks(Engine& engine, View path, Number version) {
    engine.db_.Scan(Data(Table::LINK, path, version), [&](const Row& row) {
        Link(engine, row.Key(), Table::SEGMENT, 0);
        return true;
    });
}

/**
 * @brief Resolve a consecutive group in a single leaf without following unrelated maps.
 * @param engine Locked volume.
 * @param path Canonical name.
 * @param version Exact file revision.
 * @param page First requested page.
 * @param ids Destination for adjacent payload identities.
 * @param delta Optional mapping of the first requested page, valid for an immediate delta.
 * @return True when a single allocated leaf covers the entire request.
 */
bool ResolvePages(
    Engine&           engine,
    View              path,
    Number            version,
    Number            page,
    std::span<Number> ids,
    DeltaMap*         delta) {
    STRATA_IO_STAGE(MAP);

    auto&      db     = engine.db_;
    auto       span   = engine.options_.block_size_ / engine.options_.page_size_;
    const auto within = page % span;
    const auto index  = within % kFanout;
    if (ids.size() > static_cast<std::size_t>(std::min(span - within, kFanout - index))) {
        return false;
    }
    Row row;
    if (!db.Read(Data(Table::LINK, path, version, page / span), row)) {
        return false;
    }
    auto segment = row.Int();
    if (!db.Read(Data(Table::LAYOUT, segment, (page % span) / kFanout), row)) {
        return false;
    }
    auto leaf = row.Int();
    if (!db.Need(Data(Table::LEAF, leaf), row, kLeafBytes)) {
        return false;
    }

    /*
     * A zero identity represents an implicit hole within an allocated leaf.
     */
    for (std::size_t i = 0; i < ids.size(); ++i) {
        ids[i] = row.Int(2 + index + i);
    }
    if (delta && !ids.empty()) {
        delta->segment_ = segment;
        delta->leaf_    = leaf;
        delta->base_    = ids.front();
        std::memcpy(delta->bytes_.data(), row.Value().data(), kLeafBytes);
    }
    return true;
}

/**
 * @brief Look up an immutable payload using a two-level sparse page map.
 * @param engine Locked volume.
 * @param path Canonical name.
 * @param version Exact file revision.
 * @param page Logical page number.
 * @return Payload identifier, zero for holes or failure.
 */
Number ResolvePage(Engine& engine, View path, Number version, Number page) {
    Number id = 0;
    ResolvePages(engine, path, version, page, {&id, 1});
    return id;
}

/**
 * @brief Compare visible bytes by walking only allocated mappings and differing leaves.
 * @param engine Locked volume.
 * @param path Canonical live file name.
 * @param saved Prior file revision with matching size and protection.
 * @param live Current file revision.
 * @param renamed Alternate path for the current file after a move, or empty for the same path.
 * @return True if the two sparse files have the same visible bytes and no read failed.
 */
bool SameContent(
    Engine&            engine,
    const std::string& path,
    const Version&     saved,
    const Version&     live,
    const std::string& renamed) {
    auto& db   = engine.db_;
    auto  span = engine.options_.block_size_ / engine.options_.page_size_;
    bool  same = true;

    /*
     * Scan both directions to include added and removed sparse extents. Equal COW
     * edges are definitive. Different payload IDs may still encode identical bytes.
     */
    const auto& otherPath = renamed.empty() ? path : renamed;
    auto        compare   = [&](const std::string& source,
                                const Version&     from,
                                const std::string& target,
                                const Version&     to) {
        db.Scan(Data(Table::LINK, source, from.version_), [&](const Row& link) {
            const auto slot = Field(link.Key(), link.Key().size() - 8);
            if (slot < 0 || slot > (from.size_ - 1) / engine.options_.block_size_) {
                db.Fail(EIO);
                return false;
            }
            Row  other;
            auto segment =
                db.Read(Data(Table::LINK, target, to.version_, slot), other) ? other.Int() : 0;
            if (segment == link.Int()) {
                return true;
            }
            db.Scan(Data(Table::LAYOUT, link.Int()), [&](const Row& layout) {
                auto bucket = Field(layout.Key(), layout.Key().size() - 8);
                if (bucket < 0 || bucket >= (span + kFanout - 1) / kFanout) {
                    db.Fail(EIO);
                    return false;
                }
                auto peer = segment && db.Read(Data(Table::LAYOUT, segment, bucket), other)
                                ? other.Int()
                                : 0;
                if (peer == layout.Int()) {
                    return true;
                }
                Row leaf;
                if (!db.Need(Data(Table::LEAF, layout.Int()), leaf, kLeafBytes) ||
                    (peer && !db.Need(Data(Table::LEAF, peer), other, kLeafBytes))) {
                    return false;
                }
                for (Number i = 0; i < kFanout; ++i) {
                    auto payload  = leaf.Int(i + 2);
                    auto previous = peer ? other.Int(i + 2) : 0;
                    if (!payload || payload == previous ||
                        (previous && from.version_ == live.version_)) {
                        continue;
                    }
                    auto page  = slot * span + bucket * kFanout + i;
                    auto left  = Load(engine, source, from.version_, page, from.key_);
                    auto right = Load(engine, target, to.version_, page, to.key_);

                    /*
                     * Trailing zeroes can be stored explicitly or represented by a hole.
                     */
                    while (!left.empty() && !left.back()) {
                        left.pop_back();
                    }
                    while (!right.empty() && !right.back()) {
                        right.pop_back();
                    }
                    if (db.error_ || left != right) {
                        same = false;
                        return false;
                    }
                }
                return true;
            });
            return same && !db.error_;
        });
    };
    compare(path, saved, otherPath, live);
    if (same && !db.error_) {
        compare(otherPath, live, path, saved);
    }
    return same && !db.error_;
}

/**
 * @brief Install the first edge of a new single-page revision with no inherited links.
 * @param engine Locked writer with a fresh revision.
 * @param path Canonical live path.
 * @param payload Interned page. A zero page needs no link.
 */
void MapReplacement(Engine& engine, View path, Number payload) {
    STRATA_IO_STAGE(MAP);

    if (!payload || engine.db_.error_) {
        return;
    }
    auto&      db      = engine.db_;
    const auto segment = NewId(engine);
    const auto leaf    = NewId(engine);
    if (db.error_) {
        return;
    }

    /*
     * Both parent nodes and the revision are fresh. Only the payload may
     * already have owners. Acquire it once, including a deduplication hit.
     */
    Adjust(engine, Table::PAYLOAD, payload, 1);
    std::array<char, kLeafBytes> bytes{};
    SetField(bytes.data(), 1);
    SetField(bytes.data() + 8, engine.seq_);
    SetField(bytes.data() + 16, payload);
    db.Put(Data(Table::LEAF, leaf), View(bytes.data(), bytes.size()));
    db.Put(Data(Table::LAYOUT, segment, 0), Data(leaf));
    db.Put(Data(Table::SEGMENT, segment), Data(1, engine.seq_));
    db.Put(Data(Table::LINK, path, engine.seq_, 0), Data(segment));
}

/**
 * @brief Copy only a changed segment and leaf, reusing nodes born in this revision.
 * @param engine Locked writer.
 * @param path Canonical name.
 * @param page Page being replaced.
 * @param payload New data identifier or zero for a hole.
 * @param truncate Drop every later page in the same segment.
 * @param delta Prior mapping when the replacement is a delta with a precharged leaf edge.
 */
void MapPage(
    Engine&         engine,
    View            path,
    Number          page,
    Number          payload,
    bool            truncate,
    const DeltaMap* delta) {
    STRATA_IO_STAGE(MAP);

    auto&  db     = engine.db_;
    auto   span   = engine.options_.block_size_ / engine.options_.page_size_;
    auto   bucket = page % span / kFanout;
    auto   index  = page % span % kFanout;
    Data   slot(Table::LINK, path, engine.seq_, page / span);
    Row    row;
    Number segment = delta ? delta->segment_ : db.Read(slot, row) ? row.Int() : 0;
    if (segment && !db.Need(Data(Table::SEGMENT, segment), row, 16)) {
        return;
    }

    /*
     * Publish the borrowed layout before detaching the old segment so the children stay alive.
     */
    const bool dropBucket = truncate && !index && !payload;
    if (!segment && truncate && !payload) {
        return;
    }

    /*
     * A private segment can keep its prefix. Unlink all buckets strictly beyond
     * EOF before editing the boundary leaf, including a page-aligned shrink.
     */
    if (segment && truncate && row.Int() == 1) {
        Row  child;
        Data prefix(Table::LAYOUT, segment);
        bool found = db.Read(Data(Table::LAYOUT, segment, bucket), child, 2);
        while (found && child.Key().starts_with(View(prefix))) {
            Link(engine, child.Key(), Table::LEAF, 0);
            found = db.Read(child.Key(), child, 2);
        }
    }
    if (segment && row.Int(1) != engine.seq_ && row.Int() == 1) {
        /*
         * A private segment has no visible snapshot owner. Advance its generation
         * without duplicating every layout edge for a small overwrite.
         */
        db.Put(Data(Table::SEGMENT, segment), Data(1, engine.seq_));
    } else if (!segment || row.Int(1) != engine.seq_) {
        auto copy = NewId(engine);
        db.Put(Data(Table::SEGMENT, copy), Data(0, engine.seq_));
        if (segment) {
            db.Scan(Data(Table::LAYOUT, segment), [&](const Row& layout) {
                auto child = Field(layout.Key(), 9);
                if (truncate && (child > bucket || (dropBucket && child == bucket))) {
                    return false;
                }
                Link(engine, Data(Table::LAYOUT, copy, child), Table::LEAF, layout.Int());
                return true;
            });
        }
        Link(engine, slot, Table::SEGMENT, copy);
        segment = copy;
    }

    /*
     * Pack the leaf into one record to avoid up to sixteen separate page-edge lookups.
     */
    Data edge(Table::LAYOUT, segment, bucket);
    if (dropBucket) {
        Link(engine, edge, Table::LEAF, 0);
        return;
    }
    Number                       leaf = 0;
    std::array<char, kLeafBytes> bytes{};
    if (delta && segment == delta->segment_) {
        /*
         * The segment kept its layout. A copied segment must read the
         * new reference count after acquiring all its children above.
         */
        leaf  = delta->leaf_;
        bytes = delta->bytes_;
    } else if (db.Read(edge, row)) {
        leaf = row.Int();
        if (!leaf || !db.Need(Data(Table::LEAF, leaf), row, kLeafBytes)) {
            db.Fail(EIO);
            return;
        }
        std::memcpy(bytes.data(), row.Value().data(), bytes.size());
    }
    const View record(bytes.data(), bytes.size());
    const bool clone = !leaf || (Field(record, 8) != engine.seq_ && Field(record) != 1);
    if (clone) {
        leaf = NewId(engine);
        SetField(bytes.data(), 0);
    }
    SetField(bytes.data() + 8, engine.seq_);

    /*
     * The current revision already owns untouched edges in a private leaf.
     */
    const Number end = clone || truncate ? kFanout : index + 1;
    for (Number i = clone ? 0 : index; i < end; ++i) {
        auto position = bytes.data() + 16 + 8 * i;
        auto old      = Field({position, 8});
        auto next     = i == index ? payload : truncate && i > index ? 0 : old;
        if (delta && i == index) {
            /*
             * A private leaf transfers its existing edge to the new delta.
             * A cloned leaf leaves the old edge intact and needs one more.
             */
            if (old != delta->base_ || !payload || truncate) {
                db.Fail(EIO);
                return;
            }
            if (clone) {
                Adjust(engine, Table::PAYLOAD, old, 1);
            }
            SetField(position, payload);
            continue;
        }
        if (next && (clone || old != next)) {
            Adjust(engine, Table::PAYLOAD, next, 1);
        }
        if (old && !clone && old != next) {
            Adjust(engine, Table::PAYLOAD, old, -1);
        }
        SetField(position, next);
    }
    db.Put(Data(Table::LEAF, leaf), View(bytes.data(), bytes.size()));
    if (clone) {
        Link(engine, edge, Table::LEAF, leaf);
    }
}

}
