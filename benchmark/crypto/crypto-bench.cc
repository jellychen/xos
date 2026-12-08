/**
 * @file crypto-bench.cc
 * @brief Measures digest reuse and array allocations in cipher updates.
 */

#include <crypto/crypto.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>

namespace {

using namespace XOS::Crypto;

#if XOS_CRYPTO_HAS_HASH || XOS_CRYPTO_HAS_CIPHER
/**
 * @brief Reports the median nanoseconds per call after warming provider caches.
 * @tparam Operation Nullary digest operation returning an observed result byte.
 * @param name Name of the measured call path.
 * @param iterations Operations per sample.
 * @param run Operation to measure.
 */
template <class Operation>
void Measure(std::string_view name, std::size_t iterations, Operation run) {
    constexpr std::size_t kWarmups = 1000;
    std::uint64_t         checksum = 0;
    for (std::size_t index = 0; index < kWarmups; ++index) {
        checksum += run();
    }

    std::array<double, 7> elapsed{};
    for (auto& sample : elapsed) {
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t index = 0; index < iterations; ++index) {
            checksum += run();
        }
        const auto duration = std::chrono::steady_clock::now() - start;
        sample              = std::chrono::duration<double, std::nano>(duration).count() /
                 static_cast<double>(iterations);
    }
    std::sort(elapsed.begin(), elapsed.end());
    std::cout << "  " << name << ' ' << std::fixed << std::setprecision(1)
              << elapsed[elapsed.size() / 2] << " ns/op (" << checksum << ")\n";
}

#endif

#if XOS_CRYPTO_HAS_HASH
/**
 * @brief Compares fresh digests and reused EVP contexts at the same input size.
 * @param algorithm OpenSSL digest name.
 * @param size Input bytes per message.
 */
void Compare(std::string_view algorithm, std::size_t size) {
    std::cout << algorithm << ' ' << size << " B\n";
    const Bytes       data(size, 0x61);
    Hash              digest(algorithm);
    Bytes             output(digest.DigestSize());
    const std::size_t iterations =
        std::clamp((32u << 20) / size, std::size_t{4096}, std::size_t{200000});
    Measure("HashDataInto", iterations, [&] {
        HashDataInto(algorithm, data, output);
        return output.front();
    });
    Measure("ResetAndDigestInto", iterations, [&] {
        digest.ResetAndDigestInto(data, output);
        return output.front();
    });
}
#endif

#if XOS_CRYPTO_HAS_CIPHER
/**
 * @brief Measures streaming AES-CTR encryption with and without a reusable output buffer.
 * @param size Input bytes per fragment.
 */
void CompareCipher(std::size_t size) {
    std::cout << "aes-128-ctr " << size << " B\n";
    const Bytes key(16), iv(16), data(size, 0x61);
    Cipheriv    allocating("aes-128-ctr", key, iv);
    Cipheriv    reusable("aes-128-ctr", key, iv);
    Bytes       output(reusable.UpdateBufferSize(data.size()));
    const auto  iterations = std::clamp((32u << 20) / size, std::size_t{4096}, std::size_t{200000});
    Measure("Update", iterations, [&] { return allocating.Update(data).front(); });
    Measure("UpdateInto", iterations, [&] {
        const auto written = reusable.UpdateInto(data, output);
        return written == size ? output.front() : 0;
    });
    static_cast<void>(allocating.Final());
    static_cast<void>(reusable.Final());
}
#endif

}  // namespace

/**
 * @brief Runs the digest benchmark for short and block-sized messages.
 * @return Zero on success.
 */
int main() {
#if XOS_CRYPTO_HAS_HASH
    for (auto algorithm : {"sha256", "sha512"}) {
        Compare(algorithm, 64);
        Compare(algorithm, 4096);
    }
#endif
#if XOS_CRYPTO_HAS_CIPHER
    CompareCipher(64);
    CompareCipher(4096);
#endif
    return 0;
}
