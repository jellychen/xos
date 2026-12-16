/**
 * @file enrollment.cc
 * @brief Builds hardware-only requests with fixed-width, domain-separated fields.
 */

#include "hardware-code.h"

#include "device-key.h"

#include <algorithm>

namespace XOS::HardwareCode {
namespace {

/**
 * @brief Distinguishes the signed H2 protocol from legacy requests and file signatures.
 */
constexpr std::array<std::uint8_t, 4> kDomain{'X', 'H', '2', 0};

/**
 * @brief Hashes the exact entitlement name without locale or case conversions.
 * @param product Issuer-controlled namespace.
 * @return Product digest or no value for invalid input or provider failure.
 */
[[nodiscard]] std::optional<Code> Scope(std::string_view product) noexcept {
    if (product.empty() || product.size() > 128) {
        return {};
    }

    /*
     * The product digest also names the device key without exposing arbitrary key names.
     */
    Code digest{};
    if (!ComputeSha256(
            {reinterpret_cast<const std::uint8_t*>(product.data()), product.size()}, digest) ||
        digest == Code{}) {
        return {};
    }
    return digest;
}

/**
 * @brief Combines the local identities with a fresh hardware possession check.
 * @param product Stable product namespace.
 * @param expected Authenticated license borrowed for verification, or null to enroll.
 * @return Exact signing bytes or no value on any failure.
 */
[[nodiscard]] std::optional<Request> Build(
    std::string_view product,
    const Request*   expected) noexcept {
    /*
     * Reject invalid products before touching persistent storage.
     */
    const auto scope = Scope(product);
    if (!scope) {
        return {};
    }

    /*
     * Bind the device key to the same application-specific machine request on every launch.
     */
#if defined(XOS_HARDWARE_CODE_LINUX_TPM)
    const auto machine = Detail::ReadLinuxInstallation(product);
#elif defined(XOS_HARDWARE_CODE_NO_PROOF)
    /*
     * Unsupported platforms must not initialize weaker installation storage.
     */
    const std::optional<Code> machine{};
#else
    const auto machine = Read(product);
#endif
    /*
     * Reject a license copied from another installation before any TPM or enclave work.
     */
    if (!machine ||
        (expected && !std::equal(machine->begin(), machine->end(), expected->begin() + 36))) {
        return {};
    }

    /*
     * Never issue a request using a missing or zero hardware fingerprint.
     */
    const auto key = Detail::ProveKey(*scope, expected == nullptr);
    if (!key || *key == Code{}) {
        return {};
    }

    /*
     * No native structs or host-endian integers enter the wire representation.
     */
    Request request{};
    auto    next = std::copy(kDomain.begin(), kDomain.end(), request.begin());
    next         = std::copy(scope->begin(), scope->end(), next);
    next         = std::copy(machine->begin(), machine->end(), next);
    std::copy(key->begin(), key->end(), next);
    return request;
}
}

/**
 * @brief Permits key creation only for an explicit enrollment request.
 * @param product Permanent product namespace.
 * @return Owned signing bytes or no value if strict enrollment is unavailable.
 */
std::optional<Request> Enroll(std::string_view product) noexcept {
    return Build(product, nullptr);
}

/**
 * @brief Rejects cross-product and uninitialized fields before signing or verification.
 * @param product Expected product namespace.
 * @param request Fixed-length enrollment record.
 * @return True only for structurally valid bytes in the expected product domain.
 */
bool IsRequestFor(std::string_view product, const Request& request) noexcept {
    /*
     * Machine and key fields must each contain a nonzero digest.
     */
    constexpr Code kZero{};
    const auto     scope = Scope(product);
    return scope && std::equal(kDomain.begin(), kDomain.end(), request.begin()) &&
           std::equal(scope->begin(), scope->end(), request.begin() + 4) &&
           !std::equal(kZero.begin(), kZero.end(), request.begin() + 36) &&
           !std::equal(kZero.begin(), kZero.end(), request.begin() + 68);
}

namespace Detail {

/**
 * @brief Requires the current hardware to reproduce the authenticated record.
 * @param product Application-controlled entitlement name.
 * @param request Previously authenticated bytes.
 * @return False on missing keys, device changes or failed challenges.
 */
bool MatchesDevice(std::string_view product, const Request& request) noexcept {
    return Build(product, &request) == request;
}
}
}
