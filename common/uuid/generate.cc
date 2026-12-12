/**
 * @file generate.cc
 * @brief Generates time-based and custom UUID layouts.
 */

#include "uuid.h"
#include "bytes.h"
#include "../numerics/secure-random.h"
#include "../synchronization/runtime-mutex.h"

#include <algorithm>
#include <chrono>
#include <mutex>

namespace XOS::Common {
namespace {

using Generated               = Result<UUID, std::error_code>;
using Word                    = Result<std::uint64_t, std::error_code>;
constexpr auto kTimestampMask = (std::uint64_t{1} << 48) - 1;

/**
 * @brief Acquire one full word from the native entropy source.
 * @return Word or entropy error.
 */
Word EntropyWord() noexcept {
    std::uint64_t value = 0;
    const auto    error = FillRandomBytes(std::as_writable_bytes(std::span(&value, 1)));
    return error ? Word::Failure(error) : Word::Success(value);
}

/**
 * @brief Produce monotonically increasing 60-bit Gregorian timestamps.
 * @return UUID era ticks, or a clock range error.
 */
Word GregorianTime() {
    using Tick = std::chrono::duration<std::int64_t, std::ratio<1, 10000000>>;
    constexpr std::int64_t kUnixToGregorian = 122192928000000000LL;
    constexpr auto         kMaximum         = (std::int64_t{1} << 60) - 1;
    const auto             epoch =
        std::chrono::duration_cast<Tick>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    if (epoch < -kUnixToGregorian || epoch > kMaximum - kUnixToGregorian) {
        return Word::Failure(std::make_error_code(std::errc::value_too_large));
    }
    static Detail::RuntimeMutex mutex;
    static std::int64_t         previous = -1;
    const std::lock_guard       lock(mutex);
    if (previous == kMaximum) {
        return Word::Failure(std::make_error_code(std::errc::value_too_large));
    }
    previous = std::max(previous + 1, epoch + kUnixToGregorian);
    return Word::Success(static_cast<std::uint64_t>(previous));
}

/**
 * @brief Encode the current Gregorian timestamp and requested node and clock sequence.
 * @param version Time layout version, either 1 or 6.
 * @param node Optional caller node.
 * @param clockSequence Optional caller clock sequence.
 * @return Time UUID or a clock or entropy error.
 */
Generated GregorianUuid(
    unsigned                     version,
    std::optional<std::uint64_t> node,
    std::optional<unsigned>      clockSequence) {
    if (!node) {
        const auto found = GetUuidNode();
        if (!found) {
            return Generated::Failure(found.GetError());
        }
        node = found.GetValue();
    }
    if (!clockSequence) {
        const auto seed = EntropyWord();
        if (!seed) {
            return Generated::Failure(seed.GetError());
        }
        clockSequence = static_cast<unsigned>(seed.GetValue() & 0x3fffU);
    }
    const auto time = GregorianTime();
    if (!time) {
        return Generated::Failure(time.GetError());
    }
    UUID::Bytes bytes{};
    auto        output = std::span(bytes);
    const auto  ticks  = time.GetValue();
    if (version == 1) {
        Detail::WriteUuidField(output.first<4>(), ticks);
        Detail::WriteUuidField(output.subspan<4, 2>(), ticks >> 32);
        Detail::WriteUuidField(output.subspan<6, 2>(), ticks >> 48);
    } else {
        Detail::WriteUuidField(output.first<6>(), ticks >> 12);
        Detail::WriteUuidField(output.subspan<6, 2>(), ticks & 0x0fffU);
    }
    Detail::WriteUuidField(output.subspan<8, 2>(), *clockSequence & 0x3fffU);
    Detail::WriteUuidField(output.last<6>(), *node);
    return Generated::Success(UUID(bytes).WithVersion(version).GetValue());
}

}  // namespace

/**
 * @brief Lay out a version 1 time-based UUID.
 * @param node Optional network or local node value.
 * @param clockSequence Optional sequence.
 * @return Version 1 UUID or an error.
 */
Generated Uuid1(std::optional<std::uint64_t> node, std::optional<unsigned> clockSequence) {
    return GregorianUuid(1, node, clockSequence);
}

/**
 * @brief Lay out a version 6 sortable Gregorian UUID.
 * @param node Optional network or local node value.
 * @param clockSequence Optional sequence.
 * @return Version 6 UUID or an error.
 */
Generated Uuid6(std::optional<std::uint64_t> node, std::optional<unsigned> clockSequence) {
    return GregorianUuid(6, node, clockSequence);
}

/**
 * @brief Allocate a monotonic time-plus-counter prefix and append independent entropy.
 * @return Version 7 UUID or a clock or entropy error.
 */
Generated Uuid7() {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
    if (now < 0 || static_cast<std::uint64_t>(now) > kTimestampMask) {
        return Generated::Failure(std::make_error_code(std::errc::value_too_large));
    }
    std::array<std::uint64_t, 2> entropy;
    if (const auto error = FillRandomBytes(std::as_writable_bytes(std::span(entropy)))) {
        return Generated::Failure(error);
    }
    // Leave the high counter bit clear when seeding a fresh millisecond.
    const auto           initial       = entropy[0] & ((std::uint64_t{1} << 41) - 1);
    constexpr auto       kCounterLimit = (std::uint64_t{1} << 42) - 1;
    static Detail::RuntimeMutex mutex;
    static std::uint64_t        time = 0, counter = 0;
    const auto           clock = static_cast<std::uint64_t>(now);
    std::uint64_t        usedTime, usedCounter;
    {
        const std::lock_guard lock(mutex);
        if (clock > time) {
            time    = clock;
            counter = initial;
        } else if (counter < kCounterLimit) {
            ++counter;
        } else if (time < kTimestampMask) {
            ++time;
            counter = initial;
        } else {
            return Generated::Failure(std::make_error_code(std::errc::value_too_large));
        }
        usedTime    = time;
        usedCounter = counter;
    }
    UUID::Bytes bytes{};
    auto        output = std::span(bytes);
    Detail::WriteUuidField(output.first<6>(), usedTime);
    Detail::WriteUuidField(output.subspan<6, 2>(), usedCounter >> 30);
    Detail::WriteUuidField(
        output.last<8>(),
        ((usedCounter & 0x3fffffffU) << 32) | static_cast<std::uint32_t>(entropy[1]));
    return Generated::Success(UUID(bytes).WithVersion(7).GetValue());
}

/**
 * @brief Lay out three custom fields with entropy filling omitted values.
 * @param first Optional 48-bit field.
 * @param second Optional 12-bit field.
 * @param third Optional 62-bit field.
 * @return Version 8 UUID or an entropy error.
 */
Generated Uuid8(
    std::optional<std::uint64_t> first,
    std::optional<std::uint64_t> second,
    std::optional<std::uint64_t> third) noexcept {
    UUID::Bytes bytes{};
    if (!first || !second || !third) {
        if (const auto error = FillRandomBytes(std::as_writable_bytes(std::span(bytes)))) {
            return Generated::Failure(error);
        }
    }
    auto output = std::span(bytes);
    if (first) {
        Detail::WriteUuidField(output.first<6>(), *first);
    }
    if (second) {
        Detail::WriteUuidField(output.subspan<6, 2>(), *second & 0xfffU);
    }
    if (third) {
        Detail::WriteUuidField(output.last<8>(), *third & ((std::uint64_t{1} << 62) - 1));
    }
    return Generated::Success(UUID(bytes).WithVersion(8).GetValue());
}

}  // namespace XOS::Common
