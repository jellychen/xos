/**
 * @file loader-tests.cc
 * @brief Exercises the single-module loader with real native images and concurrent callers.
 */

#include "counter-object.h"
#include "reordered-counter.h"
#include "components/dll/library.h"
#include "components/xcom/xcom.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace XOS::Xcom::Test {

namespace {

/**
 * @brief Fail a loader expectation even when release builds disable assertions.
 * @param condition Result of the check.
 * @param message Description of the expected behavior.
 */
void Check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

/**
 * @brief Verify that a failed replacement preserves all previously published state.
 * @param loader Loader with the valid counter attached.
 * @param path Candidate to reject.
 * @param expected Expected failure stage.
 */
void Reject(Loader& loader, const std::filesystem::path& path, XComStatus expected) {
    /*
     * Match both the entry address and the old instance behavior after a failed swap.
     */
    const auto  original   = loader.GetModuleEntry();
    std::string diagnostic = "stale";
    const auto  status     = loader.Load(path, &diagnostic);
    Check(status == expected, StatusName(status));
    Check(!diagnostic.empty() && diagnostic != "stale", "failed load replaces stale diagnostics");
    Check(
        loader.GetModuleId() == kCounterModule && loader.GetModuleEntry() == original,
        "failed replacement retains the previous module");

    /*
     * A live entry on its own would not guarantee that the registry survived.
     */
    auto counter = loader.CreateInstance<Counter>(kCounterClass);
    Check(counter && counter->Add(3) == 3, "the previous class remains callable");
}

/**
 * @brief Verify a missing image, a foreign library, a rejected ABI and a malformed class.
 * @param paths Paths to the valid, foreign, incompatible, malformed and data fixtures.
 */
void TestFailures(const std::filesystem::path::value_type* const* paths) {
    /*
     * Start empty so the first rejected image also tests a retry without an explicit reset.
     */
    Loader      loader;
    std::string diagnostic;
    Check(
        loader.Load(paths[1], &diagnostic) == XCOM_ENTRY_NOT_FOUND &&
            diagnostic.find(XCOM_MODULE_SYMBOL) != std::string::npos && !loader.IsLoaded(),
        "a foreign library reports the missing XCOM export");
    Check(
        loader.Load(paths[0], &diagnostic) == XCOM_OK && diagnostic.empty(),
        "retry after failure clears the diagnostic");
    Reject(loader, std::filesystem::path(paths[0]).concat(".missing"), XCOM_LOAD_FAILED);
    Reject(loader, paths[1], XCOM_ENTRY_NOT_FOUND);
    Reject(loader, paths[2], XCOM_ABI_MISMATCH);

    /*
     * Only backends with export metadata can distinguish a variable from a function by name.
     */
    const auto library = Dll::Library::Load(paths[4]);
    Check(static_cast<bool>(library), "open data fixture");
    const auto exports = library.GetValue().GetExportSnapshot();
    if (exports && Dll::IsCurrentSystemSupported() == SystemSupport::SUPPORTED) {
        for (const auto& symbol : *exports.GetValue()) {
            if (symbol.name_ == XCOM_MODULE_SYMBOL && symbol.kind_ == Dll::ExportKind::DATA) {
                Reject(loader, paths[4], XCOM_ENTRY_NOT_FOUND);
            }
        }
    }

    Reject(loader, paths[3], XCOM_INVALID_COMPONENT);

    /*
     * The existing registry API clears a supplied UUID on every failed attempt.
     */
    Registry registry;
    Id       id = kCounterModule;
    Check(
        registry.LoadModule(paths[1], id, &diagnostic) == XCOM_ENTRY_NOT_FOUND && id == Id{} &&
            diagnostic.find(XCOM_MODULE_SYMBOL) != std::string::npos,
        "both loaders identify a missing entry");
}

/**
 * @brief Confirm that implicit class selection and temporary loaders retain callable code.
 * @param path Path to the counter plugin with one class and two contracts.
 */
void TestDirectLoad(const std::filesystem::path& path) {
    /*
     * A temporary loader must pin the module through the returned interface.
     */
    auto counter = Load<Counter>(path);
    Check(counter && counter->Add(7) == 7, "direct activation pins the module");
    auto reverse = Load<ReorderedCounter>(path, kCounterClass);
    Check(reverse && reverse->Add(4) == 4, "direct creation also adapts a table");
    auto other = Load<Counter>(path, kCounterAliases[1]);
    Check(other && other->Read() == 0, "a contract selects a separate instance");

    /*
     * Successful calls clear diagnostics and lookup failures clear the old owner.
     */
    std::string diagnostic = "previous";
    Check(
        Load(path, counter, &diagnostic) == XCOM_OK && diagnostic.empty() && counter,
        "deduce the interface from the output owner");
    Check(
        Load(path, "unknown", counter, &diagnostic) == XCOM_NOT_FOUND && !counter &&
            diagnostic == "XCOM_NOT_FOUND",
        "direct activation reports class lookup errors");

    Loader loader;
    Check(
        loader.Load(path) == XCOM_OK && loader.GetFactory() == loader.GetFactory(kCounterClass),
        "multiple contracts are unambiguous when they name one class");
    const auto fresh = loader.CreateInstance<Counter>();
    Check(
        loader.CreateInstance(counter) == XCOM_OK && counter && fresh && fresh->Add(1) == 1,
        "reuse the single class without repeating its ID");
}

/**
 * @brief Check service identity across aliases, multiple loaders and plugin replacements.
 * @param path Path to the single-class counter plugin.
 */
void TestServices(const std::filesystem::path& path) {
    Loader loader;
    Check(loader.Load(path) == XCOM_OK, "load service fixture");
    const std::weak_ptr original(loader.GetModuleEntry());
    auto                service = loader.GetService<Counter>();
    XComPtr<Counter>    output;
    Check(
        service && loader.GetService(output) == XCOM_OK && SameObject(service, output) &&
            service->Add(17) == 17,
        "implicit service activation shares one counter");
    {
        const auto adapted = loader.GetService<ReorderedCounter>(kCounterAliases[1]);
        Check(
            loader.GetService(kCounterClass, output) == XCOM_OK && SameObject(service, output) &&
                SameObject(service, loader.GetService<CounterReader>(kCounterAliases[0])) &&
                SameObject(service, adapted) && adapted->Read() == 17,
            "class, aliases and adapted views use the same service");
    }
    Check(
        loader.GetService("missing", output) == XCOM_NOT_FOUND && !output &&
            !loader.GetService<Counter>("missing"),
        "a missing service clears the output");

    /*
     * Registration lifetime, not the OS library handle, defines the scope of the cache.
     */
    Loader other;
    Check(other.Load(path) == XCOM_OK, "load the same plugin independently");
    const auto separate = other.GetService<Counter>();
    auto       fresh    = loader.CreateInstance<Counter>();
    Check(
        separate && fresh && separate->Read() == 0 && fresh->Read() == 0 &&
            !SameObject(service, separate) && !SameObject(service, fresh),
        "different loaders and ordinary instances do not share a service");
    fresh.Reset();
    Check(
        loader.Load({}) == XCOM_LOAD_FAILED && SameObject(service, loader.GetService<Counter>()),
        "a failed replacement preserves the cache");
    Check(
        loader.Load(path) == XCOM_OK && loader.GetService(output) == XCOM_OK &&
            !SameObject(service, output) && output->Read() == 0 && service->Read() == 17,
        "a successful reload starts a new cache and preserves acquired references");
    loader.Unload();
    Check(
        loader.GetService(output) == XCOM_NOT_FOUND && !output && service->Add(2) == 19,
        "detaching disables new service queries without invalidating existing pointers");
    Check(!original.expired(), "the service pins its original registration");
    service.Reset();
    Check(original.expired(), "the last service reference releases the original registration");
}

/**
 * @brief Exercise raw entry and factory pins, typed creation and the last native owner.
 * @param path Path to the valid counter plugin.
 */
void TestOwnership(const std::filesystem::path& path) {
    /*
     * Metadata is copied, while entry and factory addresses independently own the image.
     */
    Loader loader;
    Check(loader.Load(path) == XCOM_OK, "load counter plugin");
    std::vector<ClassInfo> classes;
    Check(
        loader.GetClasses(classes) == XCOM_OK && classes.size() == 1 &&
            classes[0].id_ == kCounterClass && classes[0].contracts_.size() == 2,
        "copy the class metadata");
    auto entry   = loader.GetModuleEntry();
    auto factory = loader.GetFactory(kCounterClass);
    Check(
        entry && factory && factory == loader.GetFactory(kCounterAliases[1]) &&
            !loader.GetFactory(Id{}) && !loader.GetFactory("unknown"),
        "resolve the same factory by CID and contract");

    /*
     * Observe final release without keeping the image alive via the test itself.
     */
    const std::weak_ptr lifetime(entry);
    Loader              moved(std::move(loader));
    Check(!loader.IsLoaded() && moved.IsLoaded(), "move construction empties the source");
    loader = std::move(moved);
    loader.Unload();
    loader.Unload();
    Check(
        !loader.IsLoaded() && !loader.GetModuleEntry() && !loader.GetFactory(kCounterClass) &&
            loader.GetModuleId() == Id{} &&
            classes.front().contracts_.front() == kCounterAliases[0],
        "detach without invalidating copied metadata");
    Check(
        loader.GetClasses(classes) == XCOM_NOT_FOUND && classes.empty(),
        "empty loader clears class output");

    /*
     * Drop the entry before calling the factory to check the two independent pins.
     */
    const auto* descriptor = entry.get()();
    Check(
        descriptor && descriptor->classes_[0].create_ == factory.get(),
        "the entry and factory address remain valid after unload");
    entry.reset();
    XComInterface raw{};
    Check(
        factory.get()(&Counter::id_, &raw) == XCOM_OK && raw.ops_ && raw.object_,
        "the factory alone retains the native image");
    raw.ops_->release_(raw.object_);
    factory.reset();
    Check(lifetime.expired(), "the last pin releases the loader reference");

    /*
     * Track only the first registration while replacing it with a fresh load of the same file.
     */
    Check(loader.Load(path) == XCOM_OK, "reload a detached image");
    const std::weak_ptr first(loader.GetModuleEntry());
    auto                instance = loader.CreateInstance<Counter>(kCounterAliases[0]);
    Check(
        instance && loader.Load(path) == XCOM_OK && !first.expired(),
        "a successful replacement preserves old instances");
    loader.Unload();

    /*
     * Copy and move assignments must preserve the image as well as the interface reference.
     */
    XComPtr<Counter> copied;
    copied = instance;
    instance.Reset();
    instance = std::move(copied);
    Check(!copied && instance && !first.expired(), "assigned pointers retain a detached image");
    auto reader = instance.As<CounterReader>();
    Check(reader && instance->Add(9) == 9, "query an existing instance after retirement");
    Check(
        loader.CreateInstance(kCounterClass, instance) == XCOM_NOT_FOUND && !instance &&
            reader.Call<&CounterReader::VTable::read_>() == 9,
        "sibling interface retains the image");
    reader.Reset();
    Check(first.expired(), "the last interface releases the replaced registration");

    /*
     * A factory can also escape the loader's lexical scope without an explicit Unload.
     */
    {
        Loader scoped;
        Check(scoped.Load(path) == XCOM_OK, "load a scoped plugin");
        factory = scoped.GetFactory(kCounterClass);
    }
    raw = {};
    Check(
        factory && factory.get()(&Counter::id_, &raw) == XCOM_OK && raw.ops_ && raw.object_,
        "a factory remains callable after loader destruction");
    raw.ops_->release_(raw.object_);
}

/**
 * @brief Verify that reordered methods reuse one binding throughout a module lifetime.
 * @param path Path to the plugin compiled with the original method order.
 */
void TestLayoutBinding(const std::filesystem::path& path) {
    static_assert(Counter::id_ == ReorderedCounter::id_);
    static_assert(Counter::signature_ != ReorderedCounter::signature_);

    /*
     * Race two first acquisitions, then verify that both received one published table.
     */
    Loader loader;
    Check(loader.Load(path) == XCOM_OK, "load the original layout");
    const std::weak_ptr       image(loader.GetModuleEntry());
    XComPtr<ReorderedCounter> first;
    std::thread worker([&] { first = loader.CreateInstance<ReorderedCounter>(kCounterClass); });
    auto        second = loader.CreateInstance<ReorderedCounter>(kCounterClass);
    worker.join();
    Check(
        first && second && first.Borrow().ops_ == second.Borrow().ops_ &&
            first.Borrow().object_ != second.Borrow().object_,
        "reuse the mapped table across distinct objects");

    /*
     * Exercise identity and both slot orders with a single underlying implementation.
     */
    auto original = first.As<Counter>();
    auto again    = original.As<ReorderedCounter>();
    Check(
        original && again && original.Borrow().ops_ != first.Borrow().ops_ &&
            original.Borrow().object_ == first.Borrow().object_ &&
            again.Borrow().ops_ == first.Borrow().ops_ && original->Add(2) == 2 &&
            again->Read() == 2 && first->Add(5) == 7 && original->Read() == 7 &&
            second->Read() == 0,
        "the local order maps to the provider's actual methods");
    first.Reset();
    second.Reset();
    original.Reset();
    loader.Unload();
    Check(!image.expired() && again->Add(4) == 11, "bound table pins the detached image");
    again.Reset();
    Check(image.expired(), "binding cache is released with the image");
}

/**
 * @brief Race creation with publication and retirement on the same loader.
 * @param path Path to the valid counter plugin.
 */
void TestConcurrentLoad(const std::filesystem::path& path) {
    /*
     * Wait for an actual activation before starting the unload loop. The stop flag bounds
     * the reader's lifetime so it can never access a destroyed loader.
     */
    Loader loader;
    Check(loader.Load(path) == XCOM_OK, "load concurrency fixture");
    std::atomic<bool> started{false};
    std::atomic<bool> stop{false};
    std::thread       reader([&] {
        while (!stop.load()) {
            XComPtr<Counter> counter;
            const auto       status = loader.CreateInstance(kCounterClass, counter);
            Check(
                (status == XCOM_NOT_FOUND && !counter) ||
                    (status == XCOM_OK && counter && counter->Add(1) == 1),
                "a racing lookup sees an empty loader or a live instance");
            const auto shared = loader.GetService(counter);
            Check(
                (shared == XCOM_NOT_FOUND && !counter) ||
                    (shared == XCOM_OK && counter && counter->Read() == 0),
                "service lookup observes one complete registration during reload");
            started.store(true);
        }
    });
    while (!started.load()) {
        std::this_thread::yield();
    }
    for (int index = 0; index < 32; ++index) {
        loader.Unload();
        Check(loader.Load(path) == XCOM_OK, "reload concurrently with creation");
    }
    stop.store(true);
    reader.join();
}

}  // namespace

}  // namespace XOS::Xcom::Test

/**
 * @brief Run loader tests with the images compiled by the active build system.
 * @param argc Number of arguments including the executable.
 * @param argv Executable and five fixture paths.
 * @return Zero on success.
 */
#if defined(_WIN32) && !defined(__CYGWIN__)
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    using namespace XOS::Xcom::Test;
    Check(argc == 6, "expected five fixture paths");
    TestDirectLoad(argv[1]);
    TestServices(argv[1]);
    TestOwnership(argv[1]);
    TestLayoutBinding(argv[1]);
    TestConcurrentLoad(argv[1]);

    TestFailures(argv + 1);
    return 0;
}
