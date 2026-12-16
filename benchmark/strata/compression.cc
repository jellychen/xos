/**
 * @file compression.cc
 * @brief Measure payload and host allocation for a verified one-GiB ordinary file.
 */

#include "backend.h"
#include "workspace-fixture.h"

#include <components/strata/fs/byte-scan.h>
#include <components/strata/fs/dev-cxx.h>
#include <components/strata/fs/page-codec.h>
#include <components/strata/fs/profile.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>

#include <sys/stat.h>

namespace {

using namespace XOS::Strata;
using Clock   = std::chrono::steady_clock;
using Seconds = std::chrono::duration<double>;
using Bytes   = std::vector<unsigned char>;

/**
 * @brief Keep the working set small while streaming one GiB through the public API.
 */
constexpr std::size_t kChunk = 1U << 20, kCount = 1024;

/**
 * @brief Report a failed operation before leaving the disposable test directory.
 * @param ok Expected result.
 * @param line Original check site.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "Compression check failed at line %d, errno %d\n", line, errno);
        std::exit(1);
    }
}

#define STRATA_CHECK(expr) Check((expr), __LINE__)

#ifndef STRATA_NO_COMPRESSION
/**
 * @brief Measure only encoding and decoding, with a full comparison outside the timer.
 * @param pages Stable trimmed page spans in file order.
 * @param trial One-based round number.
 * @param mode Low bit selects parallelism, high bit selects prefix probing.
 */
void MeasureCodec(std::span<const Detail::ByteView> pages, unsigned trial, unsigned mode) {
    constexpr std::array<const char*, 4> kControls = {"legacy", "histogram", "serial", "default"};
    Options                              options;
    options.parallel_frames_ = mode & 1;
    options.prefix_probe_    = mode & 2;

    /*
     * All codec workspaces and destinations are reused across file boundaries.
     * Raw pages contribute their full size and no decoder time.
     */
    Detail::PageCodec codec;
    Bytes             output, plain;
    std::size_t       saved = 0, bytes = 0, count = 0;
    Seconds           pack{}, unpack{};
    for (const auto page : pages) {
        bytes += page.size();
        const auto start = Clock::now();
        const auto error = codec.Encode(page, output, options);
        pack += Clock::now() - start;
        STRATA_CHECK(!error);
        if (output.empty()) {
            continue;
        }
        STRATA_CHECK(output.size() < page.size());
        ++count;
        saved += page.size() - output.size();

        plain.resize(page.size());
        const auto decode = Clock::now();
        const auto status = codec.Decode(output, plain, options);
        unpack += Clock::now() - decode;
        STRATA_CHECK(!status && std::equal(plain.begin(), plain.end(), page.begin()));
    }

    std::printf(
        "%u,%s,%zu,%zu,%zu,%zu,%.6f,%.6f,pass\n",
        trial,
        kControls[mode],
        pages.size(),
        count,
        bytes,
        bytes - saved,
        pack.count() * 1000,
        unpack.count() * 1000);
    std::fflush(stdout);
}

/**
 * @brief Load one staged media category, then rotate four policies over identical bytes.
 * @param root Flat corpus no larger than one GiB. The test never writes to this directory.
 */
void CompareCodecs(const std::filesystem::path& root) {
    /*
     * Bound input memory and exclude directory scans, reads and zero trimming
     * from both timings. Each file starts a new logical page.
     */
    constexpr std::size_t              kLimit = 1U << 30;
    constexpr std::size_t              kPage  = 65536;
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::directory_iterator(root)) {
        STRATA_CHECK(entry.is_regular_file() && !entry.is_symlink());
        paths.push_back(entry.path());
    }
    std::sort(paths.begin(), paths.end());
    std::vector<Bytes>            files(paths.size());
    std::vector<Detail::ByteView> pages;
    std::size_t                   total = 0;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        const auto length = std::filesystem::file_size(paths[i]);
        STRATA_CHECK(length && length <= kLimit - total);
        total += length;
        auto& data = files[i];
        data.resize(length);
        std::ifstream stream(paths[i], std::ios::binary);
        STRATA_CHECK(stream.read(reinterpret_cast<char*>(data.data()), length).good());
        for (std::size_t pos = 0; pos < length; pos += kPage) {
            const auto page =
                Detail::ByteView(data).subspan(pos, std::min(kPage, data.size() - pos));
            if (const auto size = Detail::StoredPrefix(page)) {
                pages.push_back(page.first(size));
            }
        }
    }

    STRATA_CHECK(!pages.empty());
    std::puts("trial,control,pages,encoded,input_bytes,stored_bytes,pack_ms,unpack_ms,verified");
    for (unsigned trial = 0; trial < 8; ++trial) {
        for (unsigned step = 0; step < 4; ++step) {
            MeasureCodec(pages, trial + 1, (step + trial) % 4);
        }
    }
}
#endif

/**
 * @brief Regenerate the same unique pages for every codec level and for the reader.
 * @param bytes One MiB of reusable transfer space.
 * @param pattern Logs, alternating chunks, or random data with optional repetition.
 * @param index Zero-based chunk index.
 */
void Generate(Bytes& bytes, std::string_view pattern, std::size_t index) {
    constexpr std::size_t kPage = 64U << 10;
    if (pattern == "repeated") {
        index %= kCount / 2;
    }
    std::mt19937_64 random(1215 + index);
    if (pattern != "log" && (pattern != "mixed" || index % 2)) {
        for (std::size_t offset = 0; offset < kChunk; offset += 8) {
            const auto value = random();
            std::memcpy(bytes.data() + offset, &value, sizeof(value));
        }

        /*
         * Prevent sparse zero-tail removal from affecting the codec baseline.
         */
        for (std::size_t end = kPage; end <= kChunk; end += kPage) {
            if (!bytes[end - 1]) {
                bytes[end - 1] = 1;
            }
        }
        return;
    }

    /*
     * Give every record independent identifiers, latency and length. Exact page
     * deduplication would otherwise be counted as a saving from compression.
     */
    constexpr std::string_view kLine =
        "INFO GET /v1/items/........ response=200 latency_us=........ "
        "request=................ client=........ bytes=........";
    constexpr std::size_t kWidth = 128;
    static_assert(kLine.size() < kWidth);
    for (std::size_t offset = 0; offset < kChunk; offset += kWidth) {
        auto* row = bytes.data() + offset;
        std::memset(row, ' ', kWidth);
        std::memcpy(row, kLine.data(), kLine.size());
        row[kWidth - 1]                  = '\n';
        constexpr std::size_t kColumns[] = {
            kLine.find("items/") + 6,
            kLine.find("us=") + 3,
            kLine.find("request=") + 8,
            kLine.find("request=") + 16,
            kLine.find("client=") + 7,
            kLine.find("bytes=") + 6};
        for (auto column : kColumns) {
            auto value = random();
            for (unsigned digit = 0; digit < 8; ++digit) {
                row[column + digit] = "0123456789abcdef"[value & 15];
                value >>= 4;
            }
        }
    }
}

/**
 * @brief Alternate read-ahead policies on the same closed volume and verify every byte.
 * @param path Fresh volume removed after both readers finish.
 * @param pattern Reproducible one-GiB fixture kind.
 */
void CompareReads(const std::filesystem::path& path, std::string_view pattern) {
    const auto  options = TestOptions();
    Bytes       expected(kChunk), actual(kChunk);
    std::size_t copied = 0;
    {
        Dev::Workspace writer;
        Dev::File      file(writer);
        STRATA_CHECK(writer.Open(path, options) == Dev::Status::SUCCESS);
        STRATA_CHECK(file.Open("/data", O_WRONLY | O_CREAT | O_EXCL) == Dev::Status::SUCCESS);
        for (unsigned i = 0; i < kCount; ++i) {
            Generate(expected, pattern, i);
            STRATA_CHECK(file.Write(expected, copied) == Dev::Status::SUCCESS && copied == kChunk);
        }
        STRATA_CHECK(
            file.Close() == Dev::Status::SUCCESS && writer.Shutdown() == Dev::Status::SUCCESS);
    }
    for (unsigned trial = 1; trial <= 6; ++trial) {
        for (unsigned step = 0; step < 2; ++step) {
            auto settings                  = options;
            settings.compressed_readahead_ = (trial + step) % 2;
            Dev::Workspace reader;
            Dev::File      file(reader);
            STRATA_CHECK(reader.Open(path, settings) == Dev::Status::SUCCESS);
            STRATA_CHECK(file.Open("/data") == Dev::Status::SUCCESS);
            Detail::Profile profile;
            Detail::current_profile = &profile;
            Seconds elapsed{};
            for (unsigned i = 0; i < kCount; ++i) {
                Generate(expected, pattern, i);
                const auto start = Clock::now();
                STRATA_CHECK(file.Read(actual, copied) == Dev::Status::SUCCESS && copied == kChunk);
                elapsed += Clock::now() - start;
                STRATA_CHECK(actual == expected);
            }
            Detail::current_profile = nullptr;
            STRATA_CHECK(file.Read(actual, copied) == Dev::Status::SUCCESS && !copied);
            STRATA_CHECK(
                file.Close() == Dev::Status::SUCCESS && reader.Shutdown() == Dev::Status::SUCCESS);
            std::printf(
                "%.*s,%u,%u,%d,%zu,%.6f,%llu,%llu,%llu,%llu,pass\n",
                static_cast<int>(pattern.size()),
                pattern.data(),
                trial,
                step,
                settings.compressed_readahead_,
                kCount * kChunk,
                elapsed.count(),
                static_cast<unsigned long long>(profile.reads_),
                static_cast<unsigned long long>(profile.read_bytes_),
                static_cast<unsigned long long>(profile.read_groups_),
                static_cast<unsigned long long>(profile.compressed_groups_));
            std::fflush(stdout);
        }
    }
    STRATA_CHECK(std::filesystem::remove(path));
}

/**
 * @brief Measure a fresh closed volume and compare every reopened byte with its source.
 * @param path Unused test path reused only after removing the last verified sample.
 * @param pattern Input generator name.
 * @param level Requested compression level for this sample.
 * @param input Optional read-only regular file in place of generated data.
 * @param keep Also write the same input on the host and leave the pair for stat and du.
 */
void Measure(
    const std::filesystem::path& path,
    std::string_view             pattern,
    int                          level,
    bool                         keep  = false,
    const std::filesystem::path& input = {}) {
    auto options          = TestOptions();
    options.compression_  = level;
    const unsigned copies = pattern == "copies" ? 2 : 1;
    const auto     length = input.empty() ? kCount * kChunk : std::filesystem::file_size(input);
    Bytes          expected(kChunk), actual(kChunk);
    std::ifstream  source;
    if (!input.empty()) {
        source.open(input, std::ios::binary);
        STRATA_CHECK(source.good());
    }

    /*
     * Feed the reader from the original bytes on both passes. Partial final
     * chunks must keep their exact lengths, including any trailing zeros.
     */
    const auto next = [&](std::uintmax_t offset) {
        expected.resize(std::min<std::uintmax_t>(kChunk, length - offset));
        if (input.empty()) {
            Generate(expected, pattern, offset / kChunk);
        } else {
            source.read(reinterpret_cast<char*>(expected.data()), expected.size());
            STRATA_CHECK(source.good());
        }
    };
    std::size_t      copied = 0;
    Seconds          writes{}, barrier{}, reads{};
    WorkspaceFixture session;
    {
        Dev::Workspace workspace;
        Dev::File      file(workspace);
        std::ofstream  baseline;
        if (keep && input.empty()) {
            auto original = path;
            original.replace_extension(".original");
            baseline.open(original, std::ios::binary);
            STRATA_CHECK(baseline.good());
        }
        STRATA_CHECK(session.Open(workspace, path, options, true) == Dev::Status::SUCCESS);
        for (unsigned copy = 0; copy < copies; ++copy) {
            STRATA_CHECK(
                file.Open(copy ? "/copy" : "/data", O_WRONLY | O_CREAT | O_EXCL) ==
                Dev::Status::SUCCESS);
            for (std::uintmax_t i = 0; i < length; i += kChunk) {
                next(i);
                if (baseline.is_open()) {
                    baseline.write(reinterpret_cast<const char*>(expected.data()), expected.size());
                    STRATA_CHECK(baseline.good());
                }
                const auto begin = Clock::now();
                STRATA_CHECK(
                    file.Write(expected, copied) == Dev::Status::SUCCESS &&
                    copied == expected.size());
                writes += Clock::now() - begin;
            }
            const auto start = Clock::now();
            STRATA_CHECK(workspace.Flush() == Dev::Status::SUCCESS);
            barrier += Clock::now() - start;
            STRATA_CHECK(file.Close() == Dev::Status::SUCCESS);
        }
        if (baseline.is_open()) {
            baseline.close();
            STRATA_CHECK(baseline.good());
        }
        STRATA_CHECK(session.Close(workspace) == Dev::Status::SUCCESS);
    }

    /*
     * A sparse host file reports different values for EOF and allocated sectors.
     * Sample both before the independent reader can change the container.
     */
    struct stat host{};
    STRATA_CHECK(::stat(path.c_str(), &host) == 0);
    Space space;
    {
        Dev::Workspace workspace;
        Dev::File      file(workspace);
        Options        effective;
        STRATA_CHECK(session.Open(workspace, path, TestOptions(), false) == Dev::Status::SUCCESS);
        STRATA_CHECK(workspace.GetSettings(effective) == Dev::Status::SUCCESS);
        STRATA_CHECK(effective.compression_ == level);
        STRATA_CHECK(workspace.GetUsage(space) == Dev::Status::SUCCESS);
        const auto unique = pattern == "repeated" ? kCount / 2 : kCount;
        if (input.empty()) {
            STRATA_CHECK(space.raw_ == static_cast<std::int64_t>(unique * kChunk));
        } else {
            source.seekg(0);
            STRATA_CHECK(source.good());
            STRATA_CHECK(space.raw_ <= static_cast<std::int64_t>(length));
        }
        STRATA_CHECK(space.payload_ <= space.raw_);
        if (!level && input.empty()) {
            STRATA_CHECK(space.payload_ == space.raw_);
        }
        for (unsigned copy = 0; copy < copies; ++copy) {
            STRATA_CHECK(file.Open(copy ? "/copy" : "/data") == Dev::Status::SUCCESS);
            for (std::uintmax_t i = 0; i < length; i += kChunk) {
                next(i);
                actual.resize(expected.size());
                const auto begin = Clock::now();
                STRATA_CHECK(
                    file.Read(actual, copied) == Dev::Status::SUCCESS && copied == expected.size());
                reads += Clock::now() - begin;
                STRATA_CHECK(actual == expected);
            }
            STRATA_CHECK(file.Read(actual, copied) == Dev::Status::SUCCESS && !copied);
            STRATA_CHECK(file.Close() == Dev::Status::SUCCESS);
        }
        STRATA_CHECK(session.Close(workspace) == Dev::Status::SUCCESS);
    }

    STRATA_CHECK(space.metadata_log_ >= 0 && space.metadata_log_ <= (4LL << 20));
    std::printf(
        "%s,%.*s,%d,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%.6f,%.6f,%.6f,pass\n",
        options.metadata_backend_ == MetadataBackend::LOG ? "log" : "sqlite",
        static_cast<int>(pattern.size()),
        pattern.data(),
        level,
        static_cast<long long>(copies * length),
        static_cast<long long>(space.raw_),
        static_cast<long long>(space.payload_),
        static_cast<long long>(host.st_size),
        static_cast<long long>(host.st_blocks) * 512,
        static_cast<long long>(space.metadata_pages_),
        static_cast<long long>(space.metadata_log_),
        writes.count(),
        barrier.count(),
        reads.count());
    std::fflush(stdout);
    if (!keep) {
        STRATA_CHECK(std::filesystem::remove(path));
    }
}

}

/**
 * @brief Compare the shipping level with uncompressed storage and a higher level.
 * @param argc Argument count including the executable.
 * @param argv Use --codecs with a staged flat directory to isolate codec time.
 * Other modes use --host with a new directory, --read-groups, --timed, or --file with a source and
 * a new directory to compare the complete published files with compression disabled and enabled.
 * @return Zero after checking the complete contents of every sample.
 */
int main(int argc, char** argv) {
#ifndef STRATA_NO_COMPRESSION
    if (argc == 3 && std::string_view(argv[1]) == "--codecs") {
        CompareCodecs(argv[2]);
        return 0;
    }
#endif

    const bool keep     = argc == 3 && std::string_view(argv[1]) == "--host";
    const bool timed    = argc == 2 && std::string_view(argv[1]) == "--timed";
    const bool external = argc == 4 && std::string_view(argv[1]) == "--file";
    const bool groups   = argc == 2 && std::string_view(argv[1]) == "--read-groups";
    STRATA_CHECK(keep || timed || external || groups || argc == 1);
    const auto root = keep || external
                          ? std::filesystem::path(argv[argc - 1])
                          : std::filesystem::temp_directory_path() /
                                ("strata-compression-" + std::to_string(std::random_device{}()));
    STRATA_CHECK(std::filesystem::create_directory(root));
    if (groups) {
        std::puts(
            "pattern,trial,step,grouped,bytes,read_s,transfers,stored_bytes,groups,compressed_"
            "groups,verified");
        for (auto pattern : {"log", "mixed", "random"}) {
            CompareReads(root / "volume", pattern);
        }
        STRATA_CHECK(std::filesystem::remove(root));
        return 0;
    }
    std::puts(
        "backend,pattern,level,input_bytes,unique_bytes,payload_bytes,host_length,allocated_bytes,"
        "index_bytes,redo_bytes,write_s,flush_s,read_s,verified");
    if (external) {
        STRATA_CHECK(std::filesystem::is_regular_file(argv[2]));
        Measure(root / "off.strata", "off", 0, true, argv[2]);
#ifndef STRATA_NO_COMPRESSION
        Measure(root / "on.strata", "on", Options{}.compression_, true, argv[2]);
#endif
        return 0;
    }
    if (keep || timed) {
        for (auto pattern : {
                 "log",
                 "mixed",
                 "random",
#ifndef STRATA_NO_DEDUPLICATION
                 "repeated",
#endif
             }) {
#ifdef STRATA_NO_COMPRESSION
            constexpr int kLevel = 0;
#else
            constexpr int kLevel = Options{}.compression_;
#endif
            Measure(root / (std::string(pattern) + ".strata"), pattern, kLevel, keep);
        }
        if (!keep) {
            STRATA_CHECK(std::filesystem::remove(root));
        }
        return 0;
    }
    for (auto pattern : {"log", "mixed", "random"}) {
        Measure(root / "volume", pattern, 0);
#ifndef STRATA_NO_COMPRESSION
        Measure(root / "volume", pattern, 1);
        Measure(root / "volume", pattern, 6);
#endif
    }
#ifndef STRATA_NO_DEDUPLICATION
    Measure(root / "volume", "repeated", 0);
    Measure(root / "volume", "copies", 0);
#endif
    STRATA_CHECK(std::filesystem::remove(root));
    return 0;
}
