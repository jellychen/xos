/**
 * @file value-tests.cc
 * @brief Verifies packed allocation budgets, conversions, ownership and cross-thread reads.
 */

#if defined(_WIN32)
// Match a Windows host that includes its platform APIs before Val.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// rpcndr.h defines "small" as a legacy IDL type macro.
#ifdef small
#undef small
#endif
#ifdef GetObject
#define XOS_VAL_TEST_WINDOWS_GET_OBJECT
#endif
#endif

#include "components/val/value.h"
#include "components/val/codec.h"

#include "codec-tests.h"
#include "value-stress.h"

#if defined(XOS_VAL_TEST_WINDOWS_GET_OBJECT) && !defined(GetObject)
#error Val must preserve the Windows GDI GetObject macro
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <utility>

#if defined(__STDCPP_THREADS__) && (!defined(__wasm__) || defined(__wasm_atomics__))
#include <thread>
#endif

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#define XOS_VAL_TEST_EXCEPTIONS
#endif

namespace {

using XOS::Val::Member;
using XOS::Val::Type;
using XOS::Val::Value;
using namespace std::string_view_literals;

/** @brief Counts allocation calls in the process for isolated budget checks. */
std::atomic<std::size_t> allocations{0};

/** @brief Tracks outstanding allocation calls for an injected allocation failure. */
std::atomic<std::size_t> outstanding{0};

/** @brief Remaining nonthrowing allocations before an injected failure. */
std::atomic<std::size_t> fallibleBudget{(std::numeric_limits<std::size_t>::max)()};

#ifdef XOS_VAL_TEST_EXCEPTIONS
/** @brief Remaining permitted allocations, or an unlimited allocation budget. */
std::atomic<std::size_t> budget{std::numeric_limits<std::size_t>::max()};
#endif

/** @brief Allocate and count a block without throwing. */
void* AllocateCounted(std::size_t bytes) noexcept {
    void* memory = std::malloc(bytes == 0 ? 1 : bytes);
    if (memory) {
        allocations.fetch_add(1);
        outstanding.fetch_add(1);
    }
    return memory;
}

/**
 * @brief Count successful allocations and optionally fail at a selected allocation.
 * @param bytes Minimum number of bytes to allocate.
 * @return New allocation.
 * @throws std::bad_alloc If a failure was injected or storage could not be allocated.
 */
void* Allocate(std::size_t bytes) {
#ifdef XOS_VAL_TEST_EXCEPTIONS
    if (const auto remaining = budget.load();
        remaining != std::numeric_limits<std::size_t>::max()) {
        if (remaining == 0) {
            throw std::bad_alloc();
        }
        budget.fetch_sub(1);
    }
#endif
    if (void* memory = AllocateCounted(bytes)) {
        return memory;
    }
#ifdef XOS_VAL_TEST_EXCEPTIONS
    throw std::bad_alloc();
#else
    std::abort();
#endif
}

/**
 * @brief Free a counted allocation.
 * @param memory Previously allocated storage or nullptr.
 */
void Deallocate(void* memory) noexcept {
    if (memory) {
        outstanding.fetch_sub(1);
        std::free(memory);
    }
}

}  // namespace

/**
 * @brief Count ordinary scalar allocations in implementation and library code.
 * @param bytes Number of bytes requested.
 * @return Allocated storage.
 * @throws std::bad_alloc On allocation failure.
 */
void* operator new(std::size_t bytes) {
    return Allocate(bytes);
}

/**
 * @brief Count ordinary array allocations, including packed payload blocks.
 * @param bytes Number of bytes requested.
 * @return Allocated storage.
 * @throws std::bad_alloc On allocation failure.
 */
void* operator new[](std::size_t bytes) {
    return Allocate(bytes);
}

/** @brief Count codec allocations and simulate failures even in exception-free builds. */
void* operator new[](std::size_t bytes, const std::nothrow_t&) noexcept {
    if (const auto remaining = fallibleBudget.load();
        remaining != (std::numeric_limits<std::size_t>::max)()) {
        if (remaining == 0) {
            return nullptr;
        }
        fallibleBudget.fetch_sub(1);
    }
    return AllocateCounted(bytes);
}

/** @brief Release storage if construction following a nonthrowing allocation fails. */
void operator delete[](void* memory, const std::nothrow_t&) noexcept {
    Deallocate(memory);
}

/**
 * @brief Release counted scalar storage.
 * @param memory Allocated storage or nullptr.
 */
void operator delete(void* memory) noexcept {
    Deallocate(memory);
}

/**
 * @brief Release counted array storage.
 * @param memory Allocated storage or nullptr.
 */
void operator delete[](void* memory) noexcept {
    Deallocate(memory);
}

/**
 * @brief Release counted scalar storage when sized deletion is enabled.
 * @param memory Allocated storage or nullptr.
 * @param size Original allocation size.
 */
void operator delete(void* memory, [[maybe_unused]] std::size_t size) noexcept {
    Deallocate(memory);
}

/**
 * @brief Release counted array storage when sized deletion is enabled.
 * @param memory Allocated storage or nullptr.
 * @param size Original allocation size.
 */
void operator delete[](void* memory, [[maybe_unused]] std::size_t size) noexcept {
    Deallocate(memory);
}

namespace {

/**
 * @brief Keep assertions enabled in debug and release builds.
 * @param condition Required outcome.
 * @param message Diagnostic identifying the failed check.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(EXIT_FAILURE);
    }
}

/**
 * @brief Exercise dynamic scalar conversions at signed, unsigned and floating-point bounds.
 */
void TestConversions() {
    constexpr auto maxUInt = std::numeric_limits<std::uint64_t>::max();
    constexpr auto minInt  = std::numeric_limits<std::int64_t>::min();
    Require(Value{}.IsNull() && Value(nullptr).IsNull(), "Null construction failed");
    Require(Value(static_cast<const char*>(nullptr)).IsNull(), "Null C string changed type");
    Require(
        Value(0).GetType() == Type::INT64 && Value(0u).GetType() == Type::UINT64, "Integer tag");
    Require(
        Value(true).As<int>() == 1 && Value(false).As<std::string>() == "false", "Bool coercion");
    Require(Value(" \t+42\n").As<int>() == 42, "Signed text conversion failed");
    Require(Value(" TrUE ").As<bool>() == true && Value("fAlSe").As<bool>() == false, "Bool text");
    Require(
        Value("-2.5e-1").As<double>() == -0.25 && Value("+.5").As<float>() == 0.5f, "Float text");
    Require(Value("0e2").As<bool>() == false && Value("-3").As<bool>() == true, "Numeric bool");
    Require(Value("18446744073709551615").As<std::uint64_t>() == maxUInt, "Max unsigned parse");
    Require(Value("-9223372036854775808").As<std::int64_t>() == minInt, "Min signed parse");
    Require(Value(-0x1p63).As<std::int64_t>() == minInt, "Min signed double cast");
    Require(Value(std::nextafter(0x1p64, 0.0)).As<std::uint64_t>().has_value(), "Unsigned bound");
    Require(!Value(maxUInt).As<std::int64_t>(), "Unsigned overflow was accepted");
    Require(!Value(-1).As<unsigned>() && !Value(256).As<std::uint8_t>(), "Narrowing wrapped");
    Require(!Value(128).As<std::int8_t>() && Value(-128).As<std::int8_t>() == -128, "Int8 bounds");
    Require(
        !Value(0x1p63).As<std::int64_t>() && !Value(0x1p64).As<std::uint64_t>(), "Overflow cast");
    Require(!Value(3.5).As<int>() && !Value(-0.5).As<unsigned>(), "Fractional cast was accepted");
    Require(!Value(1e100).As<float>(), "Float overflow was accepted");
    Require(!Value("3.0").As<int>() && Value(3.0).As<int>() == 3, "Integer grammar");
    for (const auto text :
         {" ", "+", "+-1", "0x10", "1,0", "1e", "nan", "inf", "1e3000", "1e-3000"}) {
        Require(!Value(text).As<double>(), "Invalid float text was accepted");
    }
    Require(!Value("18446744073709551616").As<std::uint64_t>(), "Overflowing text was accepted");
    Require(!Value("no").As<bool>() && !Value{}.As<int>(), "Unexpected successful conversion");
    Require(!Value::Array({1}).As<std::string>(), "Container formatted as a scalar");

    const double number    = std::nextafter(1.0, 2.0);
    const auto   formatted = Value(number).As<std::string>();
    Require(formatted && Value(*formatted).As<double>() == number, "Double round trip lost bits");
    const auto tiny     = std::numeric_limits<double>::denorm_min();
    const auto tinyText = Value(tiny).As<std::string>();
    Require(tinyText && Value(*tinyText).As<double>() == tiny, "Subnormal round trip lost bits");
    Require(
        Value("1.40129846e-45").As<float>() == std::numeric_limits<float>::denorm_min(),
        "Float subnormal text was rejected");
    Require(Value(maxUInt).As<std::string>() == "18446744073709551615", "Unsigned format");

#ifdef XOS_VAL_TEST_EXCEPTIONS
    try {
        const Value invalid(std::numeric_limits<double>::infinity());
        Require(false, "Non-finite double was accepted");
    } catch (const std::invalid_argument&) {
    }
#endif
}

/**
 * @brief Ensure single-block construction and allocation-free inline values, reads and handoffs.
 */
void TestAllocationBudgets() {
    constexpr std::array keys{
        "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"};
    std::array<Member, keys.size()> members;
    for (std::size_t index = 0; index < keys.size(); ++index) {
        members[index] = {keys[index], index};
    }

    const auto  before = allocations.load();
    const Value scalar(5);
    const Value shortText("abc\0defg"sv);
    const auto  emptyArray  = Value::Array({});
    const auto  emptyObject = Value::Object({});
    Require(scalar.As<int>() == 5 && shortText.GetString() == "abc\0defg"sv, "Inline storage");
    Require(
        emptyArray.GetType() == Type::ARRAY && emptyObject.GetType() == Type::OBJECT, "Empty tags");
    Require(!emptyArray.At(0) && !emptyObject.Find(""), "Empty container lookup");
    Require(allocations.load() == before, "Inline values allocated memory");

    const Value text("0123456789abcdef");
    Require(allocations.load() == before + 1, "Long text did not use one allocation");
    const auto array = Value::Array({scalar, text, shortText});
    Require(allocations.load() == before + 2, "Array did not use one allocation");
    const auto small = Value::Object({
        {"long key with its own storage",  text},
        {                        "array", array}
    });
    Require(allocations.load() == before + 3, "Small object did not use one allocation");
    const auto indexed = Value::Object(members);
    Require(allocations.load() == before + 4, "Indexed object did not use one allocation");

    Value       copied = indexed;
    const Value moved  = std::move(copied);
    Require(
        copied.IsNull() && moved.GetMembers().data() == indexed.GetMembers().data(),
        "Handoff copied storage");
    for (std::size_t index = 0; index < keys.size(); ++index) {
        const auto* found = moved.Find(keys[index]);
        Require(found && found->As<std::size_t>() == index, "Indexed lookup failed");
    }
    Require(
        !moved.Find("missing") && array.At(1)->GetString() == text.GetString(), "Lookup mismatch");
    Require(allocations.load() == before + 4, "Handoff or lookup allocated memory");
}

/**
 * @brief Verify transfer of owned text buffers and independent copies of their bytes.
 */
void TestOwnedText() {
    std::string source(65536, 'v');
    source[52]              = '\0';
    const auto* original    = source.data();
    const bool  canTransfer = source.capacity() - source.size() <= source.size();
    const auto  before      = allocations.load();
    const Value received(std::move(source));
    const auto  text = *received.GetString();
    Require(
        (text.data() == original) == canTransfer && text.size() == 65536 && text[52] == '\0',
        "Moving long text copied its buffer or changed its bytes");
    Require(allocations.load() == before + 1, "Long text handoff allocated a second data buffer");
    const Value shared = received;
    Require(
        shared.GetString()->data() == text.data(),
        "Shared text no longer points to the owned buffer");
    const auto cloned = received.Clone();
    Require(
        cloned.GetString() == text && cloned.GetString()->data() != text.data(),
        "Deep clone kept the original text buffer");

    std::string roomy(96, 'r');
    roomy.reserve(16384);
    const auto* roomyData = roomy.data();
    const Value packed(std::move(roomy));
    Require(
        packed.GetString()->size() == 96 && packed.GetString()->data() != roomyData,
        "Small message unexpectedly retained a large unused text allocation");

#ifdef XOS_VAL_TEST_EXCEPTIONS
    std::string pending(65536, 'x');
    const auto* pendingData = pending.data();
    bool        rejected    = false;
    budget.store(0);
    try {
        static_cast<void>(Value(std::move(pending)));
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    budget.store((std::numeric_limits<std::size_t>::max)());
    Require(
        rejected && pending.data() == pendingData && pending.size() == 65536,
        "Failed text handoff consumed the source buffer");
#endif
}

/**
 * @brief Exercise inline, copied and adopted binary buffers and their ownership boundaries.
 */
void TestBuffers() {
    const auto  inlineBefore = allocations.load();
    const auto  empty        = Value::Buffer({});
    const auto  small        = Value::Buffer({0, 255, 0, 3, 0x80, 5, 0, 7});
    const Value null{};
    Require(
        empty.GetType() == Type::BUFFER && empty.GetBuffer() && empty.GetBuffer()->empty(),
        "Empty buffer was confused with null or a type mismatch");
    Require(
        !null.GetBuffer() && !small.GetString() && !small.As<std::string>() &&
            small.GetBuffer()->size() == 8 && (*small.GetBuffer())[1] == 255 &&
            (*small.GetBuffer())[4] == 0x80 && allocations.load() == inlineBefore,
        "Inline buffer allocated, changed bytes, or was treated as text");

    std::array<std::byte, 9> input{};
    input[2]              = std::byte{0xff};
    const auto beforeCopy = allocations.load();
    const auto packed     = Value::Buffer(std::span<const std::byte>(input));
    input[2]              = std::byte{0};
    Require(
        (*packed.GetBuffer())[2] == 255 && allocations.load() == beforeCopy + 1,
        "Packed buffer retained borrowed input or allocated twice");

    std::vector<std::uint8_t> bytes(65536, 0xa5);
    bytes[21]            = 0;
    const auto* original = bytes.data();
#ifdef XOS_VAL_TEST_EXCEPTIONS
    bool failed = false;
    budget.store(0);
    try {
        static_cast<void>(Value::TakeBuffer(std::move(bytes)));
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    budget.store((std::numeric_limits<std::size_t>::max)());
    Require(
        failed && bytes.data() == original && bytes.size() == 65536,
        "Failed buffer handoff consumed its input");
#endif
    const auto beforeTake = allocations.load();
    auto       adopted    = Value::TakeBuffer(std::move(bytes));
    adopted.SetReadOnly();
    const auto shared = adopted;
    Require(
        bytes.empty() && adopted.GetBuffer()->data() == original &&
            shared.GetBuffer()->data() == original && allocations.load() == beforeTake + 1,
        "Buffer handoff or ordinary copy duplicated its bytes");

    auto        tree        = Value::Object({
        {"data", Value::Array({std::move(adopted), packed, small})}
    });
    const auto  clone       = tree.Clone();
    const auto* copied      = clone["data"]->At(0);
    const auto  clonedBytes = *copied->GetBuffer();
    Require(
        copied->IsReadOnly() && clonedBytes.data() != original &&
            std::ranges::equal(clonedBytes, *shared.GetBuffer()) &&
            (*clone["data"]->At(1)->GetBuffer())[2] == 255,
        "Deep clone failed to copy nested binary data independently");
    tree = {};
    Require(
        (*shared.GetBuffer())[21] == 0 && (*shared.GetBuffer())[22] == 0xa5,
        "Destroying a snapshot invalidated its adopted buffer");

    auto       smallSource     = std::vector<std::uint8_t>{0, 99};
    const auto beforeSmallTake = allocations.load();
    const auto smallTake       = Value::TakeBuffer(std::move(smallSource));
    Require(
        smallSource.empty() && (*smallTake.GetBuffer())[1] == 99 &&
            allocations.load() == beforeSmallTake,
        "Small buffer handoff allocated");
}

/**
 * @brief Verify exact keys, duplicate replacement and ownership of an input key buffer.
 */
void TestObjects() {
    char       source[] = "mutable key";
    const auto small    = Value::Object({
        {  source,       1},
        {      "", nullptr},
        {"a\0b"sv,       2},
        {  source,       3}
    });
    source[0]           = 'M';
    Require(
        small.GetMembers().size() == 3 && small.GetMembers()[0].key_ == "mutable key",
        "Keys changed");
    Require(small.Find("mutable key")->As<int>() == 3 && !small.Find(source), "Key ownership");
    Require(small.Find("")->IsNull() && small.Find("a\0b"sv)->As<int>() == 2, "Exact byte keys");

    const auto large = Value::Object({
        {"a",   0},
        {"b",   1},
        {"c",   2},
        {"d",   3},
        {"e",   4},
        {"f",   5},
        {"g",   6},
        {"h",   7},
        {"i",   8},
        {"b", 100},
        {"a", 101},
        {"c", 102},
    });
    Require(
        large.GetMembers().size() == 9 && large.GetMembers()[1].key_ == "b", "Index member order");
    Require(
        large.Find("a")->As<int>() == 101 && large.Find("b")->As<int>() == 100, "Index duplicate");
    const auto clone = large.Clone();
    Require(clone.Find("i")->As<int>() == 8 && clone.Find("c")->As<int>() == 102, "Index clone");

    const auto shortKeys = Value::Object({
        {   "a\0de"sv, 1},
        {"abcde\0g"sv, 2},
        {  "abcdefgx", 3},
        {  "abcdefgy", 4}
    });
    Require(
        shortKeys["a\0de"sv]->As<int>() == 1 && shortKeys["abcde\0g"sv]->As<int>() == 2 &&
            shortKeys["abcdefgx"]->As<int>() == 3 && shortKeys["abcdefgy"]->As<int>() == 4 &&
            !shortKeys["abcdefg"] && !shortKeys["ab\0de"sv],
        "Short key comparison lost length or byte distinctions");
}

/**
 * @brief Verify that consuming an object preserves order, duplicate winners and aliased keys.
 */
void TestOwnedObject() {
    std::vector<Member> members{
        {   "first", "long key stored in an overwritten value"},
        {  "inline",                                  "a\0b"sv},
        {   "first",                 "heap-backed final child"},
        {        "",                                         7},
        {"external",                                        56},
        { "aliased",                                        12},
    };
    // Some keys borrow from values that will disappear when the input vector is consumed.
    members[4].key_ = *members[0].value_.GetString();
    members[5].key_ = *members[1].value_.GetString();
    members[2].value_.SetReadOnly();
    const auto childBuffer = members[2].value_.GetString()->data();
    const auto capacity    = members.capacity();

#ifdef XOS_VAL_TEST_EXCEPTIONS
    bool failed = false;
    budget.store(0);
    try {
        static_cast<void>(Value::TakeObject(std::move(members)));
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    budget.store((std::numeric_limits<std::size_t>::max)());
    Require(
        failed && members.size() == 6 && members[2].value_.GetString()->data() == childBuffer &&
            members[5].key_ == "a\0b"sv,
        "Failed object handoff changed its source");
#endif

    const auto before = allocations.load();
    const auto object = Value::TakeObject(std::move(members));
    Require(
        members.empty() && members.capacity() == capacity && allocations.load() - before == 1,
        "Object handoff used extra storage or discarded reusable capacity");
    Require(
        object.GetMembers().size() == 5 && object.GetMembers()[0].key_ == "first" &&
            object["first"]->GetString()->data() == childBuffer && object["first"]->IsReadOnly() &&
            object[""]->As<int>() == 7 &&
            object["long key stored in an overwritten value"]->As<int>() == 56 &&
            object["a\0b"sv]->As<int>() == 12,
        "Object handoff lost data or copied a child buffer");

    auto small = std::vector<Member>{
        {"x", 1},
        {"y", 2},
        {"x", 3}
    };
    const auto exact = Value::TakeObject(std::move(small));
    Require(
        small.empty() && exact.GetMembers().size() == 2 && exact["x"]->As<int>() == 3,
        "Small object handoff lost its last duplicate");
    Require(Value::TakeObject({}).GetType() == Type::OBJECT, "Empty object handoff changed type");
}

/**
 * @brief Exercise the wide key count across exact copies, unchanged indexes, and rehashing.
 */
void TestWideObjectKeys() {
    std::string wide(65535, 'w');
    wide[37]             = '\0';
    const auto exact     = Value::Object({
        {wide, 19}
    });
    const auto exactCopy = exact.Clone();
    Require(
        exactCopy[wide] && exactCopy[wide]->As<int>() == 19,
        "The inline key count boundary lost a byte");

    const auto before = Value::Object({
        { "a", 0},
        { "b", 1},
        { "c", 2},
        { "d", 3},
        { "e", 4},
        { "f", 5},
        { "g", 6},
        {wide, 7}
    });
    auto       grown  = before;
    Require(
        grown.Set("h", 8) && grown.Set("i", 9) && grown.Set("j", 10),
        "The wide-key object could not grow across an index resize");
    const auto after = grown.Clone();
    Require(
        after.GetMembers().size() == 11 && after[wide]->As<int>() == 7 &&
            after["h"]->As<int>() == 8 && after["j"]->As<int>() == 10 && !before["h"],
        "Growing the wide-key object corrupted a lookup or changed the shared snapshot");
    Require(
        after.GetMembers()[7].key_.data() != before.GetMembers()[7].key_.data(),
        "Cloning a wide key did not copy its storage");
}

/**
 * @brief Verify detached descendants, exception cleanup and robust release of deeply nested data.
 */
void TestCloneAndRelease() {
    const Value longText("long byte string for shared child");
    auto        original      = Value::Object({
        {"long key name", Value::Array({longText, longText})}
    });
    const auto* originalArray = original.Find("long key name");
    const auto  before        = allocations.load();
    auto        clone         = original.Clone();
    auto*       clonedArray   = clone.Find("long key name");
    Require(allocations.load() == before + 4, "Normal clone used traversal allocations");
    Require(
        clone.GetMembers()[0].key_.data() != original.GetMembers()[0].key_.data(), "Key shared");
    Require(
        clonedArray != originalArray && clonedArray->At(0) != originalArray->At(0), "Array shared");
    Require(clonedArray->At(0)->GetString()->data() != longText.GetString()->data(), "Text shared");
    Require(
        clonedArray->At(0)->GetString()->data() != clonedArray->At(1)->GetString()->data(),
        "Clone aliases");

#ifdef XOS_VAL_TEST_EXCEPTIONS
    const auto live = outstanding.load();
    for (std::size_t limit = 0; limit < 4; ++limit) {
        bool failed = false;
        budget.store(limit);
        try {
            static_cast<void>(original.Clone());
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        budget.store(std::numeric_limits<std::size_t>::max());
        Require(failed && outstanding.load() == live, "A partial clone leaked allocated storage");
    }
#endif

    // Replacing an owner with one of its own child values must retain the child first.
    original = *originalArray->At(0);
    clone    = {};
    Require(original.GetString() == longText.GetString(), "Aliased copy assignment lost ownership");

    constexpr std::size_t depth = 50000;
    Value                 chain(9);
    for (std::size_t level = 0; level < depth; ++level) {
        chain = level % 2 == 0 ? Value::Array({
                                     chain
        })
                               : Value::Object({{"child", chain}});
    }
    auto         deep  = chain.Clone();
    const Value* child = &deep;
    for (std::size_t level = depth; level != 0; --level) {
        child = level % 2 != 0 ? child->At(0) : child->Find("child");
        Require(child != nullptr, "Deep clone lost a child");
    }
    chain = {};
    Require(child->As<int>() == 9, "Deep clone lost its original leaf");
    deep = {};
}

/**
 * @brief Check keyed iteration, write isolation, and allocation budgets for common edits.
 */
void TestKeyedEdits() {
    auto object = Value::Object({
        {     "0",  "zero"},
        {"number",       1},
        {  "null", nullptr}
    });
    auto array  = Value::Array({3, 4});
    Require(object["0"]->GetString() == "zero" && !object[0], "Numeric object key changed");
    Require(object["null"]->IsNull() && !object["missing"], "Missing key confused with null");
    Require(array[0] == array["0"] && array["1"]->As<int>() == 4, "Array direct indexing");
    Require(
        !array["-1"] && !array["+1"] && !array["a"] && !array["/"] && !array[":"] &&
            !array["1.0"] && !array[""] && !array["18446744073709551616"] && !array[2],
        "Array accepted an invalid offset");

    const auto before = allocations.load();
    int        sum    = 0;
    for (const auto& item : array.GetArray()) {
        sum += item.As<int>().value_or(0);
    }
    for (const auto& [key, item] : object.GetMembers()) {
        Require(object[key] == &item, "Object iteration and lookup disagreed");
    }
    Require(sum == 7 && allocations.load() == before, "Iteration allocated or lost a value");

    Require(object.Set("number", 2) && array.Set(1, 5), "Unique entry update failed");
    Require(allocations.load() == before, "Unique entry update allocated");
    const Value snapshot      = object;
    const Value arraySnapshot = array;
    Require(object.Set("number", 6) && array.Set(1, 6), "Shared entry update failed");
    Require(allocations.load() == before + 2, "Shared entry updates each need one allocation");
    Require(snapshot["number"]->As<int>() == 2 && arraySnapshot[1]->As<int>() == 5, "Write leaked");
    Require(object.Set("new", nullptr) && array.Append(7), "Container growth failed");
    Require(
        allocations.load() == before + 4 && object["new"]->IsNull() && array[2]->As<int>() == 7,
        "Container growth allocation or result");

    object.SetReadOnly();
    array.SetReadOnly();
    const auto beforeFreeze = allocations.load();
    Require(
        !object.Set("new", 8) && !object.Set("missing", 8) && !array.Append(8) && !array.Set(0, 8),
        "Read-only value accepted a write");
    Require(allocations.load() == beforeFreeze, "Read-only write allocated");
    const auto locked = Value::Array({object, array}).Clone();
    Require(locked[0]->IsReadOnly() && locked[1]->IsReadOnly(), "Clone lost nested write gates");
    auto editable = object;
    editable.SetReadOnly(false);
    Require(editable.Set("new", 8) && object["new"]->IsNull(), "Editable copy changed a snapshot");

    // A self reference denotes the previous snapshot and must never introduce a cycle.
    editable.SetReadOnly(false);
    Require(
        editable.Set("self", editable) && !(*editable["self"])["self"], "Self edit made a cycle");
    auto empty = Value::Array({});
    Require(!empty.Set(0, 1) && empty.Append(1) && empty[0]->As<int>() == 1, "Empty array append");

#ifdef XOS_VAL_TEST_EXCEPTIONS
    auto shared = snapshot;
    bool failed = false;
    budget.store(0);
    try {
        static_cast<void>(shared.Set("number", 9));
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    budget.store(std::numeric_limits<std::size_t>::max());
    Require(
        failed && shared["number"] == snapshot["number"] && shared["number"]->As<int>() == 2,
        "Failed write detached or modified shared storage");
#endif
}

/**
 * @brief Verify amortized allocation, initialized length, and snapshot isolation for array growth.
 */
void TestArrayGrowth() {
    const auto before = allocations.load();
    auto       array  = Value::Array({});
    for (std::size_t index = 0; index < 2048; ++index) {
        Require(array.Append(index), "Incremental append failed");
    }
    Require(allocations.load() - before <= 24, "Incremental append used too many allocations");
    Require(array.GetArray().size() == 2048, "Array iteration exposed spare slots");
    for (std::size_t index = 0; index < 2048; ++index) {
        Require(array[index]->As<std::size_t>() == index, "Incremental append changed an element");
    }

    auto growing = Value::Array({0, 1});
    Require(growing.Append(2), "Could not create spare capacity for snapshot test");
    auto       snapshot         = growing;
    const auto sharedAllocation = snapshot.GetArray().data();
    Require(growing.Append(3), "Shared append failed with spare capacity");
    Require(
        !snapshot[3] && snapshot.GetArray().data() == sharedAllocation &&
            growing.GetArray().data() != sharedAllocation,
        "Append wrote into shared spare capacity");

    const auto uniqueBefore = allocations.load();
    Require(
        snapshot.Append(4) && allocations.load() == uniqueBefore &&
            snapshot.GetArray().data() == sharedAllocation && snapshot[3]->As<int>() == 4,
        "Uniquely owned spare capacity did not get reused");

    auto       self      = Value::Array({"heap-backed array child"});
    const auto childData = self[0]->GetString()->data();
    Require(
        self.Append(7) && self[0]->GetString()->data() == childData,
        "Array growth duplicated heap-backed child storage");
    Require(self.Append(self) && !(*self[2])[2], "Self append made a cycle");
}

/**
 * @brief Validate reserved object growth, snapshot isolation, and aliased input keys.
 */
void TestObjectGrowth() {
    std::array<std::string, 512> keys;
    for (std::size_t index = 0; index < keys.size(); ++index) {
        keys[index] = "field_" + std::to_string(index);
    }
    const auto before = allocations.load();
    auto       object = Value::Object({});
    for (std::size_t index = 0; index < keys.size(); ++index) {
        Require(object.Set(keys[index], index), "Incremental member insertion failed");
    }
    Require(
        allocations.load() - before <= 24, "Incremental object inserts used too many allocations");
    const auto cloned  = object.Clone();
    const auto members = object.GetMembers();
    Require(members.size() == keys.size(), "Object iteration exposed reserved members");
    for (std::size_t index = 0; index < keys.size(); ++index) {
        Require(
            members[index].key_ == keys[index] && object[keys[index]] == &members[index].value_ &&
                cloned[keys[index]]->As<std::size_t>() == index,
            "Object growth changed member order, keys or values");
    }

    // A shared payload cannot use its spare slots until all other owners have detached.
    auto growing = Value::Object({});
    Require(growing.Set("first", 1), "Could not create object with spare capacity");
    auto       snapshot         = growing;
    const auto sharedAllocation = snapshot.GetMembers().data();
    Require(
        growing.Set("second", 2) && !snapshot["second"] &&
            growing.GetMembers().data() != sharedAllocation,
        "Object insert wrote into shared spare capacity");
    const auto uniqueBefore = allocations.load();
    Require(
        snapshot.Set("third", 3) && allocations.load() == uniqueBefore &&
            snapshot.GetMembers().data() == sharedAllocation && snapshot["third"]->As<int>() == 3,
        "Uniquely owned reserved object did not reuse its allocation");

    auto       aliased   = Value::Object({
        {  "key",                   "borrow"},
        {"child", "heap-backed object child"}
    });
    const auto key       = *aliased["key"]->GetString();
    const auto childData = aliased["child"]->GetString()->data();
    Require(
        aliased.Set(key, 4) && aliased["borrow"]->As<int>() == 4 &&
            aliased["key"]->GetString() == "borrow" &&
            aliased["child"]->GetString()->data() == childData,
        "Object growth corrupted an aliased key or copied heap-backed child storage");
}

/**
 * @brief Exercise adopted arrays through mutation, compaction, cloning and final release.
 */
void TestOwnedArray() {
    std::vector<Value> items(64, Value("heap-backed array text"));
    items.reserve(96);
    const auto* original = items.data();
    const auto  before   = allocations.load();
    auto        array    = Value::TakeArray(std::move(items));
    Require(
        items.empty() && array.GetArray().data() == original && allocations.load() == before + 1,
        "Array transfer did not adopt the original buffer");
    Require(
        array.Append(41) && array.GetArray().data() == original && array["64"]->As<int>() == 41 &&
            allocations.load() == before + 1,
        "Adopted array could not use reserved vector capacity");

    const auto snapshot = array;
    auto       clone    = array.Clone();
    Require(
        clone.GetArray().data() != original && clone[0]->GetString() == array[0]->GetString() &&
            clone[0]->GetString()->data() != array[0]->GetString()->data(),
        "Cloning an adopted array retained original storage");
    Require(
        array.Set(0, 7) && array.Append(9) && array[0]->As<int>() == 7 &&
            array[65]->As<int>() == 9 && snapshot.GetArray().data() == original &&
            snapshot[0]->GetString() == "heap-backed array text" && !snapshot[65],
        "Write detached an adopted array incorrectly");

    std::vector<Value> oversized(16, Value(13));
    oversized.reserve(256);
    const auto oversizedStorage = reinterpret_cast<std::uintptr_t>(oversized.data());
    const auto compact          = Value::TakeArray(std::move(oversized));
    Require(
        oversized.empty() &&
            reinterpret_cast<std::uintptr_t>(compact.GetArray().data()) != oversizedStorage &&
            compact[15]->As<int>() == 13,
        "Taking a sparse buffer did not compact it");

#ifdef XOS_VAL_TEST_EXCEPTIONS
    std::vector<Value> failureInput(32, Value(5));
    const auto*        failureStorage = failureInput.data();
    bool               failed         = false;
    budget.store(0);
    try {
        static_cast<void>(Value::TakeArray(std::move(failureInput)));
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    budget.store(std::numeric_limits<std::size_t>::max());
    Require(
        failed && failureInput.data() == failureStorage && failureInput.size() == 32,
        "A failed array adoption consumed the source buffer");

    std::vector<Value> full(16, Value(5));
    full.resize(full.capacity(), Value(5));
    const auto fullSize = full.size();
    auto       growing  = Value::TakeArray(std::move(full));
    failed              = false;
    budget.store(0);
    try {
        static_cast<void>(growing.Append(17));
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    budget.store(std::numeric_limits<std::size_t>::max());
    Require(
        failed && growing.GetArray().size() == fullSize && growing[fullSize - 1]->As<int>() == 5 &&
            growing.Append(17) && growing[fullSize]->As<int>() == 17,
        "A failed append changed an adopted array");
#endif

    // A chain of adopted vectors must drain through the iterative work list.
    Value chain(11);
    for (int index = 0; index < 12000; ++index) {
        std::vector<Value> frame(16);
        frame[0] = std::move(chain);
        chain    = Value::TakeArray(std::move(frame));
    }
    chain = {};
}

#if defined(__STDCPP_THREADS__) && (!defined(__wasm__) || defined(__wasm_atomics__))
/**
 * @brief Race independent handles against each other while retaining the same immutable tree.
 */
void TestConcurrentHandoff() {
    auto                       root = Value::Object({
        {"items", Value::Array({1, "shared payload bytes", 3})},
        {"data", Value::TakeBuffer(std::vector<std::uint8_t>(65536, 0xa5))},
    });
    std::atomic<bool>          start{false};
    std::array<std::thread, 4> readers;
    for (auto& reader : readers) {
        reader = std::thread([snapshot = root, &start] {
            while (!start.load(std::memory_order_acquire)) {
                std::this_thread::yield();
            }
            for (int iteration = 0; iteration < 16000; ++iteration) {
                auto        local = snapshot;
                const auto* items = local.Find("items");
                Require(
                    items->At(0)->As<int>() == 1 &&
                        items->At(1)->GetString() == "shared payload bytes",
                    "Concurrent read failed");
                if (iteration % 13 == 0) {
                    Require(
                        local.Set("writer", iteration) && !snapshot["writer"] &&
                            local["writer"]->As<int>() == iteration &&
                            local["data"]->GetBuffer()->data() ==
                                snapshot["data"]->GetBuffer()->data(),
                        "Concurrent snapshots shared a write or duplicated buffer storage");
                }
                if (iteration % 127 == 0) {
                    const auto clone  = local.Clone();
                    const auto source = *local["data"]->GetBuffer();
                    const auto bytes  = *clone["data"]->GetBuffer();
                    Require(
                        bytes.data() != source.data() && std::ranges::equal(bytes, source),
                        "Concurrent deep copy did not isolate its bytes");
                }
            }
        });
    }
    start.store(true, std::memory_order_release);
    Require(root.Set("items", Value::Array({8, 9})), "Concurrent writer failed to detach");
    root = {};
    for (auto& reader : readers) {
        reader.join();
    }
}
#endif

/**
 * @brief Replace a container with an element from the vector it previously adopted.
 */
void TestMoveFromOwnedElement() {
    std::vector<Value> entries(32);
    entries[0] = Value::Buffer({0, 5, 2, 3, 4, 5, 6, 7, 8});
    entries[0].SetReadOnly();
    const auto  canAdopt = entries.capacity() - entries.size() <= entries.size();
    auto*       source   = entries.data();
    const auto* original = source->GetBuffer()->data();
    auto        owner    = Value::TakeArray(std::move(entries));
    if (canAdopt) {
        owner            = std::move(*source);
        const auto bytes = owner.GetBuffer();
        Require(
            bytes && bytes->data() == original && bytes->size() == 9 && (*bytes)[1] == 5 &&
                owner.IsReadOnly(),
            "Move assignment invalidated the element before taking ownership");
    }
}

#ifdef XOS_VAL_TEST_EXCEPTIONS
/**
 * @brief Inject one allocation failure and restore the allocator before checking state.
 * @tparam Operation Callable that attempts an allocating Val operation.
 * @param operation Operation under test.
 * @return True when the operation reported an allocation failure.
 */
template <class Operation>
bool FailAllocation(Operation operation) {
    budget.store(0);
    try {
        operation();
    } catch (const std::bad_alloc&) {
        budget.store((std::numeric_limits<std::size_t>::max)());
        return true;
    }
    budget.store((std::numeric_limits<std::size_t>::max)());
    return false;
}

/**
 * @brief Exercise strong exception safety during borrowed-key and shared-array growth.
 */
void TestGrowthRollback() {
    auto        object   = Value::Object({
        {"source",                                      "key"},
        {  "data", Value::Buffer({1, 2, 3, 4, 5, 6, 7, 8, 9})}
    });
    const auto  key      = *object["source"]->GetString();
    const auto* bytes    = object["data"]->GetBuffer()->data();
    const auto  baseline = outstanding.load();
    Require(
        FailAllocation([&] { static_cast<void>(object.Set(key, 1)); }) &&
            outstanding.load() == baseline && object.GetMembers().size() == 2 && !object["key"] &&
            object["source"]->GetString() == "key" && object["data"]->GetBuffer()->data() == bytes,
        "Failed object growth changed a borrowed key or an owned buffer");
    Require(
        object.Set(key, 1) && object["key"]->As<int>() == 1 &&
            object["data"]->GetBuffer()->data() == bytes,
        "Object could not retry a failed insertion");

    auto       array         = Value::Array({1, 2, 3});
    const auto snapshot      = array;
    const auto arrayBaseline = outstanding.load();
    Require(
        FailAllocation([&] { static_cast<void>(array.Append(4)); }) &&
            outstanding.load() == arrayBaseline &&
            array.GetArray().data() == snapshot.GetArray().data() && !array[3],
        "Failed shared array growth affected its snapshot");
    Require(
        array.Append(4) && array[3]->As<int>() == 4 && !snapshot[3],
        "Array could not retry a failed append independently");
}

/**
 * @brief Fail each allocation made by a clone that exceeds its inline traversal stack.
 */
void TestDeepFailureSweep() {
    constexpr std::size_t depth = 55;
    Value                 root  = Value::Buffer({1, 2, 3, 4, 5, 6, 7, 8, 9});
    for (std::size_t level = 0; level < depth; ++level) {
        root = level % 2 == 0 ? Value::Array({
                                    root
        })
                              : Value::Object({{"next", root}});
    }
    const auto live   = outstanding.load();
    const auto before = allocations.load();
    static_cast<void>(root.Clone());
    const auto total = allocations.load() - before;
    Require(
        total > depth + 1 && outstanding.load() == live,
        "Clone failure sweep did not exercise auxiliary traversal storage");
    for (std::size_t failure = 0; failure < total; ++failure) {
        bool failed = false;
        budget.store(failure);
        try {
            static_cast<void>(root.Clone());
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        budget.store((std::numeric_limits<std::size_t>::max)());
        Require(failed && outstanding.load() == live, "Partial deep clone leaked an allocation");
    }
    const Value* leaf = &root;
    for (std::size_t level = depth; level > 0; --level) {
        leaf = level % 2 == 1 ? leaf->At(0) : leaf->Find("next");
        Require(leaf, "A failed clone changed the source tree");
    }
    Require(leaf->GetBuffer()->back() == 9, "A failed clone changed the source buffer");
}

#endif

/**
 * @brief Sweep codec allocation failures, including the ownership header of a received buffer.
 */
void TestDecodeRollback() {
    using XOS::Val::CodecError;
    constexpr auto unlimited = (std::numeric_limits<std::size_t>::max)();
    const auto     data      = Value::Buffer({1, 2, 3, 4, 5, 6, 7, 8, 9});
    const auto     record    = Value::Object({
        {"value",    7},
        { "data", data},
    });
    const auto     object    = Value::Object({
        {    "data",                                                data},
        {  "number",                                                  42},
        {    "flag",                                                true},
        {    "null",                                                  {}},
        {"children", Value::Array({record, "long text owned by decode"})},
    });
    CodecError     error     = CodecError::NONE;
    const auto     original  = outstanding.load();
    fallibleBudget.store(0);
    const auto failedEncode = XOS::Val::Serialize(object, &error);
    fallibleBudget.store(unlimited);
    Require(
        !failedEncode && error == CodecError::OUT_OF_MEMORY && outstanding.load() == original,
        "Failed encode did not report allocation failure cleanly");

    const auto encoded = XOS::Val::Serialize(object, &error);
    Require(
        encoded && error == CodecError::NONE, "Encode did not recover after allocation failure");
    const auto                bytes = encoded->Bytes();
    std::vector<std::uint8_t> wire(bytes.begin(), bytes.end());
    const auto                baseline = outstanding.load();
    wire.pop_back();
    Require(
        !XOS::Val::DeserializeOwned(std::move(wire), &error) &&
            error == CodecError::INVALID_FRAME && wire.size() + 1 == bytes.size() &&
            outstanding.load() == baseline,
        "Malformed frame leaked a partially decoded tree or consumed its input");
    wire.push_back(bytes.back());
    const auto before = allocations.load();
    Require(
        XOS::Val::Deserialize(wire).has_value(), "Allocation sweep could not decode its sample");
    const auto total = allocations.load() - before;
    Require(
        total > 3 && outstanding.load() == baseline, "Allocation sweep missed decoded payloads");
    for (std::size_t failure = 0; failure < total; ++failure) {
        fallibleBudget.store(failure);
        auto decoded = XOS::Val::DeserializeOwned(std::move(wire), &error);
        fallibleBudget.store(unlimited);
        Require(
            !decoded && error == CodecError::OUT_OF_MEMORY && std::ranges::equal(bytes, wire) &&
                outstanding.load() == baseline,
            "Failed decode leaked an allocation, consumed its frame, or lost its error");
    }
    Require(
        XOS::Val::DeserializeOwned(std::move(wire), &error) && wire.empty() &&
            error == CodecError::NONE,
        "Decode did not recover after allocation failure");

    const auto binaryFrame = XOS::Val::Serialize(data);
    Require(binaryFrame.has_value(), "Could not encode binary fixture");
    const auto                binaryBytes = binaryFrame->Bytes();
    std::vector<std::uint8_t> binary(binaryBytes.begin(), binaryBytes.end());
    const auto*               address        = binary.data();
    const auto                binaryBaseline = outstanding.load();
    fallibleBudget.store(0);
    const auto failedAdoption = XOS::Val::DeserializeOwned(std::move(binary), &error);
    fallibleBudget.store(unlimited);
    Require(
        !failedAdoption && error == CodecError::OUT_OF_MEMORY && binary.data() == address &&
            std::ranges::equal(binary, binaryBytes) && outstanding.load() == binaryBaseline,
        "A failed buffer adoption consumed its frame or leaked an allocation");

    std::array<std::uint8_t, 16> storage{};
    fallibleBudget.store(0);
    const auto size = XOS::Val::SerializeInto(Value(42), storage, &error);
    Require(size && error == CodecError::NONE, "Preallocated encoding attempted to allocate");
    const auto scalar = XOS::Val::Deserialize(std::span(storage).first(*size), &error);
    fallibleBudget.store(unlimited);
    Require(
        scalar && scalar->As<int>() == 42 && error == CodecError::NONE,
        "Scalar decoding attempted to allocate");
}

}  // namespace

/**
 * @brief Run all value tests and allocation checks.
 * @return Zero when all checks pass.
 */
int main() {
    static_assert(noexcept(XOS::Val::IsCurrentSystemSupported()));
    Require(
        XOS::Val::IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED,
        "Val support query disagrees with the portable implementation");
    TestConversions();
    TestAllocationBudgets();
    TestOwnedText();
    TestBuffers();
    TestObjects();
    TestOwnedObject();
    TestWideObjectKeys();
    TestCloneAndRelease();
    TestKeyedEdits();
    TestArrayGrowth();
    TestObjectGrowth();
    TestOwnedArray();
    TestMoveFromOwnedElement();
#ifdef XOS_VAL_TEST_EXCEPTIONS
    TestGrowthRollback();
    TestDeepFailureSweep();
#endif
    TestDecodeRollback();
#if defined(__STDCPP_THREADS__) && (!defined(__wasm__) || defined(__wasm_atomics__))
    TestConcurrentHandoff();
#endif
    XOS::Val::Test::RunValueStress();
    XOS::Val::Test::RunCodecTests();
    std::puts("val tests passed");
    return 0;
}
