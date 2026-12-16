/**
 * @file hardware-code.cc
 * @brief Encodes a bounded, versioned request with two fixed-width identity fields.
 */

#include "hardware-code.h"

#include "identity.h"

#include <algorithm>
#include <atomic>

namespace XOS::HardwareCode {
namespace {

/**
 * @brief Rejects unset firmware values and common OEM sample identifiers.
 * @param id Borrowed identifier in canonical byte order.
 * @return True for a non-placeholder identifier.
 */
[[nodiscard]] bool IsUsable(const Identifier& id) noexcept {
    /*
     * Some firmware ships the same demonstration UUID across an entire model.
     */
    constexpr Identifier kSample{
        0x03,
        0x00,
        0x02,
        0x00,
        0x04,
        0x00,
        0x05,
        0x00,
        0x00,
        0x06,
        0x00,
        0x07,
        0x00,
        0x08,
        0x00,
        0x09};
    constexpr Identifier kDefault{
        0x00,
        0x01,
        0x02,
        0x03,
        0x04,
        0x05,
        0x06,
        0x07,
        0x08,
        0x09,
        0x0a,
        0x0b,
        0x0c,
        0x0d,
        0x0e,
        0x0f};
    return id != kSample && id != kDefault &&
           std::ranges::find_if_not(id, [&](auto byte) { return byte == id.front(); }) != id.end();
}
}

/**
 * @brief Builds a domain-separated message on the stack.
 * @param product Permanent product namespace.
 * @param device Machine identity.
 * @param installation Independent installation identity.
 * @param hash Synchronous SHA-256 provider.
 * @return Owned digest or no value on validation or hashing failure.
 */
std::optional<Code> Derive(
    std::string_view  product,
    const Identifier& device,
    const Identifier& installation,
    Hash&             hash) noexcept {
    /*
     * A fixed suffix makes the variable product field unambiguous.
     */
    constexpr std::string_view kDomain = "XOS/hardware-code/v1/";
    constexpr std::size_t      kLimit  = 128;
    if (product.empty() || product.size() > kLimit || device == installation || !IsUsable(device) ||
        !IsUsable(installation)) {
        return {};
    }

    /*
     * Only the initialized prefix up to end is visible to the provider.
     */
    std::array<std::uint8_t, kDomain.size() + kLimit + 32> message;
    auto end = std::copy(kDomain.begin(), kDomain.end(), message.begin());
    end      = std::copy(product.begin(), product.end(), end);
    end      = std::copy(device.begin(), device.end(), end);
    end      = std::copy(installation.begin(), installation.end(), end);

    /*
     * Never publish a partial digest on provider failure.
     */
    Code result{};
    if (!hash({message.begin(), end}, result) || result == Code{}) {
        return {};
    }
    return result;
}

/**
 * @brief Separates the installation namespace using an independent fixed field.
 * @param product Permanent application identifier.
 * @param seed Private storage token generated once per installation.
 * @param hash Borrowed synchronous digest adapter.
 * @return Installation request or no value on failure.
 */
std::optional<Code>
Detail::FromInstallation(std::string_view product, const Identifier& seed, Hash& hash) noexcept {
    /*
     * Reserve this field for installation enrollment. The signed text also includes I1.
     */
    constexpr Identifier kInstallation = {
        'X', 'O', 'S', '/', 'i', 'n', 's', 't', 'a', 'l', 'l', '/', 'v', '1', 0, 1};
    return Derive(product, kInstallation, seed, hash);
}

/**
 * @brief Encodes the default request once and publishes immutable storage to readers.
 * @return Process-lifetime text or an empty view when enrollment is unavailable.
 */
std::string_view Get() noexcept {
    /*
     * A function-local static initializes once across threads. Cache only successful
     * enrollment by setting the ready flag after the complete text has been written.
     */
    static std::array<char, 67> text{};
    static std::atomic<bool>    ready{false};
    static std::atomic_flag     busy{};
    if (!ready.load(std::memory_order_acquire)) {
        while (busy.test_and_set(std::memory_order_acquire)) {
            busy.wait(true, std::memory_order_relaxed);
        }
        if (!ready.load(std::memory_order_relaxed)) {
            /*
             * Preserve the binding class in authenticated text across all backends.
             */
            const auto code = Read("XOS", ComputeSha256);
            if (code) {
                constexpr std::string_view kDigits = "0123456789abcdef";
#if defined(XOS_HARDWARE_CODE_INSTALLATION)
                text[0] = 'I';
#else
                text[0] = 'D';
#endif
                text[1] = '1';
                for (std::size_t index = 0; index < code->size(); ++index) {
                    text[2 * index + 2] = kDigits[(*code)[index] >> 4];
                    text[2 * index + 3] = kDigits[(*code)[index] & 15];
                }
                ready.store(true, std::memory_order_release);
            }
        }
        busy.clear(std::memory_order_release);
        busy.notify_all();
        if (!ready.load(std::memory_order_acquire)) {
            return {};
        }
    }
    return {text.data(), text.size() - 1};
}
}
