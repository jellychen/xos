/**
 * @file mapping.cc
 * @brief Compare verified native and mapped reads, then exercise growth and shrink under both.
 */

#include "backend.h"

#include "../../components/strata/fs/container.h"
#include "../../components/strata/fs/volume.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

#include <fcntl.h>

namespace {

using namespace XOS::Strata;
using namespace XOS::Strata::Detail;

/**
 * @brief File length crosses multiple stripes. The last page is deliberately partial.
 */
constexpr int kLength = (8 << 20) + 1337;

/**
 * @brief Terminate on the first incorrect read, failed allocation or storage error.
 * @param ok Required condition.
 * @param line Test location.
 */
void Check(bool ok, int line) {
    if (!ok) {
        std::fprintf(stderr, "mapping check failed at %d, errno %d\n", line, errno);
        std::abort();
    }
}

#define STRATA_EXPECT(expr) Check((expr), __LINE__)

/**
 * @brief Read deterministic byte ranges without the engine's content cache.
 * @param volume Attached volume.
 * @param fd Readable descriptor.
 * @param expected Reference file.
 * @param random Select random 4 KiB or sequential 64 KiB reads.
 * @return Verified throughput in MiB per second.
 */
double Measure(Volume& volume, int fd, const Bytes& expected, bool random) {
    std::array<unsigned char, 65536> data;
    std::mt19937                     generator(939);
    const int                        size       = random ? 4096 : 65536;
    const int                        iterations = random ? 2048 : 512;
    auto                             start      = std::chrono::steady_clock::now();
    for (int i = 0; i < iterations; ++i) {
        const int index  = random ? generator() % (kLength / size) : i % (kLength / size);
        const int offset = index * size;
        STRATA_EXPECT(volume.Pread(fd, data.data(), size, offset) == size);
        STRATA_EXPECT(!std::memcmp(data.data(), expected.data() + offset, size));
    }
    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return iterations * size / (1048576.0 * elapsed);
}

/**
 * @brief Check mapped reads across stripe boundaries, write invalidation and EOF changes.
 * @param file Private scratch file.
 */
void Exercise(const std::filesystem::path& file) {
    auto options                   = TestOptions();
    options.cache_bytes_           = 0;
    options.compression_           = 0;
    options.gc_interval_ms_        = 0;
    options.writeback_interval_ms_ = 0;
    Bytes        expected(kLength);
    std::mt19937 generator(41);
    for (auto& byte : expected) {
        byte = static_cast<unsigned char>(generator());
    }
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        const int fd = volume.Open("/data", O_CREAT | O_RDWR);
        STRATA_EXPECT(fd >= 0 && volume.Write(fd, expected.data(), kLength) == kLength);
        STRATA_EXPECT(volume.Close(fd) == 0 && volume.Shutdown() == 0);
    }
    for (int trial = 1; trial <= 5; ++trial) {
        for (int index = 0; index < 2; ++index) {
            options.mapped_read_bytes_ = ((trial + index) % 2) * (2 << 20);
            Volume volume;
            STRATA_EXPECT(volume.Attach(file, options) == 0);
            const int fd = volume.Open("/data", O_RDWR);
            STRATA_EXPECT(fd >= 0);
            const double sequential = Measure(volume, fd, expected, false);
            const double random     = Measure(volume, fd, expected, true);
            std::printf(
                "mapping %d %lld %.3f %.3f\n",
                trial,
                static_cast<long long>(options.mapped_read_bytes_),
                sequential,
                random);
            STRATA_EXPECT(volume.Close(fd) == 0 && volume.Shutdown() == 0);
        }
    }
    options.mapped_read_bytes_ = 2 << 20;
    {
        /*
         * Verify that a real view was created on supported test hosts, and
         * that undersized windows can fall back without exposing short data.
         */
        auto     name = file.string();
        Database db;
        int      fresh = 0;
        STRATA_EXPECT(db.Open(name.c_str(), RegisterContainer(), options, fresh) && !fresh);
        auto& container          = Backing(db);
        container.window_.limit_ = options.mapped_read_bytes_;
        std::array<unsigned char, 4096> bytes;
        STRATA_EXPECT(container.Transfer(false, false, bytes.data(), bytes.size(), 0) == SQLITE_OK);
        STRATA_EXPECT(!std::memcmp(bytes.data(), expected.data(), bytes.size()));
#if defined(__APPLE__) || defined(__linux__) || defined(_WIN32)
        STRATA_EXPECT(
            container.window_.address_ && container.window_.length_ <= options.mapped_read_bytes_);
#endif
        STRATA_EXPECT(container.window_.Release());
        container.window_.limit_ = 1;
        STRATA_EXPECT(container.Transfer(false, false, bytes.data(), bytes.size(), 0) == SQLITE_OK);
        STRATA_EXPECT(
            !container.window_.address_ &&
            !std::memcmp(bytes.data(), expected.data(), bytes.size()));
        STRATA_EXPECT(db.End(false) == SQLITE_OK);
    }
    {
        Volume volume;
        STRATA_EXPECT(volume.Attach(file, options) == 0);
        const int     fd   = volume.Open("/data", O_RDWR);
        unsigned char byte = 0;
        STRATA_EXPECT(volume.Pread(fd, &byte, 1, kLength - 1) == 1 && byte == expected.back());
        STRATA_EXPECT(volume.Ftruncate(fd, 512) == 0 && volume.Flush() == 0);
        STRATA_EXPECT(volume.Reclaim() == 0);
        STRATA_EXPECT(volume.Pread(fd, &byte, 1, 512) == 0);
        STRATA_EXPECT(volume.Pwrite(fd, "X", 1, kLength + 64) == 1 && volume.Fsync(fd) == 0);
        STRATA_EXPECT(volume.Pread(fd, &byte, 1, kLength + 64) == 1 && byte == 'X');
        STRATA_EXPECT(volume.Pread(fd, &byte, 1, kLength - 1) == 1 && byte == 0);
        STRATA_EXPECT(volume.Close(fd) == 0 && volume.Shutdown() == 0);
    }
    Volume check;
    Bytes  actual;
    expected.resize(512);
    expected.resize(kLength + 65, 0);
    expected.back() = 'X';
    STRATA_EXPECT(check.Attach(file, options) == 0);
    STRATA_EXPECT(check.ReadFile("/data", actual) == 0 && actual == expected);
}

}

/**
 * @brief Run the mapped and ordinary paths in alternating order on one private volume.
 * @return Zero when both the contents and the lifecycle checks pass.
 */
int main() {
    auto root = std::filesystem::temp_directory_path() /
                ("strata-mapping-" + std::to_string(std::random_device{}()));
    STRATA_EXPECT(std::filesystem::create_directory(root));
    Exercise(root / "volume");
    STRATA_EXPECT(std::filesystem::remove_all(root) > 0);
    return 0;
}
