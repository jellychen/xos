/**
 * @file tests.cc
 * @brief Exercises component identity, lifetime, registration and service construction.
 */

#include "counter-object.h"
#include "plain-counter.h"
#include "reordered-counter.h"
#include "components/xcom/loader.h"
#include "components/xcom/registry.h"
#include "components/xcom/registry-sync.h"
#include "components/xcom/status.h"
#include "components/xcom/system-support.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

#if !XCOM_SINGLE_THREADED
#include <array>
#include <barrier>
#include <latch>
#include <thread>
#endif

/**
 * @brief Obtain the module descriptor size as seen by the C compiler.
 * @return Descriptor size in bytes.
 */
extern "C" uint32_t XCOM_CALL XcomCModuleSize();

/**
 * @brief Read a counter through the generated C interface.
 * @param value Borrowed counter interface.
 * @return Current counter value.
 */
extern "C" uint32_t XCOM_CALL XcomCReadCounter(const XComInterface* value);

XCOM_DECLARE_MODULE(XcomLinkedCounter);

namespace XOS::Xcom::Test {

namespace {

/**
 * @brief Names an interface absent from the test component.
 */
struct Missing {
    /**
     * @brief Table type used only to form an empty typed handle.
     */
    using VTable = XComInterfaceOps;

    /**
     * @brief UUID distinct from all provided interfaces.
     */
    static constexpr Id id_ = MakeId("fa282ab5-710b-46c6-bf1a-19c934835c04");
};

/**
 * @brief Model an outdated generated view with the correct public IID and a different ABI.
 */
class StaleCounter final {
public:

    /**
     * @brief Nominal type of the requested interface.
     */
    using VTable = Counter::VTable;

    /**
     * @brief Public IID retained by a caller using the outdated declaration.
     */
    static constexpr Id id_ = Counter::id_;

    /**
     * @brief Mismatched layout without corresponding method descriptors.
     */
    static constexpr Id signature_ = MakeId("64891dd7-95b3-552c-86cd-47e47cd77682");
};

/**
 * @brief Abort with a diagnostic when a test expectation fails.
 * @param ok Whether the operation produced the expected result.
 * @param message Diagnostic describing the expectation.
 */
void Check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

/**
 * @brief Compare canonical interface identity from two different views.
 * @tparam Left First interface tag.
 * @tparam Right Second interface tag.
 * @param left First owning view.
 * @param right Second owning view.
 * @return True if both views refer to the same live component.
 */
template <class Left, class Right>
[[nodiscard]] bool SameObject(const XComPtr<Left>& left, const XComPtr<Right>& right) {
    const auto leftBase  = left.template As<Supports>();
    const auto rightBase = right.template As<Supports>();
    return leftBase && rightBase && leftBase.Borrow().object_ == rightBase.Borrow().object_ &&
           leftBase.Borrow().ops_ == rightBase.Borrow().ops_;
}

/**
 * @brief Verify generated factories, typed calls, querying and final object destruction.
 */
void TestReferences() {
    Registry registry;
    Check(registry.RegisterModule(kCounterDescriptor) == XCOM_OK, "register static counter");

    XComPtr<Counter> counter;
    Check(registry.CreateInstance(kCounterClass, counter) == XCOM_OK, "create by class ID");
    Check(CounterObject::live_.load() == 1 && counter->Add(5) == 5, "generated named method");

    auto reader = counter.As<CounterReader>();
    Check(reader && reader.Call<&CounterReader::VTable::read_>() == 5, "query sibling interface");
    Check(SameObject(counter, reader), "identity across interfaces");
    Check(reader.QueryInterface(reader) == XCOM_OK && reader, "query may alias its output");

    XComPtr<Missing> missing;
    Check(reader.QueryInterface(missing) == XCOM_NO_INTERFACE && !missing, "unknown interface");
    auto second = registry.CreateInstance<Counter>(kCounterAliases[0]);
    Check(second && !SameObject(counter, second), "create by alias yields a new object");

    auto owner = counter;
    auto moved = std::move(owner);
    Check(!owner && moved && SameObject(moved, reader), "moving transfers one reference");
    Check(
        registry.CreateInstance("@xos.test/missing;1", second) == XCOM_NOT_FOUND && !second,
        "failed creation replaces the old output");
    counter.Reset();
    reader.Reset();
    Check(CounterObject::live_.load() == 1 && moved->Read() == 5, "copy retains its referent");
    moved.Reset();
    Check(CounterObject::live_.load() == 0, "last release destroys the object");
}

/**
 * @brief Verify nonthrowing copy and move assignment, including aliasing and replacement.
 */
void TestPointerAssignment() {
    using Pointer = XComPtr<Counter>;
    static_assert(std::is_nothrow_copy_constructible_v<Pointer>);
    static_assert(std::is_nothrow_copy_assignable_v<Pointer>);
    static_assert(std::is_nothrow_move_constructible_v<Pointer>);
    static_assert(std::is_nothrow_move_assignable_v<Pointer>);

    /*
     * Copying over a different object must release the previous last reference.
     */
    auto source = Make<CounterObject>(7);
    auto target = Make<CounterObject>(9);
    Check(
        &(target = source) == &target && source && SameObject(source, target) &&
            CounterObject::live_ == 1,
        "copy assignment retains the source and replaces the old owner");
    const auto& alias = target;
    target            = alias;
    auto& movable     = target;
    target            = std::move(movable);
    Check(target && target->Read() == 7, "self-copy and self-move preserve ownership");
    source = nullptr;
    Check(target && target->Read() == 7, "copy assignment holds an independent reference");

    /*
     * Transfer the last reference, then transfer between owners of the same component.
     */
    auto moved = Make<CounterObject>(11);
    Check(
        &(moved = std::move(target)) == &moved && !target && moved && moved->Read() == 7 &&
            CounterObject::live_ == 1,
        "move assignment empties its source and releases the old destination");
    target = moved;
    moved  = std::move(target);
    Check(!target && moved && moved->Read() == 7, "move between owners of the same object");
    moved = std::move(target);
    Check(!moved && CounterObject::live_ == 0, "moving an empty pointer clears the destination");
}

/**
 * @brief Reject incompatible views before exposing any user-defined function pointers.
 */
void TestSignatureVerification() {
    static_assert(Counter::signature_ != Counter::id_);
    Registry registry;
    Check(registry.RegisterModule(kCounterDescriptor) == XCOM_OK, "register checked counter");

    /*
     * Creation and queries both own references that must be released on mismatch.
     */
    XComPtr<StaleCounter> stale;
    Check(
        registry.CreateInstance(kCounterClass, stale) == XCOM_ABI_MISMATCH && !stale &&
            CounterObject::live_ == 0,
        "factory rejects an outdated signature without leaking the component");
    auto counter = registry.CreateInstance<Counter>(kCounterClass);
    Check(
        counter && counter.QueryInterface(stale) == XCOM_ABI_MISMATCH && !stale &&
            !counter.As<StaleCounter>() && counter->Add(3) == 3,
        "a rejected query never invalidates the original owner");
    Check(
        registry.GetService(kCounterClass, stale) == XCOM_ABI_MISMATCH && !stale,
        "services check the requested interface before publication");
    auto service = registry.GetService<ReorderedCounter>(kCounterClass);
    auto same    = registry.GetService<Counter>(kCounterClass);
    Check(
        service && same && service->Add(5) == 5 && same->Read() == 5,
        "a linked service can be requested in either method order");
    service.Reset();
    same.Reset();
    counter.Reset();
    registry.Shutdown();
    Check(CounterObject::live_ == 0, "release all successful and rejected references");
}

/**
 * @brief Verify typed IID/CID retrieval, text round trips and alias-to-CID lookups.
 */
void TestIds() {
    static_assert(GetIid<Counter>() == MakeId("9fcc2d0e-22a6-49fb-b85d-2af78e549829"));
    static_assert(GetCid<CounterObject>() == kCounterClass);
    static_assert(MakeId("00000000-0000-0000-0000-0000000000ff") < kCounterClass);

    /*
     * Every byte participates in equality and lexicographic ordering, including the high bit.
     */
    for (std::size_t index = 0; index < sizeof(Id::bytes_); ++index) {
        Id lower            = kCounterClass;
        Id upper            = kCounterClass;
        lower.bytes_[index] = 0x7f;
        upper.bytes_[index] = 0x80;
        Check(
            lower != upper && lower < upper && upper > lower, "UUID ordering uses unsigned bytes");
    }
    const auto text = FormatId(kCounterClass);
    Check(ParseId(text.data()) == kCounterClass, "UUID round trips as canonical text");
    Check(
        ParseId("36CD1802-57E0-45DD-A05D-DA7F1E2A46B4") == kCounterClass,
        "runtime parser accepts uppercase hexadecimal");
    Check(
        !ParseId("36cd1802-57e0-45dd-a05d-da7f1e2a46bZ") &&
            !ParseId("36cd1802-57e0-45dd-a05d-da7-1e2a46b4"),
        "reject malformed UUID");

    Registry registry;
    Id       id{};
    Check(
        registry.RegisterModule(kCounterDescriptor) == XCOM_OK &&
            registry.GetClassId(kCounterAliases[1], id) == XCOM_OK && id == kCounterClass,
        "resolve a class UUID without constructing an instance");
    Check(
        registry.GetClassId("@xos.test/missing;1", id) == XCOM_NOT_FOUND && id == Id{},
        "clear CID for an unregistered alias");
}

/**
 * @brief Exercise regular C++ construction and registered activation on the same interface.
 */
void TestCppConstruction() {
    using AdaptedCounter = Component<PlainCounter, Counter>;
    static_assert(std::is_final_v<PlainCounter>);

    auto native = Make<CounterObject>(9);
    Check(
        native && native->Add(1) == 10, "forward an argument to an existing Implements component");
    const auto nativeReader = native.As<CounterReader>();
    Check(SameObject(native, nativeReader), "direct construction keeps native interface identity");

    auto       initial = std::make_unique<uint32_t>(41);
    const auto counter = Make<PlainCounter, Counter>(std::move(initial));
    Check(
        !initial && counter && counter->Add(1) == 42,
        "adapt a final class with a move-only constructor");
    Check(
        SameObject(counter, counter.As<Supports>()), "adapted object uses the same XCOM identity");

#if XCOM_HAS_CXX_EXCEPTIONS
    bool propagated = false;
    try {
        static_cast<void>(Make<AdaptedCounter>("invalid counter"));
    } catch (const std::invalid_argument& error) {
        propagated = std::string_view(error.what()) == "invalid counter";
    }
    Check(propagated, "local C++ construction propagates the original exception");
#endif

    constexpr XComClass kClasses[]{
        MakeClass<PlainCounter, Counter>(kCounterClass, kCounterAliases)};
    static_assert(kClasses[0].create_ == MakeClass<AdaptedCounter>(kCounterClass).create_);
    Registry registry;
    Check(
        registry.RegisterModule(MakeModule(kCounterModule, kClasses)) == XCOM_OK,
        "register the same ordinary class as a plugin component");
    const auto registered = registry.CreateInstance<Counter>(kCounterAliases[0]);
    Check(registered && registered->Add(2) == 2, "registered adapter has the same typed API");

    XComPtr<Counter> owner = nullptr;
    Check(owner == nullptr && nullptr == owner, "compare an empty owner with nullptr");
    owner = counter;
    Check(owner != nullptr && nullptr != owner, "compare a live owner with nullptr");
    owner = nullptr;
    Check(!owner && counter->Read() == 42, "nullptr releases only the assigned reference");
}

/**
 * @brief Verify slot replacement, null handling and independently owned snapshots.
 */
void TestAtomicSlot() {
    Registry registry;
    Check(registry.RegisterModule(kCounterDescriptor) == XCOM_OK, "register atomic slot fixture");
    AtomicXComPtr slot(registry.CreateInstance<Counter>(kCounterClass));
    auto          first = slot.Load();
    Check(first && first->Add(13) == 13, "load the initial owner from the shared slot");

    auto second = registry.CreateInstance<Counter>(kCounterClass);
    auto prior  = slot.Exchange(second);
    Check(
        SameObject(prior, first) && SameObject(slot.Load(), second),
        "exchange returns prior slot owner");
    slot.Reset();
    Check(!slot.Load() && prior->Read() == 13 && second->Read() == 0, "snapshots survive a reset");
    Check(!slot.Exchange({}), "exchanging an empty slot returns empty");
}

/**
 * @brief Check registration rollback and unregister behavior for cached and live objects.
 */
void TestRegistration() {
    constexpr auto    kOtherClass  = MakeId("8e4682b3-065f-4c79-bf03-46625096f73d");
    constexpr auto    kOtherModule = MakeId("9d8002df-9e22-4a0c-8838-7ecdb35c4d30");
    constexpr auto    kExtraClass  = MakeId("b8435601-ec64-42be-ad47-d64437383e4c");
    const std::string alias        = "@xos.test/copied;1";
    const char*       names[]{alias.c_str()};
    const char*       collision[]{kCounterAliases[1]};
    const XComClass   conflict[]{
        MakeClass<CounterObject>(kOtherClass, names),
        MakeClass<CounterObject>(kExtraClass, collision)};

    Registry registry;
    auto     oversized = kCounterDescriptor;
    ++oversized.size_;
    Check(registry.RegisterModule(oversized) == XCOM_ABI_MISMATCH, "reject ABI mismatch");
    auto shortHeader  = kCounterDescriptor;
    shortHeader.size_ = 0;
    Check(registry.RegisterModule(shortHeader) == XCOM_ABI_MISMATCH, "reject truncated descriptor");
    Check(registry.RegisterModule(kCounterDescriptor) == XCOM_OK, "register first module");
    Check(
        registry.RegisterModule(kCounterDescriptor) == XCOM_ALREADY_REGISTERED, "duplicate module");
    Check(
        registry.RegisterModule(MakeModule(kOtherModule, conflict)) == XCOM_ALREADY_REGISTERED,
        "reject contract collision");

    XComPtr<Counter> result;
    Check(registry.CreateInstance(kOtherClass, result) == XCOM_NOT_FOUND, "rollback entire module");
    Check(
        registry.RegisterModule(MakeModule(kOtherModule, std::span(conflict, 1))) == XCOM_OK,
        "retry with nonconflicting classes");
    Check(
        registry.CreateInstance(Detail::SingleClass{}, result) == XCOM_AMBIGUOUS_CLASS && !result,
        "implicit selection rejects multiple classes before calling a factory");
    names[0] = nullptr;
    Check(registry.CreateInstance(alias, result) == XCOM_OK, "alias storage belongs to registry");

    XComPtr<Counter>       byClass;
    XComPtr<CounterReader> byAlias;
    Check(
        registry.GetService(kCounterClass, byClass) == XCOM_OK &&
            registry.GetService(kCounterAliases[1], byAlias) == XCOM_OK &&
            SameObject(byClass, byAlias),
        "one service across class and aliases");
    Check(
        registry.UnregisterModule(kCounterModule) == XCOM_OK &&
            registry.GetService(kCounterClass, result) == XCOM_NOT_FOUND && byClass->Add(3) == 3,
        "unregister retains existing service interfaces");
    Check(
        registry.RegisterModule(kCounterDescriptor) == XCOM_OK &&
            registry.GetService(kCounterClass, result) == XCOM_OK && !SameObject(result, byClass),
        "reregistration creates a new service lifetime");
    registry.Shutdown();
    Check(
        registry.GetService(kCounterClass, result) == XCOM_SHUTDOWN,
        "reject lookup after shutdown");
    Check(
        registry.RegisterModule(kCounterDescriptor) == XCOM_SHUTDOWN &&
            byAlias.Call<&CounterReader::VTable::read_>() == 3,
        "live object survives shutdown");
}

#if !XCOM_SINGLE_THREADED

/**
 * @brief Component with ordinary mutable state guarded by the generated dispatch.
 */
class SynchronizedCounter final
    : public SynchronizedImplements<SynchronizedCounter, Counter, CounterReader> {
public:

    /**
     * @brief Exercise reentry into the slot when the published owner is retired.
     */
    ~SynchronizedCounter() {
        if (observed_slot_) {
            Check(!observed_slot_->Load(), "component destruction can reread the cleared slot");
        }
    }

    /**
     * @brief Mutate state under the interface dispatch lock.
     * @param amount Increment, or zero to exercise a reentrant bound read.
     * @return Updated value.
     */
    [[nodiscard]] uint32_t Add(uint32_t amount) noexcept {
        if (amount == 0) {
            return Bind<&SynchronizedCounter::Read>(this);
        }
        const auto next = value_ + amount;
        std::this_thread::yield();
        value_ = next;
        return value_;
    }

    /**
     * @brief Read state protected by the same lock as the writer interface.
     * @return Current value.
     */
    [[nodiscard]] uint32_t Read() const noexcept {
        return value_;
    }

    /**
     * @brief Optional borrowed slot used by a single-threaded destruction callback test.
     */
    static inline AtomicXComPtr<Counter>* observed_slot_ = nullptr;

private:

    /**
     * @brief Plain mutable state accessed through both generated interfaces.
     */
    uint32_t value_ = 0;
};

/**
 * @brief Exercise non-atomic component fields through concurrently accessed interfaces.
 */
void TestSynchronizedMethods() {
    constexpr auto        kModule = MakeId("578e6195-2e31-4a82-95cf-a8d8f7061063");
    constexpr XComClass   kClasses[]{MakeClass<SynchronizedCounter>(kCounterClass)};
    constexpr std::size_t kWorkers = 6;
    constexpr uint32_t    kCalls   = 500;
    Registry              registry;
    Check(
        registry.RegisterModule(MakeModule(kModule, kClasses)) == XCOM_OK,
        "register locked counter");

    AtomicXComPtr                     slot(registry.CreateInstance<Counter>(kCounterClass));
    std::array<std::thread, kWorkers> workers;
    for (auto& worker : workers) {
        worker = std::thread([&] {
            const auto counter = slot.Load();
            const auto reader  = counter.As<CounterReader>();
            Check(counter && reader, "acquire both locked interfaces");
            for (uint32_t call = 0; call < kCalls; ++call) {
                static_cast<void>(counter->Add(1));
                Check(
                    reader.Call<&CounterReader::VTable::read_>() >= call + 1,
                    "both interfaces share the same object lock");
            }
        });
    }
    for (auto& worker : workers) {
        worker.join();
    }
    Check(slot.Load()->Add(0) == kWorkers * kCalls, "serialized updates and same-thread reentry");

    // The slot releases the last reference after its publication operation completes.
    SynchronizedCounter::observed_slot_ = &slot;
    slot.Reset();
    SynchronizedCounter::observed_slot_ = nullptr;
}

/**
 * @brief Stress racing publishers and readers while registrations and old objects retire.
 */
void TestAtomicPublication() {
    constexpr std::size_t  kReaders = 6;
    constexpr std::size_t  kWriters = 2;
    constexpr uint32_t     kWrites  = 1000;
    Registry               registry;
    AtomicXComPtr<Counter> slot;
    Check(
        registry.RegisterModule(kCounterDescriptor) == XCOM_OK, "register concurrent slot fixture");

    std::barrier                      start(static_cast<std::ptrdiff_t>(kReaders + kWriters));
    std::atomic<std::size_t>          activeWriters{kWriters};
    std::array<std::thread, kReaders> readers;
    std::array<std::thread, kWriters> writers;
    for (auto& reader : readers) {
        reader = std::thread([&] {
            start.arrive_and_wait();
            while (activeWriters.load(std::memory_order_acquire) != 0) {
                if (const auto value = slot.Load()) {
                    Check(
                        value->Read() > 0 && value.As<CounterReader>(),
                        "published state and interface survive concurrent replacement");
                }
            }
        });
    }
    for (auto& writer : writers) {
        writer = std::thread([&] {
            start.arrive_and_wait();
            for (uint32_t index = 1; index <= kWrites; ++index) {
                auto value = registry.CreateInstance<Counter>(kCounterClass);
                Check(value && value->Add(index) == index, "initialize the next publication");
                slot.Store(std::move(value));
                if (index % 3 == 0) {
                    slot.Reset();
                }
            }
            activeWriters.fetch_sub(1, std::memory_order_release);
        });
    }
    for (auto& writer : writers) {
        writer.join();
    }
    Check(registry.UnregisterModule(kCounterModule) == XCOM_OK, "retire the publication module");
    for (auto& reader : readers) {
        reader.join();
    }
    slot.Reset();
    Check(CounterObject::live_.load() == 0, "all retired publications have been released");
}

/**
 * @brief Exercise concurrent first access and repeated owner changes on a shared service.
 */
void TestConcurrency() {
    constexpr std::size_t kWorkers    = 12;
    constexpr uint32_t    kIterations = 2000;
    Registry              registry;
    Check(registry.RegisterModule(kCounterDescriptor) == XCOM_OK, "register concurrent service");

    // Release all callers together so they contend for the first construction.
    std::barrier                           start(static_cast<std::ptrdiff_t>(kWorkers));
    std::array<std::thread, kWorkers>      threads;
    std::array<XComPtr<Counter>, kWorkers> services;
    for (std::size_t index = 0; index < kWorkers; ++index) {
        threads[index] = std::thread([&, index] {
            start.arrive_and_wait();
            Check(
                registry.GetService(kCounterAliases[0], services[index]) == XCOM_OK,
                "construct a single shared service");
            for (uint32_t step = 0; step < kIterations; ++step) {
                const auto copy    = services[index];
                const auto sibling = copy.As<CounterReader>();
                Check(static_cast<bool>(sibling), "query under concurrent reference churn");
                static_cast<void>(copy->Add(1));
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    for (const auto& service : services) {
        Check(SameObject(service, services[0]), "all concurrent callers see the same service");
    }
    Check(
        CounterObject::live_.load() == 1 && services[0]->Read() == kWorkers * kIterations,
        "one live object across concurrent lookups and releases");
}

/**
 * @brief IDs of two services whose initial constructors depend on each other.
 */
constexpr Id kCycleClasses[]{
    MakeId("1e19933f-25c9-42c5-b175-3b2ee5d39b9f"),
    MakeId("3108ec6b-459d-480d-9675-535b41d5a782")};

/**
 * @brief Borrowed test context assigned before either constructor starts.
 */
Registry* cycleRegistries[2]{};

/**
 * @brief Synchronizes the first attempt of each cyclic factory.
 */
std::barrier<>* cycleGate = nullptr;

/**
 * @brief Factory attempt counts so that retrying a failed construction does not block the test.
 */
std::array<std::atomic<unsigned>, 2> cycleAttempts{};

/**
 * @brief Request the other service while the current service remains under construction.
 * @tparam Index Index of the service being created.
 * @param id Requested interface.
 * @param result Receives an interface on success.
 * @return XCOM_SERVICE_CYCLE if waiting on the other service would deadlock.
 */
template <std::size_t Index>
XComStatus XCOM_CALL CreateCyclic(const Id* id, XComInterface* result) noexcept {
    if (cycleAttempts[Index].fetch_add(1) == 0) {
        cycleGate->arrive_and_wait();
    }
    XComPtr<>  dependency;
    const auto status =
        cycleRegistries[1 - Index]->GetService(kCycleClasses[1 - Index], dependency);
    return status == XCOM_OK ? CounterObject::Create(id, result) : status;
}

/**
 * @brief Detect a cross-thread service cycle and recover after both factories fail.
 */
void TestServiceCycle(bool separateRegistries) {
    constexpr auto      kModule = MakeId("670d28f2-9eeb-4bbd-a061-bfd53a1ca883");
    constexpr XComClass kClasses[]{
        {kCycleClasses[0], 0, nullptr, &CreateCyclic<0>},
        {kCycleClasses[1], 0, nullptr, &CreateCyclic<1>}
    };
    Registry     firstRegistry;
    Registry     secondRegistry;
    std::barrier start(2);
    cycleRegistries[0] = &firstRegistry;
    cycleRegistries[1] = separateRegistries ? &secondRegistry : &firstRegistry;
    cycleGate          = &start;
    cycleAttempts[0].store(0);
    cycleAttempts[1].store(0);
    if (separateRegistries) {
        Check(
            firstRegistry.RegisterModule(MakeModule(kModule, std::span(kClasses, 1))) == XCOM_OK,
            "register first half of the cycle");
        Check(
            secondRegistry.RegisterModule(MakeModule(kModule, std::span(kClasses + 1, 1))) ==
                XCOM_OK,
            "register second half of the cycle");
    } else {
        Check(
            firstRegistry.RegisterModule(MakeModule(kModule, kClasses)) == XCOM_OK,
            "register cycle");
    }
    std::thread first([&] {
        XComPtr<> service;
        Check(
            cycleRegistries[0]->GetService(kCycleClasses[0], service) == XCOM_SERVICE_CYCLE,
            "cycle fails the first request");
    });
    std::thread second([&] {
        XComPtr<> service;
        Check(
            cycleRegistries[1]->GetService(kCycleClasses[1], service) == XCOM_SERVICE_CYCLE,
            "cycle fails the second request");
    });
    first.join();
    second.join();
    cycleRegistries[0] = nullptr;
    cycleRegistries[1] = nullptr;
    cycleGate          = nullptr;
    Check(firstRegistry.UnregisterModule(kModule) == XCOM_OK, "retire a failed service");
}

/**
 * @brief Signals that a factory has been acquired and then holds it until removal finishes.
 */
std::latch activationStarted(1);

/**
 * @brief Allows the acquired factory to run after its registration has been removed.
 */
std::latch activationContinues(1);

/**
 * @brief Block construction until the test retires the registration.
 * @param id Requested interface.
 * @param result Receives the newly created component.
 * @return Result of the generated class factory.
 */
XComStatus XCOM_CALL CreateParked(const Id* id, XComInterface* result) noexcept {
    activationStarted.count_down();
    activationContinues.wait();
    return CounterObject::Create(id, result);
}

/**
 * @brief Verify that unregister can finish while an acquired factory is still running.
 */
void TestConcurrentRemoval() {
    constexpr auto      kModule = MakeId("ca4d0914-93db-4b08-9b2f-678f635369c1");
    constexpr XComClass kClasses[]{
        {kCounterClass, 0, nullptr, &CreateParked}
    };
    Registry registry;
    Check(
        registry.RegisterModule(MakeModule(kModule, kClasses)) == XCOM_OK,
        "register the controlled factory");
    XComPtr<Counter> held;
    std::thread      caller([&] {
        Check(
            registry.CreateInstance(kCounterClass, held) == XCOM_OK,
            "the already acquired activation completes after removal");
    });
    activationStarted.wait();
    Check(
        registry.UnregisterModule(kModule) == XCOM_OK &&
            !registry.CreateInstance<Counter>(kCounterClass),
        "remove a registration while its factory is running");
    activationContinues.count_down();
    caller.join();
    Check(held && held->Add(9) == 9, "in-flight object remains usable after removal");
}

#endif

/**
 * @brief Verify failed loads return a capability error only when the backend is absent.
 */
void TestLoaderSupport() {
    /*
     * A named entry works even on backends that cannot enumerate exports.
     */
    const bool native = Registry::SupportsDynamicLoading();
    Check(Loader::IsSupported() == native, "both plugin APIs use the same backend");
#ifdef XCOM_EXPECT_LOADER
    Check(native == (XCOM_EXPECT_LOADER != 0), "loader capabilities match the target");
#endif
    const auto expected = native ? SystemSupport::SUPPORTED : SystemSupport::PARTIALLY_SUPPORTED;
    Check(IsCurrentSystemSupported() == expected, "component support includes linked modules");
    Check(
        std::string_view(StatusName(XCOM_UNSUPPORTED)) == "XCOM_UNSUPPORTED",
        "unsupported has a stable ABI name");

    /*
     * Preserve separate status codes for a bad path and a missing loader implementation.
     */
    Registry    registry;
    Id          module     = kCounterModule;
    std::string diagnostic = "old diagnostic";
    const auto  error      = native ? XCOM_LOAD_FAILED : XCOM_UNSUPPORTED;
    Loader      loader;
    Check(
        loader.Load({}, &diagnostic) == error && !loader.IsLoaded() && !loader.GetModuleEntry() &&
            !loader.GetFactory(kCounterClass) && loader.GetModuleId() == Id{} &&
            !diagnostic.empty() && diagnostic != "old diagnostic",
        "the single-module loader rejects an unavailable image without publishing it");
    loader.Unload();

    /*
     * Empty lookups must clear previous outputs on both native and linked-only targets.
     */
    std::vector<ClassInfo> classes(1);
    XComPtr<Counter>       instance;
    const auto             lookup = native ? XCOM_NOT_FOUND : XCOM_UNSUPPORTED;
    Check(
        Load({}, instance, &diagnostic) == error && !instance && !diagnostic.empty() &&
            !Load<Counter>({}) && loader.CreateInstance(instance) == lookup &&
            !loader.CreateInstance<Counter>() && !loader.GetFactory(),
        "direct and implicit activation preserve unavailable loader errors");
    Check(
        loader.GetClasses(classes) == lookup && classes.empty() &&
            loader.CreateInstance(kCounterClass, instance) == lookup && !instance,
        "detached lookups distinguish unsupported from not found");
    diagnostic = "old diagnostic";
    Check(
        registry.LoadModule({}, module, &diagnostic) == error && module == Id{} &&
            !diagnostic.empty() && diagnostic != "old diagnostic",
        "failed load clears output and reports its cause");
    Check(
        registry.LoadModule("missing-xcom-module-482d0827", module) == error,
        "missing image and missing loader are distinct");
    Check(
        registry.RegisterModule(XcomLinkedCounter, module) == XCOM_OK && module == kCounterModule,
        "unavailable image does not affect linked registration");
    registry.Shutdown();
    Check(
        registry.LoadModule({}, module, &diagnostic) == XCOM_SHUTDOWN && module == Id{} &&
            diagnostic.empty(),
        "shutdown takes precedence and clears stale output");
}

/**
 * @brief Model a plugin that fails to provide a descriptor with the native calling convention.
 * @return Null to indicate the failure.
 */
const XComModule* XCOM_CALL NullModule() noexcept {
    return nullptr;
}

/**
 * @brief Check the same plugin entry contract when the image is linked into the executable.
 */
void TestLinkedModule() {
    Registry registry;
    Id       module = kCounterModule;
    Check(
        registry.RegisterModule(nullptr, module) == XCOM_INVALID_ARGUMENT && module == Id{},
        "reject missing plugin entry");
    Check(XcomLinkedCounter()->id_ == kCounterModule, "read the linked descriptor");
    Check(
        registry.RegisterModule(NullModule, module) == XCOM_ABI_MISMATCH && module == Id{},
        "reject unsupported linked plugin ABI");
    Check(
        registry.RegisterModule(XcomLinkedCounter, module) == XCOM_OK && module == kCounterModule,
        "register linked plugin");
    Id duplicate = module;
    Check(
        registry.RegisterModule(XcomLinkedCounter, duplicate) == XCOM_ALREADY_REGISTERED &&
            duplicate == Id{},
        "clear duplicate linked module identifier");
    auto counter = registry.CreateInstance<Counter>(kCounterAliases[0]);
    Check(
        counter && counter->Add(7) == 7 && XcomCReadCounter(&counter.Borrow()) == 7,
        "call linked plugin from C and C++");
    Check(
        registry.UnregisterModule(module) == XCOM_OK &&
            !registry.CreateInstance<Counter>(kCounterClass) && counter->Add(2) == 9,
        "retire linked plugin while retaining an instance");
    registry.Shutdown();
    Check(
        registry.RegisterModule(XcomLinkedCounter, module) == XCOM_SHUTDOWN && module == Id{},
        "reject linked plugin after shutdown");
}

/**
 * @brief Load an actual native plugin and exercise handles after the registry releases it.
 * @param path Path of the fixture shared library.
 */
void TestDynamic(const std::filesystem::path& path) {
    AtomicXComPtr<Counter> published;
    {
        Registry    registry;
        Id          module;
        std::string diagnostic;
        const auto  status = registry.LoadModule(path, module, &diagnostic);
        Check(status == XCOM_OK, diagnostic.empty() ? "load fixture" : diagnostic.c_str());
        Check(module == kCounterModule, "dynamic ABI returns module UUID");
        Id duplicate;
        Check(
            registry.LoadModule(path, duplicate) == XCOM_ALREADY_REGISTERED && duplicate == Id{},
            "duplicate dynamic registration does not publish a second module");
        auto instance = registry.CreateInstance<Counter>(kCounterAliases[0]);
        Check(static_cast<bool>(instance), "invoke generated factory across a real DLL boundary");
        published.Store(std::move(instance));
        Check(registry.UnregisterModule(module) == XCOM_OK, "detach the loaded plugin");
        XComPtr<Counter> unavailable;
        Check(
            registry.CreateInstance(kCounterClass, unavailable) == XCOM_NOT_FOUND,
            "detached plugin has no new activations");
    }
    auto instance = published.Exchange({});
    auto reader   = instance.As<CounterReader>();
    Check(
        instance && instance->Add(11) == 11 && SameObject(instance, reader),
        "atomic publication pins the plugin after the registry is destroyed");
    Check(XcomCReadCounter(&instance.Borrow()) == 11, "C can call the generated interface");
    instance.Reset();
    Check(reader.Call<&CounterReader::VTable::read_>() == 11, "sibling interface pins image");
    reader.Reset();
}

}  // namespace

}  // namespace XOS::Xcom::Test

/**
 * @brief Run the native component contract tests.
 * @param argc Number of arguments.
 * @param argv Optional fixture library path.
 * @return Zero after all enabled tests pass.
 */
int main(int argc, char** argv) {
    using namespace XOS::Xcom::Test;
    Check(XcomCModuleSize() == sizeof(XComModule), "C and C++ agree on the module ABI");
    TestReferences();
    TestPointerAssignment();
    TestSignatureVerification();
    TestIds();
    TestCppConstruction();
    TestAtomicSlot();
    TestRegistration();
    TestLinkedModule();
    TestLoaderSupport();
#if !XCOM_SINGLE_THREADED
    TestConcurrency();
    TestSynchronizedMethods();
    TestAtomicPublication();
    TestServiceCycle(false);
    TestServiceCycle(true);
    TestConcurrentRemoval();
#endif
    if (argc == 2) {
        TestDynamic(argv[1]);
    }
    Check(CounterObject::live_.load() == 0, "no static instances leaked");
    return 0;
}
