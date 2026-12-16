/**
 * @file alignment.cc
 * @brief Vary only base alignment and reuse distance for the actual storage kernels.
 */

#include "../../components/strata/fs/byte-scan.h"
#include "../../components/strata/fs/metadata/format.h"
#include "../../components/strata/fs/page-hash.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

namespace {

using namespace XOS::Strata::Detail;

constexpr unsigned kLine = 128;
constexpr unsigned kTransfer = 64U << 20;

/**
 * @brief Select a common 128-byte boundary within the allocation.
 * @param buffer Owned data with two extra lines of accessible slack.
 * @return Aligned view, without changing allocation or ownership.
 */
unsigned char* Base(Bytes& buffer) {
    const auto address = reinterpret_cast<std::uintptr_t>(buffer.data());
    return buffer.data() + ((kLine - address % kLine) % kLine);
}

/**
 * @brief Walk a fixed number of source bytes, wrapping at the end of the working set.
 * @tparam Function Callable consuming a page and its corresponding input offset.
 * @param name Operation label.
 * @param pass Trial number.
 * @param offset Byte offset from a known 128-byte boundary.
 * @param input Working set with identical bytes at each alignment.
 * @param width Contiguous transfer width.
 * @param function Operation returning an observable value.
 */
template <class Function>
void Measure(const char* name, unsigned pass, unsigned offset, ByteView input,
             unsigned width, Function function) {
    std::uint64_t result = 0;
    unsigned pos = 0;
    const auto start = std::chrono::steady_clock::now();
    for (unsigned total = 0; total < kTransfer; total += width) {
        result += function(input.subspan(pos, width), pos);
        pos = (pos + width) & (input.size() - 1);
    }
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    std::printf("%s,%u,%u,%zu,%u,%.3f,%llu\n", name, pass, offset, input.size(), width,
                elapsed.count() * 1e9 * width / kTransfer, static_cast<unsigned long long>(result));
}

/**
 * @brief Exercise all offsets at a constant page width and footprint.
 * @param size Power-of-two working set size per input in bytes.
 */
void Sweep(unsigned size) {
    Bytes source(size + kLine * 2), reference(size + kLine * 2);
    auto* const fixed = Base(reference);
    std::mt19937 random(36953);
    for (unsigned i = 0; i < size; ++i) {
        fixed[i] = static_cast<unsigned char>(random());
    }
    const auto width = std::min(65536U, size);
    std::array offsets{0U, 1U, 8U, 16U, 32U, 64U, 127U};
    std::array<std::uint64_t, 96> anchors{};
    for (unsigned pass = 1; pass <= 5; ++pass) {
        for (auto offset : offsets) {
            auto* const bytes = Base(source) + offset;
            std::memcpy(bytes, fixed, size);
            const ByteView data(bytes, size);
            Measure("crc32c", pass, offset, data, width, [](ByteView input, unsigned) {
                return Metadata::Checksum(0, input.data(), static_cast<unsigned>(input.size()));
            });
            Measure("prefix", pass, offset, data, width, [&](ByteView input, unsigned pos) {
                return CommonPrefix(input.data(), fixed + pos, input.size());
            });
            Measure("anchors", pass, offset, data, width, [&](ByteView input, unsigned) {
                return ContentAnchors(input, anchors);
            });
#ifndef STRATA_NO_COMPRESSION
            Measure("sample", pass, offset, data, width, [](ByteView input, unsigned) {
                return TryCompression(input);
            });
#endif
            Measure("fingerprint", pass, offset, data, width, [](ByteView input, unsigned) {
                return static_cast<std::uint64_t>(Fingerprints<1>(input, input.size())[0]);
            });
            if (size >= kPageGroup * width) {
                Measure("group", pass, offset, data, kPageGroup * width, [&](ByteView input, unsigned) {
                    const auto hashes = Fingerprints<kPageGroup>(input, width);
                    std::uint64_t sum = 0;
                    for (auto value : hashes) {
                        sum += static_cast<std::uint64_t>(value);
                    }
                    return sum;
                });
            }
        }
        std::rotate(offsets.begin(), offsets.begin() + 3, offsets.end());
    }
}

}

/**
 * @brief Cover cache-resident and streaming working sets with the same byte sequence.
 * @return Zero after every measured range was consumed.
 */
int main() {
    std::puts("operation,trial,offset,working_set,width,ns_per_call,result");
    for (auto size : {16U << 10, 256U << 10, 4U << 20, 64U << 20}) {
        Sweep(size);
    }
}
