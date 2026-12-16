/**
 * @file hardware-code.h
 * @brief Product-scoped public activation requests for a device and OS installation.
 */

#ifndef XOS_HARDWARE_CODE_HARDWARE_CODE_H
#define XOS_HARDWARE_CODE_HARDWARE_CODE_H

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace XOS::HardwareCode {

/**
 * @brief Gets the default XOS activation request once per process.
 * @return Immutable process-lifetime ASCII text, empty on failure. D1 denotes a device
 * and system request, I1 denotes a weaker installation request. Sign the entire string.
 * @details Thread-safe. Call after platform storage is ready. Failures are not cached.
 */
[[nodiscard]] std::string_view Get() noexcept;

/**
 * @brief Stable opaque device or installation identifier in canonical byte order.
 */
using Identifier = std::array<std::uint8_t, 16>;

/**
 * @brief Public SHA-256 request. Retain the result and share it read-only across threads.
 */
using Code = std::array<std::uint8_t, 32>;

/**
 * @brief Synchronous host SHA-256 adapter. Return false on failure and retain no references.
 */
using Hash = bool(std::span<const std::uint8_t>, Code&) noexcept;

/**
 * @brief Computes SHA-256 using the configured native or portable backend.
 * @param input Bytes borrowed synchronously.
 * @param output Caller-owned digest, valid only on success.
 * @return False on any backend failure.
 */
[[nodiscard]] bool ComputeSha256(std::span<const std::uint8_t> input, Code& output) noexcept;

/**
 * @brief Derives a request once at startup, using stack storage for the input.
 * @param product Permanent product identifier, 1 to 128 bytes.
 * @param device Stable machine identifier from the trusted host.
 * @param installation Persistent system or app installation identifier.
 * @param hash Thread-safe SHA-256 implementation borrowed for this call.
 * @return Owned request or no value for missing, placeholder or failed inputs.
 */
[[nodiscard]] std::optional<Code> Derive(
    std::string_view  product,
    const Identifier& device,
    const Identifier& installation,
    Hash&             hash = ComputeSha256) noexcept;

/**
 * @brief Probes the local system once per call. Cache a successful result in the application.
 * @param product Permanent product identifier, 1 to 128 bytes.
 * @param hash Thread-safe SHA-256 implementation borrowed for this call.
 * @return Owned request or no value if either source or the digest is unavailable.
 */
[[nodiscard]] std::optional<Code> Read(
    std::string_view product,
    Hash&            hash = ComputeSha256) noexcept;

/**
 * @brief Owned H2 wire bytes containing the domain, product, machine and device key digests.
 */
using Request = std::array<std::uint8_t, 100>;

/**
 * @brief Enrolls a hardware signing key for a product and proves local possession.
 * @param product Stable product and entitlement namespace of 1 to 128 bytes.
 * @return Owned signing request or no value. Never falls back to software enrollment.
 * @details May persist a new key. Call on a worker during explicit activation.
 */
[[nodiscard]] std::optional<Request> Enroll(std::string_view product) noexcept;

/**
 * @brief Checks request framing and product scope before issuance.
 * @param product Expected product from a trusted order record.
 * @param request Untrusted enrollment bytes.
 * @return True for a well-formed request in this scope. This does not attest hardware.
 */
[[nodiscard]] bool IsRequestFor(std::string_view product, const Request& request) noexcept;

}
#endif
