/**
 * @file tests.cc
 * @brief Exercises component identity, lifetime, registration and service construction.
 */

#include "counter-object.h"
#include "plain-counter.h"
#include "components/dll/system-support.h"
#include "components/xcom/registry.h"
#include "components/xcom/registry-sync.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>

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
extern "C" uint32_t XCOM_CALL XcomCReadCounter(const XcomInterface* value);

namespace XOS::Xcom::Test {

namespace {

/**
 * @brief Names an interface absent from the test component.
 */
struct Missing {
    /**
     * @brief Table type used only to form an empty typed handle.
     */
    using VTable = XcomInterfaceOps;

    /**
     * @brief UUID distinct from all provided interfaces.
     */
    static constexpr Id id_ = MakeId("fa282ab5-710b-46c6-bf1a-19c934835c04");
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
 * @brief Verify typed IID/CID retrieval, text round trips and alias-to-CID lookups.
 */
void TestIds() {
    static_assert(GetIid<Counter>() == MakeId("9fcc2d0e-22a6-49fb-b85d-2af78e549829"));
    static_assert(GetCid<CounterObject>() == kCounterClass);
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
    const auto counter = Make<AdaptedCounter>(std::move(initial));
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

    constexpr XcomClass kClasses[]{MakeClass<AdaptedCounter>(kCounterClass, kCounterAliases)};
    Registry            registry;
    Check(
        registry.RegisterModule(MakeModule(kCounterModule, kClasses)) == XCOM_OK,
        "register the same ordinary class as a plugin component");
    const auto registered = registry.CreateInstance<Counter>(kCounterAliases[0]);
    Check(registered && registered->Add(2) == 2, "registered adapter has the same typed API");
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
    const XcomClass   conflict[]{
        MakeClass<CounterObject>(kOtherClass, names),
        MakeClass<CounterObject>(kExtraClass, collision)};

    Registry registry;
    auto     wrongVersion = kCounterDescriptor;
    ++wrongVersion.abi_version_;
    Check(registry.RegisterModule(wrongVersion) == XCOM_ABI_MISMATCH, "reject ABI mismatch");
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
    constexpr XcomClass   kClasses[]{MakeClass<SynchronizedCounter>(kCounterClass)};
    constexpr std::size_t kWorkers = 6;
    constexpr uint32_t    kCalls   = 500;
    Registry              registry;
    Check(
        registry.RegisterModule(MakeModule(kModule, kClasses)) == XCOM_OK,
        "register locked counter");

    AtomicXComPtr                      slot(registry.CreateInstance<Counter>(kCounterClass));
    std::array<std::jthread, kWorkers> workers;
    for (auto& worker : workers) {
        worker = std::jthread([&] {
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

    std::barrier                       start(static_cast<std::ptrdiff_t>(kReaders + kWriters));
    std::atomic<std::size_t>           activeWriters{kWriters};
    std::array<std::jthread, kReaders> readers;
    std::array<std::jthread, kWriters> writers;
    for (auto& reader : readers) {
        reader = std::jthread([&] {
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
        writer = std::jthread([&] {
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
    std::array<std::jthread, kWorkers>     threads;
    std::array<XComPtr<Counter>, kWorkers> services;
    for (std::size_t index = 0; index < kWorkers; ++index) {
        threads[index] = std::jthread([&, index] {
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
XcomStatus XCOM_CALL CreateCyclic(const Id* id, XcomInterface* result) noexcept {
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
    constexpr XcomClass kClasses[]{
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
    std::jthread first([&] {
        XComPtr<> service;
        Check(
            cycleRegistries[0]->GetService(kCycleClasses[0], service) == XCOM_SERVICE_CYCLE,
            "cycle fails the first request");
    });
    std::jthread second([&] {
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
XcomStatus XCOM_CALL CreateParked(const Id* id, XcomInterface* result) noexcept {
    activationStarted.count_down();
    activationContinues.wait();
    return CounterObject::Create(id, result);
}

/**
 * @brief Verify that unregister can finish while an acquired factory is still running.
 */
void TestConcurrentRemoval() {
    constexpr auto      kModule = MakeId("ca4d0914-93db-4b08-9b2f-678f635369c1");
    constexpr XcomClass kClasses[]{
        {kCounterClass, 0, nullptr, &CreateParked}
    };
    Registry registry;
    Check(
        registry.RegisterModule(MakeModule(kModule, kClasses)) == XCOM_OK,
        "register the controlled factory");
    XComPtr<Counter> held;
    std::jthread     caller([&] {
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
    Check(XcomCModuleSize() == sizeof(XcomModule), "C and C++ agree on the module ABI");
    TestReferences();
    TestIds();
    TestCppConstruction();
    TestAtomicSlot();
    TestRegistration();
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
    } else if (XOS::Dll::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED) {
        XOS::Xcom::Registry registry;
        XOS::Xcom::Id       module{};
        Check(
            registry.LoadModule("unused", module) == XCOM_UNSUPPORTED,
            "a build without a native loader reports unsupported");
    }
    Check(CounterObject::live_.load() == 0, "no static instances leaked");
    return 0;
}
