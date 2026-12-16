/**
 * @file span-index.cc
 * @brief Match shifted page fragments without changing random-access page boundaries.
 */

#include "span-index.h"

#include "byte-scan.h"
#include "links.h"
#include "pages.h"

#include <algorithm>
#include <cstring>
#include <new>

namespace XOS::Strata::Detail {

namespace {

/**
 * @brief A single page can have a suffix and a prefix from two older ordinary pages.
 * @details Each on-disk span descriptor contains three big-endian 64-bit byte counts.
 */
constexpr std::size_t kDescriptor = 24;
constexpr std::size_t kMinimum    = 1024;

/**
 * @brief Extend an anchor only over bytes that match the verified source.
 * @param input New logical page.
 * @param source Decoded independent page.
 * @param match Older id and matching anchor positions, updated to the maximal span.
 */
void Extend(ByteView input, ByteView source, SharedSpan& match) {
    auto left  = static_cast<std::size_t>(std::min(match.target_, match.source_));
    auto right = std::min(
        input.size() - static_cast<std::size_t>(match.target_),
        source.size() - static_cast<std::size_t>(match.source_));
    const auto* a = input.data() + match.target_;
    const auto* b = source.data() + match.source_;
    left          = CommonSuffix(a, b, left);
    right         = CommonPrefix(a, b, right);
    match.target_ -= static_cast<Number>(left);
    match.source_ -= static_cast<Number>(left);
    match.length_ = static_cast<Number>(left + right);
}

using Signatures = std::array<std::uint64_t, 96>;

/**
 * @brief Select stable line starts across a compressible page even after an insertion.
 * @param bytes Source page of 16 to 64 KiB.
 * @param anchors Receives bounded hints with the low sixteen bits reserved for offsets.
 * @return Number of independent windows containing a complete candidate.
 */
unsigned LineAnchors(ByteView bytes, Signatures& anchors) noexcept {
    constexpr std::size_t kStep   = 1024;
    constexpr std::size_t kWindow = 64;
    unsigned              count   = 0;
    for (std::size_t i = 0; i + kWindow < bytes.size(); i += kStep) {
        const auto  length = std::min(kStep, bytes.size() - i - kWindow);
        const auto* line =
            static_cast<const unsigned char*>(std::memchr(bytes.data() + i, '\n', length));
        if (!line) {
            continue;
        }
        /*
         * Whitespace and indentation are common. Mix a long prefix before
         * paying for a source read. Extend still checks the actual bytes.
         */
        ++line;
        std::uint64_t hash = 0;
        for (std::size_t j = 0; j < kWindow; j += sizeof(hash)) {
            std::uint64_t word;
            std::memcpy(&word, line + j, sizeof(word));
            hash = (hash ^ word) * 0x9e3779b185ebca87ULL;
        }
        anchors[count++] = (hash & ~0xffffULL) | static_cast<unsigned>(line - bytes.data());
    }
    return count;
}

}

/**
 * @brief Drop the lookup table. It never holds persistent references.
 */
SpanIndex::~SpanIndex() {
    delete[] table_;
}

/**
 * @brief Only direct sources can be retained. Verify every candidate against current metadata.
 * @param engine Locked transaction.
 * @param id New payload identity.
 * @param bytes Original logical bytes.
 * @param encoded Existing compression candidate, replaced only for a smaller representation.
 * @return Number of retained spans, or zero when no useful match was found.
 */
Number SpanIndex::Encode(Engine& engine, Number id, ByteView bytes, Bytes& encoded) {
    STRATA_IO_STAGE(SPANS);

    if (bytes.size() < 16384 || bytes.size() > 65536 ||
        (!encoded.empty() && encoded.size() < 256)) {
        return 0;
    }
    const bool lines = !encoded.empty() && encoded.size() < bytes.size() / 2;
    Signatures anchors;
    const auto count = lines ? LineAnchors(bytes, anchors) : ContentAnchors(bytes, anchors);
    if (!count) {
        return 0;
    }
    if (!table_) {
        table_ = new (std::nothrow) Slot[slots_]{};
        if (!table_) {
            return 0;
        }
    }

    /*
     * Collisions and stale ids after a rollback are harmless. Never chase another
     * composite, delta or ciphertext. Cap disk reads on adversarially repetitive data.
     */
    auto&    db = engine.db_;
    Spans    spans{};
    unsigned matched = 0, attempts = 0;
    for (unsigned i = 0; i < count && matched < spans.size() && attempts < 4; ++i) {
        const auto  anchor = anchors[i];
        const auto& slot   = table_[anchor >> 45];
        const auto  target = static_cast<Number>(anchor & 65535);
        if (!slot[0] || slot[0] >= static_cast<std::uint64_t>(id) || ((anchor ^ slot[1]) >> 16) ||
            (!lines && anchor == slot[1]) ||
            (matched && target < spans[0].target_ + spans[0].length_)) {
            continue;
        }
        ++attempts;
        const auto child  = static_cast<Number>(slot[0]);
        auto       source = ReadDirectPage(engine, child, false);
        const auto offset = static_cast<Number>(slot[1] & 65535);
        if (db.error_) {
            return 0;
        }
        if (source.size() <= static_cast<std::size_t>(offset)) {
            continue;
        }
        SharedSpan match{child, offset, target, 0};
        Extend(bytes, source, match);
        if (matched) {
            const auto overlap = spans[0].target_ + spans[0].length_ - match.target_;
            if (overlap > 0) {
                match.target_ += overlap;
                match.source_ += overlap;
                match.length_ -= overlap;
            }
        }
        if (match.length_ >= static_cast<Number>(kMinimum)) {
            spans[matched++] = match;
        }
    }
    const auto saved  = static_cast<std::size_t>(spans[0].length_ + spans[1].length_);
    const auto length = bytes.size() - saved + kDescriptor * matched;
    if (!matched || (!encoded.empty() && length >= encoded.size())) {
        for (unsigned i = 0; i < count; ++i) {
            table_[anchors[i] >> 45] = {static_cast<std::uint64_t>(id), anchors[i]};
        }
        return 0;
    }

    /*
     * Keep the stable ids in reference-counted metadata so GC can relocate the
     * underlying bytes. Store the span ranges and all unmatched bytes in order.
     */
    encoded.resize(kDescriptor * matched);
    std::size_t cursor = 0;
    for (unsigned i = 0; i < matched; ++i) {
        const auto& span = spans[i];
        Link(engine, Data(Table::BASE, id, i), Table::PAYLOAD, span.id_);
        const Data descriptor(span.source_, span.target_, span.length_);
        std::memcpy(encoded.data() + i * kDescriptor, View(descriptor).data(), kDescriptor);
        encoded.insert(encoded.end(), bytes.begin() + cursor, bytes.begin() + span.target_);
        cursor = span.target_ + span.length_;
    }
    encoded.insert(encoded.end(), bytes.begin() + cursor, bytes.end());
    return matched;
}

/**
 * @brief Reject missing, recursive, out-of-order or out-of-bounds source ranges.
 * @param engine Locked reader.
 * @param row Composite payload with an exact key.
 * @param bytes Stored descriptors and literals, replaced by plaintext on success.
 * @return True if every byte was accounted for. The caller checks the final page fingerprint.
 */
bool SpanIndex::Decode(Engine& engine, const Row& row, Bytes& bytes) {
    STRATA_IO_STAGE(SPANS);

    const auto tag = row.Int(2), size = Length(tag), id = Field(row.Key(), 1);
    const auto count = tag / unit_;
    if (!engine.options_.packed_log_ || id <= 0 || count < 1 || count > 2 || size <= 0 ||
        size > engine.options_.page_size_ || bytes.size() < count * kDescriptor ||
        bytes.size() >= static_cast<std::size_t>(size)) {
        return false;
    }
    const View  ranges(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    Bytes       plain(size);
    std::size_t cursor      = count * kDescriptor;
    Number      destination = 0;
    for (Number i = 0; i < count; ++i) {
        Row edge;
        if (!engine.db_.Need(Data(Table::BASE, id, i), edge, 8) || edge.Int() <= 0 ||
            edge.Int() >= id) {
            return false;
        }
        const auto start  = Field(ranges, i * kDescriptor);
        const auto target = Field(ranges, i * kDescriptor + 8);
        const auto length = Field(ranges, i * kDescriptor + 16);
        if (target < destination || target > size || length <= 0 || length > size - target ||
            start < 0 || static_cast<std::size_t>(target - destination) > bytes.size() - cursor) {
            return false;
        }
        auto source = ReadDirectPage(engine, edge.Int(), true);
        if (engine.db_.error_ || start > static_cast<Number>(source.size()) - length) {
            return false;
        }
        std::memcpy(plain.data() + destination, bytes.data() + cursor, target - destination);
        cursor += target - destination;
        std::memcpy(plain.data() + target, source.data() + start, length);
        destination = target + length;
    }
    if (bytes.size() - cursor != static_cast<std::size_t>(size - destination)) {
        return false;
    }
    std::memcpy(plain.data() + destination, bytes.data() + cursor, size - destination);
    bytes.swap(plain);
    return true;
}

}
