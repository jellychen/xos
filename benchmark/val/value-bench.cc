/**
 * @file value-bench.cc
 * @brief Measures Val against an ordered-map baseline and the project's JSON implementation.
 */

#include "components/val/value.h"
#include "components/val/codec.h"

#include "common/json/nlohmann/json.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

using XOS::Val::Member;
using XOS::Val::Value;
using Clock    = std::chrono::steady_clock;
using Baseline = std::map<std::string_view, Value, std::less<>>;
using Json     = nlohmann::json;

/**
 * @brief Time a batch of lookups with a stable mix of present and absent keys.
 * @tparam Lookup Callable returning a scalar or zero for a missing key.
 * @param label Measurement name.
 * @param queries Precomputed queries shared by both representations.
 * @param lookup Lookup operation.
 * @return Sum of all present values to catch mismatched results.
 */
template <class Lookup>
std::int64_t
MeasureLookup(const char* label, std::span<const std::string_view> queries, Lookup lookup) {
    constexpr std::size_t rounds   = 2048;
    std::int64_t          checksum = 0;
    const auto            start    = Clock::now();
    for (std::size_t round = 0; round < rounds; ++round) {
        for (const auto key : queries) {
            checksum += lookup(key);
        }
    }
    const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
    std::printf("  %-23s %7.2f ns/query\n", label, elapsed / (rounds * queries.size()));
    return checksum;
}

/**
 * @brief Time one complete message operation per iteration.
 * @tparam Build Callable constructing and querying a fresh object.
 * @param label Measurement name.
 * @param rounds Number of iterations.
 * @param build Operation returning a scalar.
 * @return Sum of the retrieved scalar, used to verify both operations.
 */
template <class Build>
std::int64_t MeasureBuild(const char* label, std::size_t rounds, Build build) {
    std::int64_t checksum = 0;
    const auto   start    = Clock::now();
    for (std::size_t round = 0; round < rounds; ++round) {
        checksum += build(round);
    }
    const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
    std::printf("  %-23s %7.2f ns/object\n", label, elapsed / rounds);
    return checksum;
}

/**
 * @brief Construct a map with identical borrowed keys and inline scalar values.
 * @param input Prepared fields.
 * @return A tree-backed object baseline with no key allocations.
 */
Baseline BuildMap(std::span<const Member> input) {
    Baseline map;
    for (const auto& field : input) {
        map.emplace(field.key_, field.value_);
    }
    return map;
}

/**
 * @brief Compare both representations for a particular object size.
 * @param size Number of fields in the object.
 * @return True if both representations produce identical checksums.
 */
bool RunObject(std::size_t size) {
    std::vector<std::string> keys;
    std::vector<Member>      members;
    keys.reserve(size);
    members.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
        keys.push_back("field_" + std::to_string(index));
        members.push_back({keys.back(), static_cast<std::int64_t>(index + 1)});
    }
    const Value packed   = Value::Object(members);
    const auto  baseline = BuildMap(members);

    constexpr std::size_t         queryCount = 1024;
    std::vector<std::string_view> queries;
    queries.reserve(queryCount);
    std::uint32_t random = 42;
    for (std::size_t index = 0; index < queryCount; ++index) {
        random = random * 1664525u + 1013904223u;
        queries.emplace_back(
            (random >> 16) % 10 == 0 ? std::string_view("absent")
                                     : std::string_view(keys[(random >> 8) % size]));
    }

    std::printf("%zu fields\n", size);
    const auto packedLookup = MeasureLookup("Val lookup", queries, [&](std::string_view key) {
        const auto* found = packed[key];
        return found ? found->As<std::int64_t>().value_or(0) : 0;
    });
    const auto baselineLookup =
        MeasureLookup("std::map lookup", queries, [&](std::string_view key) {
            const auto found = baseline.find(key);
            return found == baseline.end() ? 0 : found->second.As<std::int64_t>().value_or(0);
        });

    const std::size_t iterations = 1000000 / size;
    const auto        packedBuild =
        MeasureBuild("Val build + destroy", iterations, [&](std::size_t round) {
            const auto object = Value::Object(members);
            return object.Find(keys[round % size])->As<std::int64_t>().value_or(0);
        });
    const auto baselineBuild =
        MeasureBuild("std::map build + destroy", iterations, [&](std::size_t round) {
            const auto object = BuildMap(members);
            return object.find(keys[round % size])->second.As<std::int64_t>().value_or(0);
        });
    const auto detached = MeasureBuild("Val copy + set", iterations, [&](std::size_t round) {
        auto        object = packed;
        const auto& key    = keys[round % size];
        return object.Set(key, 42) ? object[key]->As<std::int64_t>().value_or(0) : 0;
    });
    const auto inserted = MeasureBuild("Val copy + insert", iterations, [&](std::size_t) {
        auto object = packed;
        return object.Set("added_field", 42) ? object["added_field"]->As<std::int64_t>().value_or(0)
                                             : 0;
    });
    const auto cloned   = MeasureBuild("Val deep clone", iterations, [&](std::size_t round) {
        const auto object = packed.Clone();
        return object[keys[round % size]]->As<std::int64_t>().value_or(0);
    });
    const bool matched =
        packedLookup == baselineLookup && packedBuild == baselineBuild && packedBuild == cloned &&
        detached == static_cast<std::int64_t>(iterations * 42) && inserted == detached;
    if (size != 1024) {
        return matched;
    }

    Json json = Json::object();
    for (const auto& field : members) {
        json[field.key_] = field.value_.As<std::int64_t>().value_or(0);
    }
    const auto   wire       = json.dump();
    const auto   jsonLookup = MeasureLookup("JSON DOM lookup", queries, [&](std::string_view key) {
        const auto found = json.find(key);
        return found == json.end() ? 0 : found->get<std::int64_t>();
    });
    const auto   decode   = MeasureBuild("JSON parse + lookup", iterations, [&](std::size_t round) {
        const auto parsed = Json::parse(wire);
        return parsed.at(keys[round % size]).get<std::int64_t>();
    });
    const auto   handoff  = MeasureBuild("Val copy + lookup", 2000000, [&](std::size_t round) {
        const auto incoming = packed;
        return incoming[keys[round % size]]->As<std::int64_t>().value_or(0);
    });
    std::int64_t expected = 0;
    for (std::size_t round = 0; round < 2000000; ++round) {
        expected += static_cast<std::int64_t>(round % size + 1);
    }
    return matched && packedLookup == jsonLookup && packedBuild == decode && handoff == expected;
}

/**
 * @brief Measure sequential scans through a packed array of inline numbers.
 * @return True when the scan checksum matches the expected sum.
 */
bool RunArray() {
    constexpr std::size_t size   = 4096;
    constexpr std::size_t rounds = 4096;
    std::vector<Value>    numbers;
    numbers.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
        numbers.emplace_back(static_cast<std::int64_t>(index));
    }
    const auto   array    = Value::Array(numbers);
    const auto   start    = Clock::now();
    std::int64_t checksum = 0;
    for (std::size_t round = 0; round < rounds; ++round) {
        for (const auto& item : array.GetArray()) {
            checksum += item.As<std::int64_t>().value_or(0);
        }
    }
    const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start).count();
    std::printf("%zu-item Val scan: %.2f ns/item\n", size, elapsed / (size * rounds));
    const auto expected = static_cast<std::int64_t>(rounds) * size * (size - 1) / 2;
    const auto indexed =
        MeasureBuild("Val indexed array read", rounds * size, [&](std::size_t round) {
            return array[round % size]->As<std::int64_t>().value_or(-1);
        });
    constexpr std::size_t                     decimalRounds = 500000;
    constexpr std::array<std::string_view, 8> offsets{"0", "5", "1", "6", "2", "7", "3", "4"};
    const auto                                decimal =
        MeasureBuild("Val decimal array read", decimalRounds, [&](std::size_t round) {
            return array[offsets[round % offsets.size()]]->As<std::int64_t>().value_or(-1);
        });
    return checksum == expected && indexed == expected && decimal == (decimalRounds / 8) * 28;
}

/**
 * @brief Compare two ways to transfer prepared sequences containing owned child values.
 * @return True when both handoff paths preserve every checked child.
 */
bool RunArrayHandoff() {
    constexpr std::size_t    size   = 4096;
    constexpr std::size_t    rounds = 512;
    const std::vector<Value> sample(size, Value("shared owned text"));

    auto run = [&](const char* label, auto receive) {
        std::vector<std::vector<Value>> sources(rounds, sample);
        return MeasureBuild(label, rounds, [&](std::size_t round) {
            const Value array = receive(sources[round]);
            const auto  text  = array[sample.size() - 1]->GetString();
            return text == "shared owned text" ? static_cast<std::int64_t>(array.GetArray().size())
                                               : 0;
        });
    };
    const auto packed  = run("Val repack 4096 items", [](std::vector<Value>& items) {
        auto result = Value::Array(items);
        std::vector<Value>{}.swap(items);
        return result;
    });
    const auto adopted = run("Val take 4096 items", [](std::vector<Value>& items) {
        return Value::TakeArray(std::move(items));
    });
    return packed == static_cast<std::int64_t>(size * rounds) && adopted == packed;
}

/**
 * @brief Compare packing borrowed members with consuming prepared members.
 * @return True when both paths preserve the selected heap-backed value.
 */
bool RunObjectHandoff() {
    constexpr std::size_t    size   = 1024;
    constexpr std::size_t    rounds = 2048;
    std::vector<std::string> keys;
    std::vector<Member>      sample;
    keys.reserve(size);
    sample.reserve(size);
    const Value child("shared owned text");
    for (std::size_t index = 0; index < size; ++index) {
        keys.push_back("field_" + std::to_string(index));
        sample.push_back({keys.back(), child});
    }

    const auto run = [&](const char* label, auto receive) {
        std::vector<std::vector<Member>> prepared(rounds, sample);
        return MeasureBuild(label, rounds, [&](std::size_t round) {
            const auto object = receive(prepared[round]);
            const auto text   = object[keys[round % keys.size()]]->GetString();
            return text == "shared owned text"
                       ? static_cast<std::int64_t>(object.GetMembers().size())
                       : 0;
        });
    };
    const auto packed = run("Val retain 1024 fields", [](std::vector<Member>& members) {
        auto result = Value::Object(members);
        members.clear();
        return result;
    });
    const auto moved  = run("Val take 1024 fields", [](std::vector<Member>& members) {
        return Value::TakeObject(std::move(members));
    });
    return packed == static_cast<std::int64_t>(size * rounds) && moved == packed;
}

/**
 * @brief Measure incremental construction with the same number of numeric elements in each array.
 * @return True when incremental construction preserves the element order.
 */
bool RunAppend() {
    constexpr std::size_t size   = 2048;
    constexpr std::size_t rounds = 100;
    const auto            sum    = MeasureBuild("Val append 2048", rounds, [](std::size_t) {
        auto array = Value::Array({});
        for (std::size_t index = 0; index < size; ++index) {
            if (!array.Append(static_cast<std::int64_t>(index))) {
                return std::int64_t{-1};
            }
        }
        return array[size - 1]->As<std::int64_t>().value_or(-1);
    });
    return sum == static_cast<std::int64_t>(rounds * (size - 1));
}

/**
 * @brief Measure incremental keyed construction with prebuilt keys.
 * @return True when all inserted keys can be found with their expected values.
 */
bool RunInsert() {
    constexpr std::size_t    size   = 512;
    constexpr std::size_t    rounds = 100;
    std::vector<std::string> keys;
    keys.reserve(size);
    for (std::size_t index = 0; index < size; ++index) {
        keys.push_back("field_" + std::to_string(index));
    }

    const auto sum = MeasureBuild("Val insert 512", rounds, [&](std::size_t round) {
        auto object = Value::Object({});
        for (std::size_t index = 0; index < size; ++index) {
            if (!object.Set(keys[index], static_cast<std::int64_t>(index))) {
                return std::int64_t{-1};
            }
        }
        return object[keys[size - round - 1]]->As<std::int64_t>().value_or(-1);
    });
    return sum == static_cast<std::int64_t>(rounds * (2 * size - rounds - 1) / 2);
}

/**
 * @brief Time moving already prepared long strings into Val.
 * @return True when all received text has the expected bytes.
 */
bool RunTextHandoff() {
    constexpr std::size_t    bytes  = 64 * 1024;
    constexpr std::size_t    rounds = 1024;
    std::vector<std::string> input(rounds, std::string(bytes, 'a'));
    const auto sum = MeasureBuild("Val take 64 KiB text", rounds, [&](std::size_t round) {
        const Value received(std::move(input[round]));
        const auto  text = *received.GetString();
        return text.back() == 'a' ? static_cast<std::int64_t>(text.size()) : 0;
    });
    return sum == static_cast<std::int64_t>(bytes * rounds);
}

/**
 * @brief Compare copying and consuming previously allocated binary buffers.
 * @return True when both paths preserve their raw bytes.
 */
bool RunBufferHandoff() {
    constexpr std::size_t bytes  = 64 * 1024;
    constexpr std::size_t rounds = 1024;
    const auto            run    = [&](const char* label, auto receive) {
        std::vector<std::vector<std::uint8_t>> input(
            rounds, std::vector<std::uint8_t>(bytes, 0xab));
        return MeasureBuild(label, rounds, [&](std::size_t round) {
            const auto buffer = receive(input[round]);
            const auto raw    = *buffer.GetBuffer();
            return raw.back() == 0xab ? static_cast<std::int64_t>(raw.size()) : 0;
        });
    };
    const auto copied = run("Val copy 64 KiB buffer", [](std::vector<std::uint8_t>& bytes) {
        return Value::Buffer(bytes);
    });
    const auto moved  = run("Val take 64 KiB buffer", [](std::vector<std::uint8_t>& bytes) {
        return Value::TakeBuffer(std::move(bytes));
    });
    return copied == static_cast<std::int64_t>(bytes * rounds) && moved == copied;
}

/**
 * @brief Compare complete encodes and owned decodes for a nested object collection.
 * @return True when both wire formats preserve the checked values.
 */
bool RunTreeCodecs() {
    constexpr std::size_t           count  = 128;
    constexpr std::size_t           rounds = 1000;
    const std::vector<std::uint8_t> raw(24, 0xab);
    const Value                     binary = Value::Buffer(raw);
    std::vector<Value>              items;
    items.reserve(count);
    auto json = Json::array();
    for (std::size_t index = 0; index < count; ++index) {
        items.push_back(Value::Object({
            {     "id",           index},
            {  "route", "shared/packet"},
            {"enabled",            true},
            {   "data",          binary}
        }));
        json.push_back({
            {     "id",             index},
            {  "route",   "shared/packet"},
            {"enabled",              true},
            {   "data", Json::binary(raw)}
        });
    }
    const auto tree  = Value::TakeArray(std::move(items));
    const auto frame = XOS::Val::Serialize(tree);
    if (!frame) {
        return false;
    }
    const auto wire      = frame->Bytes();
    const auto msgpack   = Json::to_msgpack(json);
    const auto valEncode = MeasureBuild("Val encode tree", rounds, [&](std::size_t) {
        const auto bytes = XOS::Val::Serialize(tree);
        return static_cast<std::int64_t>(bytes ? bytes->Bytes().size() : 0);
    });
    const auto msgEncode = MeasureBuild("MsgPack encode tree", rounds, [&](std::size_t) {
        return static_cast<std::int64_t>(Json::to_msgpack(json).size());
    });
    const auto valDecode = MeasureBuild("Val decode tree", rounds, [&](std::size_t round) {
        const auto decoded = XOS::Val::Deserialize(wire);
        return decoded ? (*(*decoded)[round % count])["id"]->As<std::int64_t>().value_or(-1) : -1;
    });
    const auto msgDecode = MeasureBuild("MsgPack decode tree", rounds, [&](std::size_t round) {
        const auto decoded = Json::from_msgpack(msgpack);
        return decoded[round % count]["id"].get<std::int64_t>();
    });
    return valEncode == static_cast<std::int64_t>(rounds * wire.size()) &&
           msgEncode == static_cast<std::int64_t>(rounds * msgpack.size()) &&
           valDecode == msgDecode;
}

/**
 * @brief Inspect a MessagePack bin32 built for the large-buffer benchmark.
 * @param frame Encoded bytes, expected to begin with the bin32 tag.
 * @return Borrowed payload or an empty span on invalid size or tag.
 */
std::span<const std::uint8_t> BorrowMessagePackBin32(std::span<const std::uint8_t> frame) noexcept {
    // Keep prefix loads in the measured loop even for repeated frames.
    const volatile std::uint8_t* header = frame.data();
    if (frame.size() < 5 || header[0] != 0xc6) {
        return {};
    }
    const auto size = (std::uint32_t{header[1]} << 24) | (std::uint32_t{header[2]} << 16) |
                      (std::uint32_t{header[3]} << 8) | std::uint32_t{header[4]};
    return size == frame.size() - 5 ? frame.subspan(5) : std::span<const std::uint8_t>{};
}

/**
 * @brief Compare copying, borrowing and taking ownership of a large binary payload.
 * @return True when the tested paths preserve the original payload.
 */
bool RunBufferCodecs() {
    constexpr std::size_t     size       = 4 * 1024 * 1024;
    constexpr std::size_t     rounds     = 24;
    constexpr std::size_t     viewRounds = 1000000;
    std::vector<std::uint8_t> raw(size, 0xa5);
    const auto                json   = Json::binary(raw);
    const auto                buffer = Value::TakeBuffer(std::move(raw));
    const auto                frame  = XOS::Val::Serialize(buffer);
    if (!frame) {
        return false;
    }
    const auto wire      = frame->Bytes();
    const auto msgpack   = Json::to_msgpack(json);
    const auto bytesSent = MeasureBuild("Val encode contiguous 4 MiB", rounds, [&](std::size_t) {
        const auto bytes = XOS::Val::Serialize(buffer);
        return static_cast<std::int64_t>(bytes ? bytes->Bytes().size() : 0);
    });
    const auto msgSent   = MeasureBuild("MsgPack encode 4 MiB", rounds, [&](std::size_t) {
        return static_cast<std::int64_t>(Json::to_msgpack(json).size());
    });
    const auto parts     = MeasureBuild("Val encode segments 4 MiB", viewRounds, [&](std::size_t) {
        const auto frame = XOS::Val::SerializeBufferParts(buffer);
        return frame ? static_cast<std::int64_t>(frame->Header().size() + frame->payload_.size())
                         : 0;
    });
    const auto copied    = MeasureBuild("Val decode copied 4 MiB", rounds, [&](std::size_t) {
        const auto value = XOS::Val::Deserialize(wire);
        return value ? static_cast<std::int64_t>(value->GetBuffer()->size()) : 0;
    });
    const auto msgCopied = MeasureBuild("MsgPack decode owned 4 MiB", rounds, [&](std::size_t) {
        const auto value = Json::from_msgpack(msgpack);
        return static_cast<std::int64_t>(value.get_binary().size());
    });
    std::vector<std::vector<std::uint8_t>> input(
        rounds, std::vector<std::uint8_t>(wire.begin(), wire.end()));
    std::vector<Value> adopted;
    adopted.reserve(rounds);
    const auto consumed = MeasureBuild("Val adopt received 4 MiB", rounds, [&](std::size_t index) {
        auto value = XOS::Val::DeserializeOwned(std::move(input[index]));
        if (!value) {
            return std::int64_t{0};
        }
        adopted.push_back(std::move(*value));
        return static_cast<std::int64_t>(adopted.back().GetBuffer()->size());
    });
    const auto borrowed = MeasureBuild("Val view received 4 MiB", viewRounds, [&](std::size_t) {
        const auto view = XOS::Val::DeserializeBufferView(wire);
        return view && view->back() == 0xa5 ? static_cast<std::int64_t>(view->size()) : 0;
    });
    // Alternate two valid frame addresses so the inline baseline cannot be hoisted out of the loop.
    const auto alternate = msgpack;
    const auto msgBorrowed =
        MeasureBuild("MsgPack bin32 view 4 MiB", viewRounds, [&](std::size_t index) {
            const auto view = BorrowMessagePackBin32(index % 2 == 0 ? msgpack : alternate);
            return !view.empty() && view.back() == 0xa5 ? static_cast<std::int64_t>(view.size())
                                                        : 0;
        });
    return bytesSent == static_cast<std::int64_t>(rounds * wire.size()) &&
           msgSent == static_cast<std::int64_t>(rounds * msgpack.size()) &&
           parts ==
               static_cast<std::int64_t>(viewRounds) * static_cast<std::int64_t>(wire.size()) &&
           copied == static_cast<std::int64_t>(rounds * size) && msgCopied == copied &&
           consumed == copied && borrowed == static_cast<std::int64_t>(viewRounds) * size &&
           msgBorrowed == borrowed;
}

}  // namespace

/**
 * @brief Run timed comparisons and report the native handle size.
 * @return Zero when all measured checksums agree.
 */
int main() {
    std::printf("sizeof(Value) = %zu bytes\n", sizeof(Value));
    return RunObject(4) && RunObject(8) && RunObject(64) && RunObject(1024) && RunArray() &&
                   RunAppend() && RunInsert() && RunTextHandoff() && RunArrayHandoff() &&
                   RunObjectHandoff() && RunBufferHandoff() && RunTreeCodecs() && RunBufferCodecs()
               ? 0
               : 1;
}
