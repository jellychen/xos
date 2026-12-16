/**
 * @file slices.cc
 * @brief Check verified range reads, physical address invalidation and copy-on-write history.
 */

#include <components/strata/fs/history.h>
#include <components/strata/fs/page-codec.h>
#include <components/strata/fs/page-hash.h>
#include <components/strata/fs/pages.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <random>

namespace {

using namespace XOS::Strata;
using Detail::Bytes;
using Detail::Number;

/**
 * @brief Stop at the first failed comparison or unexpected I/O status.
 * @param valid Whether the observation matches the model.
 * @param line Source line for diagnostics.
 */
void Check(bool valid, int line) {
    if (!valid) {
        std::fprintf(stderr, "Range check failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)

/**
 * @brief Compare every independently seeded interval with the scalar writer.
 */
void Checkpoints() {
    constexpr auto kWidth = Detail::SliceRecord::width_;
    for (std::size_t length : {65536U, 65533U, 28673U, 8192U, 4097U}) {
        Bytes source(length);
        for (std::size_t i = 0; i < length; ++i) {
            source[i] = static_cast<unsigned char>(i * 7 + (i >> 10));
        }
        Detail::SliceRecord record;
        record.length_    = static_cast<std::uint32_t>(length);
        const auto scalar = Detail::Fingerprints<1>(source, length);
        const auto saved  = Detail::Fingerprints<1, true>(source, length, {&record});
        STRATA_CHECK(saved == scalar);
        const auto count = (length + kWidth - 1) / kWidth;
        for (std::size_t i = 0; i < count; ++i) {
            const auto tail = Detail::ByteView(source).subspan(i * kWidth);
            STRATA_CHECK(Detail::VerifyIntervals(tail, record, i));
            record.states_[i] ^= 1;
            STRATA_CHECK(!Detail::VerifyIntervals(source, record, 0));
            record.states_[i] ^= 1;
            source[i * kWidth] ^= 1;
            STRATA_CHECK(!Detail::VerifyIntervals(source, record, 0));
            source[i * kWidth] ^= 1;
        }
        STRATA_CHECK(!Detail::VerifyIntervals(source, record, 1));
        STRATA_CHECK(!Detail::VerifyIntervals({}, record, 0));
    }
}

/**
 * @brief Inject wrong physical addresses and hash states into private copies of two records.
 * @param file Closed temporary volume containing the original workspace.
 * @param options Same geometry and backend with background work disabled.
 */
void RejectDamage(const std::filesystem::path& file, const Options& options) {
    Detail::Engine engine;
    engine.Init(file, options);
    STRATA_CHECK(!engine.db_.error_);
    const auto revision = Detail::Get(engine, "/data").version_;
    STRATA_CHECK(revision > 0);
    Detail::SliceRecord first, second;
    const auto          span = static_cast<std::size_t>(options.page_size_);
    STRATA_CHECK(Detail::Load(engine, "/data", revision, 0, {}, &first).size() == span);
    STRATA_CHECK(Detail::Load(engine, "/data", revision, 1, {}, &second).size() == span);
    STRATA_CHECK(first.page_ == 0 && second.page_ == 1 && first.offset_ != second.offset_);

    /*
     * A mismatch in the last covered slice must leave even the first output byte alone.
     * No bytes on the host are changed by these injections.
     */
    std::array<unsigned char, 8192> bytes{};
    auto rejected = [&](const Detail::SliceRecord& record, std::size_t start) {
        bytes.fill(71);
        STRATA_CHECK(engine.Run([&] {
            return Detail::ReadSlices(engine, record, start, bytes.size(), bytes.data()) ? 1 : 0;
        }) == -1 && errno == EIO);
        STRATA_CHECK(std::all_of(bytes.begin(), bytes.end(), [](auto byte) { return byte == 71; }));
    };
    auto bad    = first;
    bad.offset_ = second.offset_;
    rejected(bad, 1);
    bad = first;
    bad.states_[2] ^= 1;
    rejected(bad, 1);
    bad = first;
    bad.epoch_ += 2;
    rejected(bad, 1);
    rejected(first, span - bytes.size() + 1);
    rejected(first, SIZE_MAX);
    STRATA_CHECK(engine.Run([&] {
        return Detail::ReadSlices(engine, first, 1, bytes.size(), bytes.data()) ? 1 : 0;
    }) == 1);
}

/**
 * @brief Compare first-touch traffic and repeated small reads against independent source bytes.
 * @param volume Reopened volume with cold application caches.
 * @param fd Live descriptor.
 * @param model Exact reference contents.
 * @param span Configured page size.
 */
void Probe(Volume& volume, int fd, const Bytes& model, std::size_t span) {
    Bytes bytes(span);
    auto  match = [&](std::size_t offset, std::size_t count) {
        STRATA_CHECK(volume.Pread(fd, bytes.data(), count, offset) == static_cast<Number>(count));
        STRATA_CHECK(std::equal(bytes.begin(), bytes.begin() + count, model.begin() + offset));
    };

    /*
     * Touch each raw page once before any full scan. The first probe must still
     * verify every byte of the raw payload. The last group remains in the read-ahead window.
     */
    Detail::Profile cold, warm, scan;
    Detail::current_profile = &cold;
    for (std::size_t page = 64; page < 96; ++page) {
        match(page * span, 4096);
    }
    Detail::current_profile = &scan;
    for (std::size_t pos = 0; pos < model.size(); pos += span) {
        match(pos, span);
    }

    /*
     * Vary both the page and the in-page offset while avoiding the dense LRU.
     * Include the first and last byte, unaligned slices and a cross-page read.
     */
    std::mt19937 random(54321);
    Detail::current_profile = &warm;
    for (int i = 0; i < 1024; ++i) {
        match(4 * span + (random() % (32 * span / 4096)) * 4096, 4096);
    }
    Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
    STRATA_CHECK(scan.read_groups_ > 0);
    STRATA_CHECK(cold.read_bytes_ == 32 * span && !cold.slice_hits_);
    STRATA_CHECK(warm.read_bytes_ == 1024 * 4096 && warm.slice_hits_ == 1024);
    std::printf(
        "page %zu groups %llu cold_bytes_per_read %llu warm_bytes_per_read %llu hits %llu\n",
        span,
        static_cast<unsigned long long>(scan.read_groups_),
        static_cast<unsigned long long>(cold.read_bytes_ / 32),
        static_cast<unsigned long long>(warm.read_bytes_ / 1024),
        static_cast<unsigned long long>(warm.slice_hits_));
#endif
    match(4 * span, 1);
    match(5 * span - 1, 1);
    match(4 * span + 4093, span / 2);
    match(5 * span - 19, 4117);

    /*
     * A compressible page, an implicit zero suffix and a hole must use the
     * ordinary decoder. A revision switch cannot turn them into raw offsets.
     */
    for (auto page : {40, 41, 42}) {
        match(page * span + span / 2 - 3, 4111);
    }
}

#ifndef STRATA_NO_COMPRESSION
/**
 * @brief Exercise the probe boundary with the actual codec and a compressible tail.
 * @param zstd Whether to test Zstandard or DEFLATE.
 */
void PrefixProbe(bool zstd) {
    Options options;
    options.zstd_                 = zstd;
    options.adaptive_compression_ = false;
    Detail::PageCodec codec;
    Bytes             input(65536, 'z'), prefix, stored, plain(input.size());
    std::mt19937      random(28491);

    /*
     * A 1 KiB payload always gets one full trial, even if it saves only a few
     * bytes. The same bytes at the start of a longer page control the decision.
     */
    bool smallSaving = false;
    for (std::size_t count = 900; count <= 1024; ++count) {
        std::generate_n(input.begin(), count, [&] { return random() & 255; });
        STRATA_CHECK(!codec.Encode(Detail::ByteView(input).first(1024), prefix, options));
        STRATA_CHECK(prefix.empty() || prefix.size() < 1024);
        smallSaving |= prefix.size() >= 992;
        STRATA_CHECK(!codec.Encode(input, stored, options));
        if (prefix.empty() || prefix.size() >= 992) {
            STRATA_CHECK(stored.empty());
        } else {
            STRATA_CHECK(!stored.empty() && stored.size() < input.size());
            STRATA_CHECK(!codec.Decode(stored, plain, options) && plain == input);
        }
    }
    STRATA_CHECK(smallSaving && prefix.empty() && stored.empty());

    /*
     * The legacy sampler can find the long run behind a noisy prefix. Reuse
     * the destination to catch stale candidates on a later refusal.
     */
    options.prefix_probe_ = false;
    STRATA_CHECK(!codec.Encode(input, stored, options) && !stored.empty());
    const auto legacy = stored.size();
    STRATA_CHECK(!codec.Decode(stored, plain, options) && plain == input);
    options.prefix_probe_ = true;
    STRATA_CHECK(!codec.Encode(input, stored, options) && stored.empty());
    std::printf(
        "probe %s mixed page raw %zu legacy %zu\n",
        zstd ? "zstd" : "deflate",
        input.size(),
        legacy);

    std::fill(input.begin(), input.end(), 'a');
    for (const auto length : {1, 31, 32, 1023, 1024, 1025, 4096}) {
        const auto source = Detail::ByteView(input).first(length);
        STRATA_CHECK(!codec.Encode(source, stored, options));
        STRATA_CHECK(stored.empty() || stored.size() < source.size());
        if (length >= 31) {
            STRATA_CHECK(!stored.empty());
            plain.resize(length);
            STRATA_CHECK(!codec.Decode(stored, plain, options));
            STRATA_CHECK(std::equal(plain.begin(), plain.end(), source.begin()));
        }
    }
    options.compression_ = 0;
    STRATA_CHECK(!codec.Encode(input, stored, options) && stored.empty());
}

/**
 * @brief Verify mixed-length frames with each possible position of a compressed page.
 * @param file Fresh host file for this geometry.
 * @param backend Metadata implementation.
 * @param span Uncompressed page length.
 */
void Compressed(const std::filesystem::path& file, MetadataBackend backend, std::size_t span) {
    Options options{.metadata_backend_ = backend, .log_wal_ = false};
    options.page_size_             = span;
    options.cache_bytes_           = 64 * span;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    options.span_deduplication_    = false;
    options.adaptive_compression_  = false;
    std::mt19937 random(90437);
    Bytes        data(span * 128);
    for (std::size_t i = 0; i < 128; ++i) {
        auto first = data.begin() + i * span;
        if (i % 4 == (i / 4) % 4 || i / 4 % 7 == 0) {
            std::fill_n(first, span, static_cast<unsigned char>(i + 1));
        } else {
            std::generate_n(first, span, [&] { return 1 + random() % 255; });
        }
    }
    Number base = 0;
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        const auto fd = volume.Open("/mixed", O_CREAT | O_RDWR);
        STRATA_CHECK(
            fd >= 0 &&
            volume.Write(fd, data.data(), data.size()) == static_cast<Number>(data.size()));
        STRATA_CHECK(volume.Close(fd) == 0 && volume.CreateSnapshot(base) == 0);
        STRATA_CHECK(volume.Shutdown() == 0);
    }
    for (const bool group : {true, false}) {
        options.compressed_readahead_ = group;
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        const auto fd = volume.Open("/mixed", O_RDWR);
        STRATA_CHECK(fd >= 0);
        Detail::Profile profile;
        Detail::current_profile = &profile;
        Bytes page(span);
        for (std::size_t i = 0; i < data.size(); i += span) {
            STRATA_CHECK(volume.Pread(fd, page.data(), span, i) == static_cast<Number>(span));
            STRATA_CHECK(std::equal(page.begin(), page.end(), data.begin() + i));
        }
        Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
        STRATA_CHECK((profile.compressed_groups_ > 0) == group);
#endif
        for (std::size_t i = 0; i < 512; ++i) {
            const auto start = random() % (data.size() - 4097);
            STRATA_CHECK(volume.Pread(fd, page.data(), 4097, start) == 4097);
            STRATA_CHECK(std::equal(page.begin(), page.begin() + 4097, data.begin() + start));
        }
        const auto pos = 9 * span - 3;
        STRATA_CHECK(volume.Pwrite(fd, "overlap", 7, pos) == 7 && volume.Close(fd) == 0);
        Bytes changed = data, result;
        std::copy_n("overlap", 7, changed.begin() + pos);
        STRATA_CHECK(volume.ReadFile("/mixed", result) == 0 && result == changed);
        STRATA_CHECK(volume.ReadFileVersion("/mixed", base, result) == 0 && result == data);
        STRATA_CHECK(volume.Rollback(base) == 0);
        STRATA_CHECK(volume.ReadFile("/mixed", result) == 0 && result == data);
        STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    }
}
#endif

#ifdef STRATA_HAS_ZSTD
/**
 * @brief Cross-decode serial and batched frames and reject truncated or damaged inputs.
 */
void FrameBatches() {
    Options serial, parallel;
    serial.parallel_frames_ = false;
    Detail::PageCodec single, batch;
    std::mt19937      random(104093);
    Bytes             source, first, second, output;
    std::size_t       indexed = 0;
    for (std::size_t i = 0; i < 512; ++i) {
        constexpr std::array<std::size_t, 8> kSizes = {
            16384, 32767, 32768, 32769, 49151, 49152, 65535, 65536};
        const auto length = i & 8 ? 16384 + random() % 49153 : kSizes[i % kSizes.size()];
        source.resize(length);
        output.resize(length);
        std::generate(source.begin(), source.end(), [&] { return 1 + random() % 24; });
        STRATA_CHECK(!single.Encode(source, first, serial) && !first.empty());
        STRATA_CHECK(!batch.Encode(source, second, parallel) && second == first);
        STRATA_CHECK(!batch.Decode(first, output, parallel) && output == source);
        std::fill(output.begin(), output.end(), 0);
        STRATA_CHECK(!single.Decode(second, output, serial) && output == source);
        Detail::SliceRecord frames;
        frames.length_ = static_cast<std::uint32_t>(length);
        if (length >= 32768 && Detail::PageCodec::IndexFrames(second, frames)) {
            ++indexed;
            STRATA_CHECK(
                batch.Decode(Detail::ByteView(second).first(second.size() - 1), output, parallel) ==
                EIO);
            second[frames.ends_.front()] ^= 255;
            STRATA_CHECK(batch.Decode(second, output, parallel) == EIO);

            /*
             * A well-delimited frame declares 8192 bytes but its final raw
             * block is empty. Indexing succeeds, so a lane must report the
             * length error and every other lane must finish before reuse.
             */
            constexpr std::array<unsigned char, 10> kEmptyFrame = {
                0x28, 0xb5, 0x2f, 0xfd, 0x60, 0x00, 0x1f, 1, 0, 0};
            const auto at = frames.ends_.front();
            second.erase(second.begin() + at, second.begin() + frames.ends_[1]);
            second.insert(second.begin() + at, kEmptyFrame.begin(), kEmptyFrame.end());
            STRATA_CHECK(Detail::PageCodec::IndexFrames(second, frames));
            STRATA_CHECK(batch.Decode(second, output, parallel) == EIO);
            STRATA_CHECK(!batch.Decode(first, output, parallel) && output == source);
        }
    }
    STRATA_CHECK(indexed > 128);
    std::printf("cross-decode 512 pages, damaged frame checks %zu\n", indexed);
}

/**
 * @brief Exercise frame cuts, final short hash words and independently verified reads.
 * @param file New packed LOG volume for the test.
 */
void FrameReads(const std::filesystem::path& file) {
    constexpr std::size_t kSpan  = 65536;
    constexpr auto        kFrame = Detail::SliceRecord::frame_bytes_;
    Options               options;
    options.cache_bytes_           = 64 * kSpan;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    options.span_deduplication_    = false;
    options.seekable_compression_  = true;
    Bytes        model(96 * kSpan);
    std::mt19937 random(48916);

    /*
     * Neighboring frames have different alphabets. Make the last nonzero
     * byte end at each possible hash-word alignment, including the boundary.
     */
    for (std::size_t i = 0; i < model.size(); ++i) {
        model[i] = 1 + random() % 24 + (i / kFrame % 4) * 24;
    }
    for (std::size_t i = 0; i < 16; ++i) {
        std::fill_n(model.begin() + (i + 1) * kSpan - i, i, 0);
    }
    Number base = 0;
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        const auto fd = volume.Open("/frames", O_CREAT | O_RDWR);
        STRATA_CHECK(fd >= 0);
        STRATA_CHECK(
            volume.Pwrite(fd, model.data(), model.size(), 0) == static_cast<Number>(model.size()));
        STRATA_CHECK(volume.Close(fd) == 0 && volume.CreateSnapshot(base) == 0);
        STRATA_CHECK(volume.Flush() == 0 && volume.Shutdown() == 0);
    }

    /*
     * Turn off segmented writes on reopen. The old frames must remain readable.
     */
    options.seekable_compression_ = false;
    {
        Detail::Engine engine;
        engine.Init(file, options);
        STRATA_CHECK(!engine.db_.error_);
        const auto revision = Detail::Get(engine, "/frames").version_;
        STRATA_CHECK(revision > 0);
        Bytes result(kSpan);
        for (std::size_t i = 0; i < 16; ++i) {
            Detail::SliceRecord record;
            Bytes               decoded;
            /*
             * Use the descriptor operation boundary after each set of injected
             * I/O failures so no prior sticky error can mask a fresh lookup.
             */
            STRATA_CHECK(engine.Run([&] {
                decoded = Detail::Load(engine, "/frames", revision, i, {}, &record);
                return 0;
            }) == 0);
            if (record.page_ != static_cast<Number>(i) || !record.ends_.front()) {
                std::fprintf(
                    stderr,
                    "Missing frame index at %zu, length %u, stored %u\n",
                    i,
                    record.length_,
                    record.stored_);
                STRATA_CHECK(false);
            }
            STRATA_CHECK(record.length_ == kSpan - i && record.stored_ < record.length_);
            STRATA_CHECK(decoded.size() == record.length_);
            STRATA_CHECK(std::equal(decoded.begin(), decoded.end(), model.begin() + i * kSpan));
            for (std::size_t j = 0; j < 128; ++j) {
                const auto start = j ? random() % record.length_ : kFrame - 1;
                const auto count = j ? 1 + random() % (record.length_ - start) : kFrame + 2;
                STRATA_CHECK(Detail::ReadSlices(engine, record, start, count, result.data()));
                STRATA_CHECK(
                    std::equal(
                        result.begin(), result.begin() + count, model.begin() + i * kSpan + start));
            }

            /*
             * Neither an invalid encoded interval nor a wrong end state may
             * expose an unverified prefix to the caller.
             */
            for (unsigned fault = 0; fault < 4; ++fault) {
                auto bad = record;
                if (!fault) {
                    bad.ends_[1] = bad.ends_[0];
                } else if (fault == 1) {
                    bad.ends_[1] = 65535;
                } else if (fault == 2) {
                    bad.states_[3] ^= 1;
                } else {
                    bad.epoch_ += 2;
                }
                std::fill(result.begin(), result.end(), 71);
                STRATA_CHECK(engine.Run([&] {
                    return Detail::ReadSlices(engine, bad, kFrame, kFrame, result.data()) ? 1 : 0;
                }) == -1 && errno == EIO);
                STRATA_CHECK(
                    std::all_of(result.begin(), result.end(), [](auto v) { return v == 71; }));
            }
        }
    }

    Volume volume;
    STRATA_CHECK(volume.Attach(file, options) == 0);
    const auto fd = volume.Open("/frames", O_RDWR);
    STRATA_CHECK(fd >= 0);
    Bytes page(kSpan);
    for (std::size_t i = 0; i < model.size(); i += kSpan) {
        STRATA_CHECK(volume.Pread(fd, page.data(), kSpan, i) == static_cast<Number>(kSpan));
        STRATA_CHECK(std::equal(page.begin(), page.end(), model.begin() + i));
    }
    for (std::size_t i = 0; i < 1024; ++i) {
        const auto offset = random() % (model.size() - 4097);
        STRATA_CHECK(volume.Pread(fd, page.data(), 4097, offset) == 4097);
        STRATA_CHECK(std::equal(page.begin(), page.begin() + 4097, model.begin() + offset));
    }
    const auto pos = 85 * kSpan + kFrame - 2;
    STRATA_CHECK(volume.Pwrite(fd, "change", 6, pos) == 6 && volume.Close(fd) == 0);
    Number changed = 0;
    STRATA_CHECK(volume.CreateSnapshot(changed) == 0 && changed > base);
    STRATA_CHECK(volume.Compact() == 0 && volume.Rollback(base) == 0);
    Bytes result;
    STRATA_CHECK(volume.ReadFile("/frames", result) == 0 && result == model);
    std::copy_n("change", 6, model.begin() + pos);
    STRATA_CHECK(volume.ReadFileVersion("/frames", changed, result) == 0 && result == model);
    STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
}
#endif

/**
 * @brief Verify that a full scattered LRU still admits a stream within its grant.
 * @param span Configured logical page width.
 */
void FullCache(std::size_t span) {
    constexpr std::size_t kCapacity = 128;
    constexpr std::size_t kPages    = Detail::kPageGroup + 1;
    Detail::ReadCache     cache;
    for (std::size_t i = 0; i < kCapacity; ++i) {
        cache.Insert("/prior", 1, i, Bytes(span, static_cast<unsigned char>(i)), kCapacity);
    }
    STRATA_CHECK(cache.Occupied() == kCapacity);
    cache.Trim(kCapacity - 1);
    STRATA_CHECK(cache.Occupied() == kCapacity - 1);
    STRATA_CHECK(!cache.Find("/prior", 1, kCapacity - 1));
    STRATA_CHECK(cache.Find("/prior", 1, 0) && cache.Find("/prior", 1, kCapacity - 2));
    cache.Insert("/prior", 1, kCapacity - 1, Bytes(span, kCapacity - 1), kCapacity);
    STRATA_CHECK(cache.Occupied() == kCapacity);
    STRATA_CHECK(cache.Slices("/video", 2, 0, span, kCapacity, false) == nullptr);
    STRATA_CHECK(cache.Slices("/video", 2, 0, span, kCapacity, true));
    STRATA_CHECK(cache.Occupied() == kCapacity && cache.slices_.Prepare());
    STRATA_CHECK(!cache.Advance(11, 42, 0, true));
    STRATA_CHECK(!cache.Advance(12, 42, 1, true));
    STRATA_CHECK(!cache.Advance(12, 43, 2, true));
    STRATA_CHECK(cache.Advance(12, 43, 3, true));
    STRATA_CHECK(!cache.Advance(12, 43, 4, false));
    STRATA_CHECK(!cache.Advance(12, 43, 5, true));
    for (std::size_t i = 0; i < kCapacity; ++i) {
        const auto* page = cache.Find("/prior", 1, i);
        if (i < kCapacity - kPages) {
            STRATA_CHECK(page && page->size() == span && page->back() == i);
        } else {
            STRATA_CHECK(!page);
        }
    }

    /*
     * Exercise all the surviving links under eviction, then give the
     * reservation back and grow the slot array to the original capacity.
     */
    for (std::size_t i = 0; i < kCapacity * 2; ++i) {
        cache.Insert("/next", 3, i, Bytes(span, static_cast<unsigned char>(i)), kCapacity);
        STRATA_CHECK(cache.Occupied() == kCapacity);
    }
    cache.ClearRange();
    STRATA_CHECK(cache.Occupied() == kCapacity - kPages);
    for (std::size_t i = 0; i < kPages; ++i) {
        cache.Insert("/tail", 4, i, Bytes(span, 1), kCapacity);
    }
    STRATA_CHECK(cache.Occupied() == kCapacity);
    for (std::size_t i = kCapacity + kPages; i < kCapacity * 2; ++i) {
        const auto* page = cache.Find("/next", 3, i);
        STRATA_CHECK(page && page->back() == i);
    }
}

/**
 * @brief Check multi-file raw checkpoints and the newest overlapping delta against a byte model.
 * @param file Disposable workspace.
 * @param backend Storage format under test.
 * @param span Page size.
 */
void Alternate(const std::filesystem::path& file, MetadataBackend backend, std::size_t span) {
    Options options{.metadata_backend_ = backend, .log_wal_ = false};
    options.page_size_               = span;
    options.cache_bytes_             = 64 * span;
    options.gc_interval_ms_          = 0;
    options.writeback_interval_ms_   = 0;
    options.writeback_bytes_         = 0;
    options.compression_             = 0;
    options.span_deduplication_      = false;
    constexpr std::size_t     kFiles = 12;
    constexpr std::size_t     kPages = 16;
    constexpr std::size_t     kPatch = 4096;
    std::array<Bytes, kFiles> originals;
    std::array<int, kFiles>   handles{};
    std::mt19937              random(55991);
    const auto                name = [](std::size_t i) { return "/file" + std::to_string(i); };
    Number                    base = 0, edited = 0;
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        for (std::size_t i = 0; i < kFiles; ++i) {
            auto& bytes = originals[i];
            bytes.resize(kPages * span);
            std::generate(bytes.begin(), bytes.end(), [&] { return 1 + random() % 255; });
            const auto fd = volume.Open(name(i), O_CREAT | O_EXCL | O_RDWR);
            STRATA_CHECK(
                fd >= 0 &&
                volume.Write(fd, bytes.data(), bytes.size()) == static_cast<Number>(bytes.size()));
            STRATA_CHECK(volume.Close(fd) == 0);
        }
        STRATA_CHECK(volume.CreateSnapshot(base) == 0 && volume.Shutdown() == 0);
    }

    auto  model = originals.front();
    Bytes scratch(span);
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        for (std::size_t i = 0; i < kFiles; ++i) {
            handles[i] = volume.Open(name(i), O_RDWR);
            STRATA_CHECK(handles[i] >= 0);
        }
        auto check = [&](std::size_t i, std::size_t pos, std::size_t count) {
            const auto& bytes = i ? originals[i] : model;
            STRATA_CHECK(
                volume.Pread(handles[i], scratch.data(), count, pos) == static_cast<Number>(count));
            STRATA_CHECK(std::equal(scratch.begin(), scratch.begin() + count, bytes.begin() + pos));
        };

        /*
         * Each file fits individually. Together they evict the decoded pages
         * three times over. No request may see the previous file's page zero.
         */
        for (std::size_t page = 0; page < kPages; ++page) {
            for (std::size_t i = 0; i < kFiles; ++i) {
                check(i, page * span, span);
            }
        }
        Detail::Profile hits;
        Detail::current_profile = &hits;
        for (std::size_t page = 0; page < kPages; ++page) {
            for (std::size_t i = 0; i < kFiles; ++i) {
                check(i, page * span + (i % 4) * kPatch, kPatch);
            }
        }
        Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
        STRATA_CHECK(hits.slice_hits_ >= kFiles * kPages / 2);
        STRATA_CHECK(hits.read_bytes_ <= kFiles * kPages * kPatch);
#endif
        /*
         * Each file is smaller than the grant. A scan of this larger set
         * should still batch consecutive pages, even after alternating reads.
         * Crossing back to a previous descriptor must not reuse a peer window.
         */
        Detail::Profile flow;
        Detail::current_profile = &flow;
        for (std::size_t i = 0; i < kFiles; ++i) {
            for (std::size_t page = 0; page < kPages; ++page) {
                check(i, page * span, span);
            }
        }
        Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
        STRATA_CHECK(flow.read_groups_ >= kFiles);
#endif
        check(0, span - 9, 1024);
        check(1, kPatch - 1, 2);

        /*
         * Newer disjoint edits must not hide a fully covered interval.
         * A newer partially overlapping edit must force a complete replay.
         */
        auto change = [&](std::size_t pos, std::size_t len, unsigned char value) {
            std::fill_n(scratch.begin(), len, value);
            STRATA_CHECK(
                volume.Pwrite(handles[0], scratch.data(), len, pos) == static_cast<Number>(len));
            std::fill_n(model.begin() + pos, len, value);
            STRATA_CHECK(volume.Flush() == 0);
        };
        change(kPatch, kPatch, 91);
        change(3 * kPatch, 30, 15);
        change(2 * kPatch - 17, 48, 37);
        STRATA_CHECK(volume.CreateSnapshot(edited) == 0);
        for (auto fd : handles) {
            STRATA_CHECK(volume.Close(fd) == 0);
        }
        STRATA_CHECK(volume.Shutdown() == 0);
    }
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        const auto fd   = volume.Open(name(0), O_RDONLY);
        const auto peer = volume.Open(name(1), O_RDONLY);
        STRATA_CHECK(fd >= 0 && peer >= 0);
        auto match = [&](std::size_t pos, std::size_t count) {
            STRATA_CHECK(
                volume.Pread(fd, scratch.data(), count, pos) == static_cast<Number>(count));
            STRATA_CHECK(std::equal(scratch.begin(), scratch.begin() + count, model.begin() + pos));
        };
        Detail::Profile patch;
        Detail::current_profile = &patch;
        match(kPatch + 5, 128);
        match(2 * kPatch, 16);
        Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
        STRATA_CHECK(patch.read_bytes_ == kPatch + 48);
#endif
        match(kPatch, kPatch);
        match(0, span);
        STRATA_CHECK(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
        STRATA_CHECK(volume.Compact() == 0);
        match(kPatch - 13, kPatch + 64);
        STRATA_CHECK(volume.Close(fd) == 0 && volume.Close(peer) == 0);
        Bytes result;
        STRATA_CHECK(volume.Rollback(base) == 0);
        for (std::size_t i = 0; i < kFiles; ++i) {
            STRATA_CHECK(volume.ReadFile(name(i), result) == 0 && result == originals[i]);
        }
        STRATA_CHECK(volume.ReadFileVersion(name(0), edited, result) == 0 && result == model);
        STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
    }
}

#ifndef STRATA_NO_METADATA
/**
 * @brief Check first-touch slices and dense overlays across spills, maintenance and rollback.
 * @param file Path of a fresh test-only LOG volume.
 */
void Scattered(const std::filesystem::path& file) {
    constexpr std::size_t kPage  = 65536;
    constexpr std::size_t kCell  = 4096;
    constexpr std::size_t kPages = 192;
    constexpr std::size_t kFiles = 4;
    Options               options{.metadata_backend_ = MetadataBackend::LOG, .log_wal_ = false};
    options.page_size_             = kPage;
    options.cache_bytes_           = 32 << 20;
    options.writeback_bytes_       = 32 << 20;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    options.span_deduplication_    = false;
    options.compression_           = 0;

    Volume volume;
    STRATA_CHECK(volume.Attach(file, options) == 0);
    std::array<int, kFiles>   handles;
    std::array<Bytes, kFiles> model;
    std::mt19937              random(9182);
    const auto                name = [](std::size_t i) { return "/sequence-" + std::to_string(i); };
    for (std::size_t i = 0; i < kFiles; ++i) {
        handles[i] = volume.Open(name(i), O_RDWR | O_CREAT);
        STRATA_CHECK(handles[i] >= 0);
        model[i].resize(kPages * kPage);
        std::generate(model[i].begin(), model[i].end(), [&] { return 1 + random() % 255; });
    }
    for (std::size_t i = 0; i < kFiles; ++i) {
        for (std::size_t j = 0; j < kPages; ++j) {
            STRATA_CHECK(volume.Write(handles[i], model[i].data() + j * kPage, kPage) == kPage);
        }
    }
    Number base = 0, edited = 0;
    STRATA_CHECK(volume.Flush() == 0 && volume.CreateSnapshot(base) == 0);

    /*
     * No prior reads have primed a checkpoint. The first two files have
     * already lost their dense images to subsequent writers.
     */
    Bytes           output(kPages * kPage);
    Detail::Profile first;
    Detail::current_profile = &first;
    for (std::size_t j = 0; j < kPages; ++j) {
        const auto pos = j * kPage + (j % 16) * kCell;
        const auto i   = j % 2;
        STRATA_CHECK(volume.Pread(handles[i], output.data(), kCell, pos) == kCell);
        STRATA_CHECK(std::equal(output.begin(), output.begin() + kCell, model[i].begin() + pos));
    }
    Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
    STRATA_CHECK(first.slice_hits_ >= kPages / 2 && first.read_bytes_ <= 2 * kPages * kCell);
#endif

    /*
     * Alternate descriptors, overwrite a cell twice, and force a ninth edit
     * after publication. The final overlapping patch straddles two cells.
     */
    const auto original = model;
    Bytes      patch(kCell);
    auto       change = [&](std::size_t i, std::size_t pos) {
        std::generate(patch.begin(), patch.end(), [&] { return 1 + random() % 255; });
        STRATA_CHECK(volume.Pwrite(handles[i], patch.data(), kCell, pos) == kCell);
        std::copy(patch.begin(), patch.end(), model[i].begin() + pos);
    };
    for (std::size_t cell = 0; cell <= 8; ++cell) {
        for (std::size_t page = 0; page < kPages; ++page) {
            for (std::size_t i = 0; i < kFiles; ++i) {
                change(i, page * kPage + (cell % 8) * 2 * kCell);
            }
        }
    }
    STRATA_CHECK(volume.Flush() == 0 && volume.CreateSnapshot(edited) == 0 && edited > base);
    const auto previous = model[0];
    change(0, kCell - 11);
    change(0, kCell + 17);
    STRATA_CHECK(volume.Flush() == 0);
    for (auto fd : handles) {
        STRATA_CHECK(volume.Close(fd) == 0);
    }
    STRATA_CHECK(volume.Shutdown() == 0);

    Volume reader;
    STRATA_CHECK(reader.Attach(file, options) == 0);
    /*
     * Hold all four descriptions during the scan. Each file individually
     * fits in the grant, while the shared working set exceeds it.
     */
    for (std::size_t i = 0; i < kFiles; ++i) {
        handles[i] = reader.Open(name(i), O_RDONLY);
        STRATA_CHECK(handles[i] >= 0);
    }
    Detail::Profile replay;
    Detail::current_profile = &replay;
    for (std::size_t i = 0; i < kFiles; ++i) {
        STRATA_CHECK(
            reader.Pread(handles[i], output.data(), output.size(), 0) ==
            static_cast<Number>(output.size()));
        STRATA_CHECK(output == model[i]);
    }
    Detail::current_profile = nullptr;
    for (auto fd : handles) {
        STRATA_CHECK(reader.Close(fd) == 0);
    }
#ifndef STRATA_NO_PERF
    STRATA_CHECK(replay.delta_groups_ > 0);
#endif
    STRATA_CHECK(reader.Compact() == 0 && reader.VerifyStorage() == 0);
    for (std::size_t i = 0; i < kFiles; ++i) {
        STRATA_CHECK(
            reader.PreadVersion(name(i), edited, output.data(), output.size(), 0) ==
            static_cast<Number>(output.size()));
        STRATA_CHECK(output == (i ? model[i] : previous));
    }
    STRATA_CHECK(reader.Rollback(base) == 0);
    for (std::size_t i = 0; i < kFiles; ++i) {
        STRATA_CHECK(reader.ReadFile(name(i), output) == 0 && output == original[i]);
    }
    STRATA_CHECK(reader.VerifyStorage() == 0 && reader.Shutdown() == 0);
}
#endif

/**
 * @brief Exercise live overlays, compaction, truncation, name reuse and durable rollback.
 * @param file Fresh disposable host file.
 * @param backend Storage format being tested.
 * @param span Logical page size in bytes.
 */
void Run(const std::filesystem::path& file, MetadataBackend backend, std::size_t span) {
    auto alternate = file;
    alternate += ".alternate";
    Alternate(alternate, backend, span);
#ifndef STRATA_NO_COMPRESSION
    auto mixed = file;
    mixed += ".mixed";
    Compressed(mixed, backend, span);
#endif
    Options options{.metadata_backend_ = backend, .log_wal_ = false};
    options.page_size_             = span;
    options.cache_bytes_           = 64 * span;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    options.mapped_read_bytes_     = span == 32768 ? 1 << 20 : 0;
    Bytes        original(128 * span);
    std::mt19937 random(391);
    std::generate(original.begin(), original.end(), [&] { return 1 + random() % 255; });
    std::fill_n(original.begin() + 40 * span, span, 31);
    std::fill(original.begin() + 41 * span + span / 2, original.begin() + 43 * span, 0);

    /*
     * Use independent gap bytes. A one-byte-shifted copy of the first page
     * would be shared by M4 and could not test two independent raw slices.
     */
    Number base = 0, changed = 0;
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        Bytes filler(span);
        std::generate(filler.begin(), filler.end(), [&] { return 1 + random() % 255; });
        const int gap = volume.Open("/gap", O_RDWR | O_CREAT);
        STRATA_CHECK(
            gap >= 0 && volume.Write(gap, filler.data(), span) == static_cast<Number>(span));
        STRATA_CHECK(volume.Close(gap) == 0);
        const int fd = volume.Open("/data", O_RDWR | O_CREAT);
        STRATA_CHECK(
            fd >= 0 && volume.Write(fd, original.data(), original.size()) ==
                           static_cast<Number>(original.size()));
        STRATA_CHECK(volume.Close(fd) == 0 && volume.Unlink("/gap") == 0);
        STRATA_CHECK(volume.CreateSnapshot(base) == 0 && volume.Shutdown() == 0);
    }
    RejectDamage(file, options);

    Bytes      model    = original, output(model.size());
    const auto boundary = 5 * span;
    auto       check    = [&](Volume& volume, int fd, std::size_t pos, std::size_t size) {
        STRATA_CHECK(volume.Pread(fd, output.data(), size, pos) == static_cast<Number>(size));
        STRATA_CHECK(std::equal(output.begin(), output.begin() + size, model.begin() + pos));
    };
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        int fd = volume.Open("/data", O_RDWR);
        STRATA_CHECK(fd >= 0);
        Probe(volume, fd, original, span);
        STRATA_CHECK(volume.TriggerMaintenance() == 0 && volume.WaitForMaintenance() == 0);
        STRATA_CHECK(volume.Compact() == 0);
        check(volume, fd, 5 * span + 4090, 1024);
        check(volume, fd, 0, model.size());

        /*
         * Two unflushed edits overlap a page boundary. Include unchanged bytes
         * from both pages in the probe before draining the write buffer.
         */
        for (auto start : {boundary - 103, boundary - 11}) {
            std::array<unsigned char, 300> patch{};
            std::generate(patch.begin(), patch.end(), [&] { return random(); });
            STRATA_CHECK(
                volume.Pwrite(fd, patch.data(), patch.size(), start) ==
                static_cast<Number>(patch.size()));
            std::copy(patch.begin(), patch.end(), model.begin() + start);
            check(volume, fd, boundary - 200, 600);
        }
        STRATA_CHECK(volume.Flush() == 0 && volume.CreateSnapshot(changed) == 0);
        /*
         * Committing a patch now keeps its verified page hot. Check that copy
         * first, then force a fresh cache so the next scan must replay the
         * stored deltas instead of relying on incidental cache eviction.
         */
        check(volume, fd, boundary - 200, 600);
        check(volume, fd, 0, model.size());
        STRATA_CHECK(volume.Close(fd) == 0 && volume.Shutdown() == 0);
    }
    {
        Volume volume;
        STRATA_CHECK(volume.Attach(file, options) == 0);
        int fd = volume.Open("/data", O_RDWR);
        STRATA_CHECK(fd >= 0);
        Detail::Profile replay;
        Detail::current_profile = &replay;
        check(volume, fd, 0, model.size());
        Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
        STRATA_CHECK(replay.delta_groups_ > 0);
#endif

        /*
         * Evict the edited pages and demand the same range again. A raw
         * checkpoint from the base would incorrectly omit both patches.
         */
        check(volume, fd, boundary - 1000, 2000);
        STRATA_CHECK(
            volume.Ftruncate(fd, span + 17) == 0 && volume.Ftruncate(fd, model.size()) == 0);
        STRATA_CHECK(
            volume.PreadVersion("/data", changed, output.data(), output.size(), 0) ==
                static_cast<Number>(output.size()) &&
            output == model);
        std::fill(model.begin() + span + 17, model.end(), 0);
        check(volume, fd, 0, model.size());
        STRATA_CHECK(volume.Close(fd) == 0 && volume.Unlink("/data") == 0);
        fd = volume.Open("/data", O_CREAT | O_EXCL | O_RDWR);
        STRATA_CHECK(fd >= 0 && volume.Ftruncate(fd, model.size()) == 0);
        std::fill(model.begin(), model.end(), 0);
        check(volume, fd, 4093, 4096);
        STRATA_CHECK(volume.Close(fd) == 0);
        STRATA_CHECK(volume.Rollback(base) == 0 && volume.Shutdown() == 0);
    }

    /*
     * Reopen the durable selector and ensure its bytes survive cache eviction.
     */
    Volume volume;
    STRATA_CHECK(volume.Attach(file, options) == 0 && volume.VerifyStorage() == 0);
    const int fd = volume.Open("/data", O_RDONLY);
    STRATA_CHECK(fd >= 0);
    Probe(volume, fd, original, span);
    STRATA_CHECK(volume.Close(fd) == 0);

    /*
     * Exercise both sides of the short-tail threshold. Each shrink starts
     * at the same full page, with the original bytes pinned by the snapshot.
     */
    for (auto cut : {1, 4095, 4096, 4097}) {
        const auto      keep = original.size() - cut;
        Detail::Profile shrink;
        Detail::current_profile = &shrink;
        STRATA_CHECK(volume.Truncate("/data", keep) == 0 && volume.Flush() == 0);
        Detail::current_profile = nullptr;
#ifndef STRATA_NO_PERF
        if (cut <= 4096) {
            STRATA_CHECK(shrink.bytes_ == static_cast<std::uint64_t>(cut));
        }
#endif
        STRATA_CHECK(volume.Truncate("/data", original.size()) == 0 && volume.Flush() == 0);
        STRATA_CHECK(volume.ReadFile("/data", output) == 0 && output.size() == original.size());
        STRATA_CHECK(std::equal(output.begin(), output.begin() + keep, original.begin()));
        STRATA_CHECK(
            std::all_of(output.begin() + keep, output.end(), [](auto v) { return v == 0; }));
        STRATA_CHECK(volume.Rollback(base) == 0 && volume.ReadFile("/data", output) == 0);
        STRATA_CHECK(output == original);
    }
    STRATA_CHECK(volume.VerifyStorage() == 0 && volume.Shutdown() == 0);
}

}

/**
 * @brief Run both read paths on every enabled storage format.
 * @return Zero after verifying all bytes and expected error paths.
 */
int main() {
    Checkpoints();
    auto root = std::filesystem::temp_directory_path() /
                ("strata-slices-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
#ifndef STRATA_NO_COMPRESSION
    PrefixProbe(false);
#endif
#ifdef STRATA_HAS_ZSTD
    PrefixProbe(true);
    FrameBatches();
    FrameReads(root / "framed");
#endif
#ifndef STRATA_NO_METADATA
    Scattered(root / "scattered");
#endif
    for (auto span : {32768, 65536}) {
        FullCache(span);
#ifndef STRATA_NO_SQLITE
        Run(root / ("sqlite-" + std::to_string(span)), MetadataBackend::SQLITE, span);
#endif
#ifndef STRATA_NO_METADATA
        Run(root / ("log-" + std::to_string(span)), MetadataBackend::LOG, span);
#endif
    }
    STRATA_CHECK(std::filesystem::remove_all(root) > 0);
    return 0;
}
