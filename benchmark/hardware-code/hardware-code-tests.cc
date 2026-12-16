/**
 * @file hardware-code-tests.cc
 * @brief Exercises platform decoding, request isolation and offline activation.
 */

#include "../../components/hardware-code/identity.h"
#if XOS_TEST_SEAL
#include "../../components/seal/seal.h"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>

namespace {

/**
 * @brief Uses the monotonic clock for elapsed time measurements.
 */
using Clock = std::chrono::steady_clock;

/**
 * @brief Simulates a provider that fails after writing a partial digest.
 * @param input Ignored framed message.
 * @param output Deliberately incomplete digest.
 * @return Always false.
 */
[[nodiscard]] bool Fail(
    std::span<const std::uint8_t> input,
    XOS::HardwareCode::Code&      output) noexcept {
    output.front() = input.front();
    return false;
}

}

/**
 * @brief Runs deterministic fixtures before verifying a fresh issuer key.
 * @return Zero on success or a nonzero failing stage.
 * @throws std::exception On key generation or signature provider failure.
 */
int main() {
    using namespace XOS::HardwareCode;

    /*
     * A type-zero record precedes the system record and its mixed-endian UUID.
     */
    std::array<std::uint8_t, 40> raw{0, 3, 0,  0, 32, 0,  0,  0,  0,  4,  0,  0, 0,
                                     0, 1, 24, 0, 0,  0,  0,  0,  0,  4,  3,  2, 1,
                                     6, 5, 8,  7, 9,  10, 11, 12, 13, 14, 15, 16};
    const auto                   device  = Detail::ParseId("01020304-0506-0708-090a-0b0c0d0e0f10");
    const auto                   install = Detail::ParseId("1112131415161718191a1b1c1d1e1f20");
    if (!device || !install || Detail::ParseFirmware(raw) != device ||
        Detail::ParseId("01020304x0506-0708-090a-0b0c0d0e0f10") ||
        Detail::ParseId("1112131415161718191a1b1c1d1e1f2z") ||
        Derive("pet", *device, *install, Fail)) {
        return 1;
    }

    /*
     * Reject inconsistent lengths and records extending past the supplied table.
     */
    raw[4] = 31;
    if (Detail::ParseFirmware(raw)) {
        return 2;
    }
    raw[4]  = 32;
    raw[15] = 27;
    if (Detail::ParseFirmware(raw)) {
        return 3;
    }

    /*
     * Measure the first system lookup before warming up the digest provider.
     */
    const auto start   = Clock::now();
    const auto cached  = Get();
    const auto elapsed = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
    std::printf(
        "Native request %s, first read %.2f us\n",
        !cached.empty() ? "available" : "unavailable",
        elapsed);
    const auto local = Read("XOS");
    if (local.has_value() != !cached.empty() || local != Read("XOS") || cached != Get()) {
        return 4;
    }

    /*
     * Validate both the signed prefix and the full hexadecimal digest.
     */
    if (local) {
        if (cached.size() != 66 || (!cached.starts_with("D1") && !cached.starts_with("I1"))) {
            return 10;
        }

        /*
         * Compare each nibble with the independently queried request.
         */
        constexpr std::string_view kHex = "0123456789abcdef";
        for (std::size_t index = 0; index < local->size(); ++index) {
            if (cached[2 + 2 * index] != kHex[(*local)[index] >> 4] ||
                cached[3 + 2 * index] != kHex[(*local)[index] & 15]) {
                return 11;
            }
        }

        /*
         * Each successful lookup must reuse the published storage.
         */
        constexpr int kReads = 1000000;
        const auto    hot    = Clock::now();
        for (int index = 0; index < kReads; ++index) {
            if (Get().data() != cached.data()) {
                return 12;
            }
        }
        std::printf(
            "Get %.2f ns/op\n",
            std::chrono::duration<double, std::nano>(Clock::now() - hot).count() / kReads);
    }

    /*
     * Pin the protocol against an independently computed SHA-256 test vector.
     */
    constexpr Code kExpected{0xe2, 0xf1, 0x3f, 0xe8, 0x4b, 0xd9, 0xec, 0x87, 0x2b, 0x6e, 0xc7,
                             0xa3, 0xc8, 0x53, 0xe7, 0xd1, 0xb3, 0xa8, 0xd1, 0xf4, 0x92, 0xda,
                             0xf0, 0xe4, 0x83, 0x6b, 0xb2, 0x06, 0xcc, 0xc3, 0x1c, 0xe1};
    const auto     request = Derive("pet", *device, *install, ComputeSha256);
    auto           changed = *device;
    changed[0] ^= 1;
    const auto other = Derive("pet", changed, *install, ComputeSha256);
    if (request != kExpected || !other || other == request ||
        request == Derive("pet", *device, changed, ComputeSha256) ||
        request == Derive("other", *device, *install, ComputeSha256) ||
        Derive("", *device, *install, ComputeSha256) ||
        Derive("pet", {}, *install, ComputeSha256) ||
        Derive("pet", *device, *device, ComputeSha256)) {
        return 5;
    }

    /*
     * Check every iteration so a failed provider cannot improve throughput.
     */
    constexpr int kRounds = 100000;
    const auto    begin   = Clock::now();
    for (int index = 0; index < kRounds; ++index) {
        if (Derive("pet", *device, *install, ComputeSha256) != request) {
            return 6;
        }
    }
    std::printf(
        "Derive %.2f ns/op\n",
        std::chrono::duration<double, std::nano>(Clock::now() - begin).count() / kRounds);
#if XOS_TEST_SEAL
    /*
     * Only the issuer sees the private key. The client verifies its own local request.
     */
    const auto keys = XOS::Seal::GenerateKeyPair();
    if (!cached.empty()) {
        /*
         * Authenticate the binding class together with the digest.
         */
        const auto activation = XOS::Seal::Sign(XOS::Crypto::AsBytes(cached), keys.private_key_);
        if (!XOS::Seal::Verify(XOS::Crypto::AsBytes(cached), keys.public_key_, activation) ||
            XOS::Seal::Verify(
                XOS::Crypto::AsBytes(cached.substr(2)), keys.public_key_, activation)) {
            return 13;
        }
    }

    /*
     * Use the synthetic fixture to check replay on a different machine.
     */
    auto          signature   = XOS::Seal::Sign(*request, keys.private_key_);
    const auto    verifyStart = Clock::now();
    constexpr int kChecks     = 1000;
    for (int index = 0; index < kChecks; ++index) {
        if (!XOS::Seal::Verify(*request, keys.public_key_, signature)) {
            return 7;
        }
    }
    std::printf(
        "Verify %.2f us/op\n",
        std::chrono::duration<double, std::micro>(Clock::now() - verifyStart).count() / kChecks);
    if (XOS::Seal::Verify(*other, keys.public_key_, signature)) {
        return 8;
    }
    signature.front() ^= 1;
    if (XOS::Seal::Verify(*request, keys.public_key_, signature)) {
        return 9;
    }
#endif
    return 0;
}
