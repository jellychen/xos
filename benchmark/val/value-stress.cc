/**
 * @file value-stress.cc
 * @brief Exercises Val against independent models with reproducible operation sequences.
 */

#include "value-stress.h"

#include "components/val/value.h"

#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace XOS::Val::Test {
namespace {

/** @brief Distinct keys available for insertion and replacement in each object. */
constexpr std::size_t kKeyCount = 128;
/** @brief Deterministic nonzero seeds for each independent sequence. */
constexpr std::array<std::uint64_t, 4> kSeeds{1, 0x12345678, 0xb8f51e2e68929605, 0xa7469bd1};

/**
 * @brief Report the exact failing input and operation sequence.
 * @param condition Expected property.
 * @param message Description of the property.
 * @param seed Initial state for the sequence.
 * @param step Position of the failing operation.
 */
void Check(bool condition, const char* message, std::uint64_t seed, std::size_t step) {
    if (!condition) {
        std::fprintf(
            stderr,
            "%s (seed=%llu, step=%zu)\n",
            message,
            static_cast<unsigned long long>(seed),
            step);
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Generate the next deterministic value using unsigned arithmetic.
 * @param state Nonzero state of the operation sequence.
 * @return Next pseudorandom value.
 */
std::uint64_t Next(std::uint64_t& state) noexcept {
    state ^= state >> 12;
    state ^= state << 25;
    state ^= state >> 27;
    return state * UINT64_C(2685821657736338717);
}

/**
 * @brief Derive a raw data byte independently of Val storage.
 * @param id Input value descriptor.
 * @param offset Offset in the generated binary data.
 * @return Expected byte.
 */
std::uint8_t RawByte(std::uint64_t id, std::size_t offset) noexcept {
    return static_cast<std::uint8_t>((id >> ((offset % 8) * 8)) ^ offset);
}

/**
 * @brief Create mixed scalars and binary buffers, with representation determined by the input.
 * @param id Descriptor that also serves as the expected value in the model.
 * @return Owned Val value.
 */
Value MakeValue(std::uint64_t id) {
    switch (id % 6) {
    case 0:  return nullptr;
    case 1:  return id;
    case 2:  return -static_cast<std::int64_t>(id >> 1);
    case 3:  return std::to_string(id);
    default: {
        // Sweep the inline boundary and exercise both packed and adopted byte payloads.
        std::vector<std::uint8_t> bytes((id >> 16) % 96);
        for (std::size_t offset = 0; offset < bytes.size(); ++offset) {
            bytes[offset] = RawByte(id, offset);
        }
        return id % 6 == 4 ? Value::Buffer(bytes) : Value::TakeBuffer(std::move(bytes));
    }
    }
}

/**
 * @brief Inspect the stored type and data against the independent descriptor.
 * @param value Borrowed handle under test, or nullptr when missing.
 * @param id Expected descriptor.
 * @return True when type and contents match.
 */
bool Matches(const Value* value, std::uint64_t id) {
    if (!value) {
        return false;
    }
    switch (id % 6) {
    case 0: return value->IsNull();
    case 1: return value->GetType() == Type::UINT64 && value->As<std::uint64_t>() == id;
    case 2:
        return value->GetType() == Type::INT64 &&
               value->As<std::int64_t>() == -static_cast<std::int64_t>(id >> 1);
    case 3:  return value->GetString() == std::to_string(id);
    default: {
        const auto bytes = value->GetBuffer();
        if (!bytes || bytes->size() != (id >> 16) % 96) {
            return false;
        }
        for (std::size_t offset = 0; offset < bytes->size(); ++offset) {
            if ((*bytes)[offset] != RawByte(id, offset)) {
                return false;
            }
        }
        return true;
    }
    }
}

/**
 * @brief Check both lookup and iteration against an insertion-ordered object model.
 * @param object Object under test.
 * @param keys Stable input keys indexed by the model.
 * @param order Indices in first insertion order.
 * @param expected Value descriptors indexed by input key.
 * @param seed Initial state for this sequence.
 * @param step Position of the check.
 */
void CheckObject(
    const Value&                                object,
    const std::array<std::string, kKeyCount>&   keys,
    const std::vector<std::size_t>&             order,
    const std::array<std::uint64_t, kKeyCount>& expected,
    std::uint64_t                               seed,
    std::size_t                                 step) {
    const auto members = object.GetMembers();
    Check(
        members.size() == order.size() && !object.Find("never inserted"),
        "Object size or missing lookup",
        seed,
        step);
    for (std::size_t index = 0; index < order.size(); ++index) {
        const auto key = order[index];
        Check(
            members[index].key_ == keys[key] && object.Find(keys[key]) == &members[index].value_ &&
                Matches(&members[index].value_, expected[key]),
            "Object order, key lookup or value mismatch",
            seed,
            step);
    }
}

/**
 * @brief Mutate objects across index growth and verify snapshots and bulk duplicate handling.
 * @param seed Initial state for the sequence.
 */
void StressObjects(std::uint64_t seed) {
    std::array<std::string, kKeyCount> keys;
    // Exercise empty, embedded-zero, high-byte, short and long keys in the same index.
    for (std::size_t index = 1; index < keys.size(); ++index) {
        keys[index] = std::string(index % 63, static_cast<char>(index & 1 ? 0 : 0xfe)) +
                      std::to_string(index);
    }
    std::array<std::uint64_t, kKeyCount> expected{};
    std::array<bool, kKeyCount>          seen{};
    std::vector<std::size_t>             order;
    std::vector<Member>                  history;
    auto                                 state  = seed;
    auto                                 object = Value::Object({});
    for (std::size_t step = 0; step < 4096; ++step) {
        const auto key   = Next(state) % kKeyCount;
        const auto id    = Next(state);
        auto       value = MakeValue(id);
        if (step % 17 == 0) {
            const auto snapshot = object;
            Check(object.Set(keys[key], value), "Object snapshot write rejected", seed, step);
            CheckObject(snapshot, keys, order, expected, seed, step);
        } else {
            Check(object.Set(keys[key], value), "Object write rejected", seed, step);
        }
        if (!seen[key]) {
            seen[key] = true;
            order.push_back(key);
        }
        expected[key] = id;
        history.push_back({keys[key], std::move(value)});
        if (step % 127 == 0) {
            const auto clone = object.Clone();
            CheckObject(clone, keys, order, expected, seed, step);
        }
    }
    CheckObject(object, keys, order, expected, seed, 4096);
    const auto packed = Value::Object(history);
    const auto moved  = Value::TakeObject(std::move(history));
    Check(history.empty(), "Object handoff kept input members", seed, 4096);
    CheckObject(packed, keys, order, expected, seed, 4096);
    CheckObject(moved, keys, order, expected, seed, 4096);
}

/**
 * @brief Verify an array by both positional and decimal-key indexing.
 * @param array Array under test.
 * @param expected Value descriptors in index order.
 * @param seed Initial state for the sequence.
 * @param step Position of the check.
 */
void CheckArray(
    const Value&                      array,
    const std::vector<std::uint64_t>& expected,
    std::uint64_t                     seed,
    std::size_t                       step) {
    const auto items = array.GetArray();
    Check(
        items.size() == expected.size() && !array.At(items.size()),
        "Array size or bounds",
        seed,
        step);
    for (std::size_t index = 0; index < items.size(); ++index) {
        Check(
            array.At(index) == &items[index] &&
                array.Find(std::to_string(index)) == &items[index] &&
                Matches(&items[index], expected[index]),
            "Array lookup or value mismatch",
            seed,
            step);
    }
}

/**
 * @brief Alternate adopted and packed arrays, exercising writes with and without snapshots.
 * @param seed Initial state for the sequence.
 */
void StressArrays(std::uint64_t seed) {
    auto                       state = seed;
    auto                       array = Value::Array({});
    std::vector<std::uint64_t> expected;
    for (std::size_t step = 0; step < 4096; ++step) {
        if (step % 251 == 0) {
            const auto         count = step % 2 == 0 ? 0u : 32u;
            std::vector<Value> items;
            items.reserve(count);
            expected.clear();
            for (std::size_t index = 0; index < count; ++index) {
                expected.push_back(Next(state));
                items.push_back(MakeValue(expected.back()));
            }
            array = Value::TakeArray(std::move(items));
        }
        const auto position = Next(state) % (expected.size() + 1);
        const auto id       = Next(state);
        const auto edit     = [&] {
            return position == expected.size() ? array.Append(MakeValue(id))
                                                   : array.Set(position, MakeValue(id));
        };
        if (step % 19 == 0) {
            const auto snapshot = array;
            Check(edit(), "Array snapshot write rejected", seed, step);
            CheckArray(snapshot, expected, seed, step);
        } else {
            Check(edit(), "Array write rejected", seed, step);
        }
        if (position == expected.size()) {
            expected.push_back(id);
        } else {
            expected[position] = id;
        }
        if (step % 97 == 0) {
            const auto clone = array.Clone();
            CheckArray(clone, expected, seed, step);
        }
    }
    CheckArray(array, expected, seed, 4096);
}

/**
 * @brief Check format-and-parse round trips over finite binary floating-point representations.
 * @tparam Float IEEE binary64 on supported targets.
 * @param seed Initial state for the numeric sequence.
 */
template <class Float>
void StressNumbers(std::uint64_t seed) {
    if constexpr (
        sizeof(Float) == sizeof(std::uint64_t) && std::numeric_limits<Float>::is_iec559 &&
        std::numeric_limits<Float>::digits == 53) {
        auto state = seed;
        for (std::size_t step = 0; step < 8192; ++step) {
            const auto bits   = Next(state);
            const auto number = std::bit_cast<Float>(bits);
            if (!std::isfinite(number)) {
                continue;
            }
            const auto text = Value(number).As<std::string>();
            Check(text.has_value(), "Finite floating point value did not format", seed, step);
            const auto parsed = Value(std::string_view(*text)).As<double>();
            Check(
                parsed && std::bit_cast<std::uint64_t>(static_cast<Float>(*parsed)) == bits,
                "Floating point round trip changed bits",
                seed,
                step);
        }
    }
}

}  // namespace

/**
 * @brief Run all deterministic container and numeric stress sequences.
 */
void RunValueStress() {
    for (const auto seed : kSeeds) {
        StressObjects(seed);
        StressArrays(seed);
        StressNumbers<double>(seed);
    }
}

}  // namespace XOS::Val::Test
