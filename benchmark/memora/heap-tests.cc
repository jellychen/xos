/**
 * @file heap-tests.cc
 * @brief Regression tests for precise reachability, failure handling and thread transitions.
 */

#if defined(_WIN32)
// Exercise public headers in applications that already included Win32 min/max macros.
#include <windows.h>
#endif

#include "node.h"
#include "record.h"
#include "wide-node.h"

#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <tuple>
#include <vector>

#if !MEMORA_SINGLE_THREAD
#include <thread>
#endif

namespace {

using namespace XOS::Memora;
using Fixture::Node;

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)

/**
 * @brief A deliberately failing constructor for slot transaction tests.
 */
class Failure final {
public:

    /**
     * @brief Stops construction before committing the slot.
     * @throws int Always throws the sentinel error.
     */
    Failure() {
        throw 31;
    }

    /**
     * @brief Declares this fixture as a leaf.
     * @return Empty field tuple.
     */
    static constexpr auto Fields() noexcept {
        return std::tuple{};
    }
};
#endif

/**
 * @brief Verifies release builds without relying on assertions.
 * @param passed Required condition.
 */
void Check(bool passed) {
    if (!passed) {
        std::abort();
    }
}

/**
 * @brief A dedicated, over-aligned object with no outgoing edges.
 */
struct alignas(128) Large final {
    /**
     * @brief Payload larger than the ordinary allocation target.
     */
    std::array<std::byte, 70000> data_{};

    /**
     * @brief Declares a pointer-free layout.
     * @return Empty descriptor.
     */
    static constexpr auto Fields() noexcept {
        return std::tuple{};
    }
};

/**
 * @brief Exercises default attachments, exact heterogeneous fields and direct publication.
 */
void CheckSimpleApi() {
    /*
     * A copyable leaf requires no field list. Ordinary roots keep stable ownership.
     */
    Thread gc;
    auto   number = gc.Make<int>(35);
    Check(number && *number == 35);

    /*
     * The child has a different type from the owner and is initially absent.
     */
    auto parent = gc.Make<Fixture::Record>();
    auto item   = gc.Make<Fixture::Number>(18);
    Check(parent && item && !parent.Get() && !parent.Read(&Fixture::Number::value_));
    parent.Set(item);

    /*
     * A weak observer lets the test detect a missing strong edge.
     */
    auto observer = item.Weaken();
    item.Reset();
    gc.Collect();
    Check(observer.Lock(gc)->value_ == 18);
    Check(parent.Emplace(42));
    gc.Collect();
    Check(!observer.Lock(gc) && parent.Read(&Fixture::Number::value_) == 42);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)

    /*
     * Failed direct construction must leave the old edge and cursor intact.
     */
    bool failed = false;
    try {
        (void)parent.Emplace(-1);
    } catch (int error) {
        failed = error == -1;
    }
    Check(failed && parent.Get()->value_ == 42);
#endif
    parent.Clear();
    Check(!parent.Get());

    /*
     * Moving a strong reference into a captured handle must keep the graph alive.
     */
    auto owner = gc.Make<Node>(4);
    Check(owner.EmplaceAt(1, 85));

    /*
     * Keep the graph alive even when the sending thread drops its local.
     */
    auto shared = owner.Share();
    owner.Reset();
    Check(!owner.Share());
    gc.RequestCollection();
    gc.Poll();
    Check(shared->Lock(gc).Get(1)->value_ == 85);
#if !MEMORA_SINGLE_THREAD
    {
        /*
         * Native nesting cannot expose the frozen root list before the outer exit.
         */
        NativeScope outer(gc);
        gc.EnterNative();
        gc.CallNative([] {});
        gc.LeaveNative();

        /*
         * The callback uses the default heap from a separate operating-system thread.
         */
        std::thread worker([shared] {
            Thread other;
            auto   root = shared->Lock(other);
            other.Collect();
            Check(root.Read(&Node::value_, 1) == 85);
            Check(root.Emplace(901));
        });
        worker.join();
    }
    Check(shared->Lock(gc).Get()->value_ == 901);
#endif
    gc.EnterNative();
    gc.LeaveNative();
    gc.Collect();
    Check(shared->Lock(gc).Get(1)->value_ == 85);
}

/**
 * @brief Verifies automatic native exit during early returns and exception unwinding.
 */
void CheckScopeExit() {
    /*
     * Only the suspended caller has a strong root while the callback collects.
     */
    Heap       heap;
    Thread     gc(heap);
    auto       node       = gc.Make<Node>(17);
    const auto leaveEarly = [&] {
        NativeScope guard(gc);
        Thread      callback(heap);
        callback.Collect();
        return 11;
    };
    Check(leaveEarly() == 11 && node->value_ == 17);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        NativeScope guard(gc);
        NativeScope nested(gc);
        throw 12;
    } catch (int value) {
        Check(value == 12 && node->value_ == 17);
    }
#endif
    gc.Collect();
    Check(heap.Stats().live_ == 1);
}

/**
 * @brief Checks automatic page recycling and explicit cache trimming after a burst.
 */
void CheckPageReuse() {
    /*
     * Many short-lived objects force full-page handoffs and recurring snapshots.
     */
    Heap   heap(512 * 1024);
    Thread gc(heap);
    for (int i = 0; i < 400000; ++i) {
        Check(bool(gc.Make<Node>(i)));
    }
    gc.Collect();

    /*
     * Explicit collection must drop the entire automatic page cache.
     */
    const auto stats = heap.Stats();
    Check(stats.live_ == 0 && stats.reclaimed_ == 400000);
    Check(stats.cached_bytes_ == 0 && stats.reserved_bytes_ == 0);
    Check(stats.reused_pages_ > 0);
}

/**
 * @brief Tests direct publication under a hard cap when a second child cannot fit.
 */
void CheckEmplaceFailure() {
    /*
     * Fill every available child page while retaining all previous children.
     */
    Heap   heap(140000, 140000);
    Thread gc(heap);
    auto   root = gc.Make<Fixture::Record>();
    Check(root.Emplace(7));

    /*
     * Hold every competing allocation live through the failed retry.
     */
    std::vector<Local<Fixture::Number>> retained;
    while (auto item = gc.Make<Fixture::Number>(42)) {
        retained.push_back(std::move(item));
    }
    Check(!root.Emplace(10) && root.Get()->value_ == 7);
    retained.clear();
    Check(root.Emplace(19) && root.Get()->value_ == 19);
}

/**
 * @brief Verifies exact range bounds, individual escape and leaf-only termination.
 */
void CheckBatch() {
    /*
     * A fixed budget isolates manual epochs for deterministic pause accounting.
     */
    Heap   heap(16 * 1024 * 1024);
    Thread gc(heap);
    auto   values = gc.MakeBatch<int>(5201);
    Check(values.Capacity() == 5201 && values.Size() == 0);
    Check(values.Emplace(99));
    Check(values.Generate([](std::size_t i) noexcept { return static_cast<int>(i); }));
    Check(values[0] == 99 && values[5200] == 5200 && !values.Emplace(0));
    gc.Collect();
    Check(heap.Stats().live_ == 5201 && heap.Stats().pauses_ == 1);

    /*
     * Only one Local should retain its slot after dropping the entire batch.
     */
    auto escaped = values.Get(2048);
    auto weak    = values.Get(2047).Weaken();
    values.Clear();
    gc.Collect();
    Check(!weak.Lock(gc) && *escaped == 2048 && heap.Stats().live_ == 1);
    Check(values.Generate([](std::size_t i) noexcept { return static_cast<int>(i + 1); }));
    Check(*escaped == 2048 && values[2048] == 2049);
    values.Clear();
    escaped.Reset();

    /*
     * An edge into a cleared batch must retain its target and its children.
     */
    auto nodes = gc.MakeBatch<Node>(3);
    Check(nodes.Emplace(10) && nodes.Emplace(11) && nodes.Emplace(12));
    nodes.Get(0).Set(nodes.Get(1));
    nodes.Get(1).Set(nodes.Get(0));
    auto node = nodes.Get(0);
    nodes.Clear();
    gc.Collect();
    Check(heap.Stats().live_ == 2 && node.Get()->value_ == 11);
    node.Reset();
    gc.Collect();
    Check(heap.Stats().live_ == 0);
}

/**
 * @brief Checks exclusive reuse, invalidation at a snapshot and neighboring bitmap positions.
 */
void CheckRecycling() {
    /*
     * Include a partial first and last word and a second page.
     */
    Heap       heap(16 * 1024 * 1024);
    Thread     gc(heap);
    auto       left   = gc.Make<int>(-2);
    auto       dead   = gc.Make<int>(-7).Weaken();
    auto       values = gc.MakeBatch<int>(2053);
    const auto fill   = [&values](int base) {
        Check(
            values.Generate([base](std::size_t i) noexcept { return base + static_cast<int>(i); }));
    };
    fill(10);
    auto right = gc.Make<int>(-1);
    values.Clear();
    fill(20);
    gc.Collect();
    Check(!dead.Lock(gc) && *left == -2 && *right == -1);
    Check(heap.Stats().recycled_ == 2053 && heap.Stats().live_ == 2055);
    for (std::size_t i = 0; i < values.Size(); ++i) {
        Check(values[i] == 20 + static_cast<int>(i));
    }

    /*
     * A weak handle alone prevents the next fill from changing the old identity.
     */
    auto weak = values.Get(64).Weaken();
    values.Clear();
    fill(30);
    Check(*weak.Lock(gc) == 84 && values[64] == 94);
    gc.Collect();
    Check(!weak.Lock(gc) && heap.Stats().recycled_ == 2053);

    /*
     * Independent strong roots must survive a new generation and a forced sweep.
     */
    auto keep = values.Get(65);
    values.Clear();
    fill(40);
    gc.Collect();
    Check(*keep == 95 && values[65] == 105 && heap.Stats().live_ == 2056);
    values.Clear();
    keep.Reset();
    left.Reset();
    right.Reset();
    gc.Collect();
    Check(heap.Stats().reserved_bytes_ == 0);
    fill(50);
    Check(values[2052] == 2102);
    values.Clear();
    Check(values.Emplace(123));
    fill(60);
    gc.Collect();
    Check(values[0] == 123 && values[2052] == 2112 && heap.Stats().live_ == 2053);

    /*
     * A large batch uses the optional interval table past the inline capacity.
     */
    auto large = gc.MakeBatch<int>(20001);
    Check(large.Generate([](std::size_t i) noexcept { return static_cast<int>(i); }));
    values.Clear();
    gc.Collect();
    Check(heap.Stats().live_ == 20001 && large[20000] == 20000);
    large.ForEach(
        [](std::size_t i, const int& value) noexcept { Check(static_cast<int>(i) == value); });

    /*
     * Interleaving allocations defeats compression and exercises the scalar suffix.
     */
    large.Clear();
    auto scattered = gc.MakeBatch<int>(91);
    for (int i = 0; i < 91; ++i) {
        Check(scattered.Emplace(i));
        auto gap = gc.Make<int>(-1);
        Check(*gap == -1);
    }
    gc.Collect();
    Check(heap.Stats().live_ == 91 && scattered[90] == 90);
}

/**
 * @brief A hard cap can interrupt a generated batch only at a committed prefix.
 */
void CheckPartialBatch() {
    /*
     * The first page fits. Further pages exhaust the hard limit while its roots stay live.
     */
    Heap   heap(90000, 90000);
    Thread gc(heap);
    auto   values = gc.MakeBatch<int>(20000);
    Check(!values.Generate([](std::size_t i) noexcept { return static_cast<int>(i); }));
    Check(values.Size() > 0 && values.Size() < values.Capacity());
    gc.Collect();
    Check(heap.Stats().live_ == values.Size());
    for (std::size_t i = 0; i < values.Size(); ++i) {
        Check(values[i] == static_cast<int>(i));
    }
    values.Clear();
    gc.Collect();
    Check(heap.Stats().reserved_bytes_ == 0);
}

/**
 * @brief Checks manual scheduling, callback attachment and exception rollback.
 */
void CheckRequests() {
    /*
     * A pending request must progress without exhausting an allocation span.
     */
    Heap   heap;
    Thread thread(heap);
    auto   root = Local<Node>::Make(thread, 828);
#if MEMORA_SINGLE_THREAD
    heap.RequestCollection();
#else
    thread.CallNative([&] {
        /*
         * Foreign threads may request a cycle without creating an attachment.
         * All managed contexts stay frozen until the worker completes the sweep.
         */
        std::thread requester([&heap] { heap.RequestCollection(); });
        requester.join();

        /*
         * Bound the wait so losing the worker notification fails deterministically.
         */
        const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!heap.Stats().cycles_) {
            Check(std::chrono::steady_clock::now() < limit);
            std::this_thread::yield();
        }
    });
#endif

    /*
     * A bounded wait also exercises safepoints in allocation-free code.
     */
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!heap.Stats().cycles_) {
        thread.Poll();
        Check(std::chrono::steady_clock::now() < deadline);
    }
    thread.CallNative([&] {
        /*
         * Same-thread callbacks attach independently from the frozen caller.
         */
        Thread callback(heap);
        callback.Collect();
    });
    Check(root->value_ == 828);
    Check(heap.Stats().pauses_ == 2 * heap.Stats().cycles_);

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)

    /*
     * A failed placement construction cannot commit an uninitialized slot.
     */
    bool caught = false;
    try {
        (void)Local<Failure>::Make(thread);
    } catch (int value) {
        caught = value == 31;
    }
    thread.Collect();
    Check(caught && heap.Stats().live_ == 1);
#endif
}

/**
 * @brief Compares the collector with an independent reachability walk over integer edges.
 */
void CheckModel() {
    /*
     * Keep all vertices alive until publication of the complete graph.
     */
    constexpr std::size_t                    kSize = 4096;
    Heap                                     heap(16 * 1024 * 1024);
    Thread                                   thread(heap);
    std::vector<Local<Node>>                 nodes;
    std::vector<std::unique_ptr<Weak<Node>>> handles;
    std::vector<std::array<std::size_t, 2>>  edges(kSize);
    for (std::size_t i = 0; i < kSize; ++i) {
        nodes.push_back(Local<Node>::Make(thread, i));
        handles.push_back(std::make_unique<Weak<Node>>(nodes.back()));
    }

    /*
     * A fixed generator supplies repeatable cycles, diamonds and disconnected nodes.
     */
    std::uint32_t seed = 77;
    for (std::size_t i = 0; i < kSize; ++i) {
        for (std::size_t slot = 0; slot < 2; ++slot) {
            seed           = seed * 1664525U + 1013904223U;
            edges[i][slot] = seed >> 20;
            nodes[i].Store(&Node::links_, nodes[edges[i][slot]], slot);
        }
    }

    /*
     * Only vertex zero remains a root when the collector takes its snapshot.
     */
    nodes.resize(1);
    thread.Collect();
    std::vector<bool>        seen(kSize);
    std::vector<std::size_t> work{0};
    while (!work.empty()) {
        /*
         * Visit each vertex once, independent of its number of incoming edges.
         */
        const auto vertex = work.back();
        work.pop_back();
        if (!seen[vertex]) {
            seen[vertex] = true;
            for (auto child : edges[vertex]) {
                work.push_back(child);
            }
        }
    }
    for (std::size_t i = 0; i < kSize; ++i) {
        Check(bool(handles[i]->Lock(thread)) == seen[i]);
    }
    nodes[0].Clear(&Node::links_);
    nodes[0].Clear(&Node::links_, 1);
    thread.Collect();
    Check(heap.Stats().live_ == 1);
}

/**
 * @brief Verifies sparse, repeated and interleaved roots across page and word boundaries.
 */
void CheckRootWords() {
    /*
     * Multiple reference slots share each word. Keep a sparse set and a duplicate.
     */
    Heap                     heap(32 * 1024 * 1024);
    Thread                   gc(heap);
    std::vector<Local<Node>> nodes;
    nodes.reserve(4301);
    for (std::size_t i = 0; i < 4301; ++i) {
        nodes.push_back(gc.Make<Node>(i));
    }
    auto alias    = nodes[63].Clone();
    auto expired  = nodes[65].Weaken();
    auto other    = gc.Make<int>(7);
    auto first    = nodes[0].Clone();
    auto last     = nodes.back().Clone();
    auto boundary = nodes[64].Clone();
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        if (i % 64 != 0 && i % 64 != 63) {
            nodes[i].Reset();
        }
    }
    Check(boundary.Emplace(987));
    gc.Collect();

    /*
     * 68 word starts, 67 word ends, the last slot, a scalar and a transitive child.
     */
    Check(heap.Stats().live_ == 138 && !expired.Lock(gc));
    Check(boundary.Get()->value_ == 987 && alias->value_ == 63 && *other == 7);
    nodes.clear();
    gc.Collect();
    Check(heap.Stats().live_ == 6 && first->value_ == 0 && last->value_ == 4300);
}

/**
 * @brief Verifies direct first-root removal, out-of-order removal and reuse of a detached local.
 */
void CheckLocalRelease() {
    /*
     * Keep roots on both sides of the middle entry and observe each removal.
     */
    Heap   heap;
    Thread gc(heap);
    auto   first   = gc.Make<Node>(1);
    auto   middle  = gc.Make<Node>(2);
    auto   last    = gc.Make<Node>(3);
    auto   expired = middle.Weaken();
    middle.Reset();
    gc.Collect();
    Check(!expired.Lock(gc) && heap.Stats().live_ == 2);
    Check(first->value_ == 1 && last->value_ == 3);

    /*
     * A cleared local must publish a null slot, including after repeated resets.
     */
    first.Set(last);
    auto old = last.Weaken();
    last.Reset();
    last.Reset();
    first.Set(last);
    gc.Collect();
    Check(!first.Get() && !old.Lock(gc) && heap.Stats().live_ == 1);

    /*
     * Move into detached storage and leave only the destination registered.
     */
    last   = gc.Make<Node>(4);
    middle = std::move(last);
    first.Reset();
    gc.Collect();
    Check(!last && middle->value_ == 4 && heap.Stats().live_ == 1);
    middle.Reset();
    gc.Collect();
    Check(!heap.Stats().reserved_bytes_);
}

/**
 * @brief Verifies cycles, duplicate roots, sparse bitmap reuse and weak clearing.
 */
void CheckGraph() {
    /*
     * Use explicit epochs to make population assertions deterministic.
     */
    Heap       heap(128 * 1024 * 1024);
    Thread     thread(heap);
    auto       a = Local<Node>::Make(thread, 1);
    auto       b = Local<Node>::Make(thread, 2);
    Weak<Node> weak(b);
    a.Store(&Node::links_, b, 1);
    b.Store(&Node::links_, a);
    b.Reset();
    thread.Collect();
    Check(heap.Stats().live_ == 2 && weak.Lock(thread)->value_ == 2);

    /*
     * A persistent root alone retains both members of the cycle.
     */
    {
        Persistent<Node> shared(a);
        a.Reset();
        thread.Collect();
        Check(shared.Lock(thread).Load(&Node::links_, 1)->value_ == 2);
    }
    thread.Collect();
    Check(!weak.Lock(thread) && heap.Stats().reclaimed_ == 2);

    /*
     * Retain positions across bitmap words, then allocate into the gaps.
     */
    std::vector<Local<Node>> roots;
    for (int i = 0; i < 12000; ++i) {
        /*
         * Move every third root to exercise relinking on vector growth.
         */
        auto node = Local<Node>::Make(thread, i);
        if (i % 3 == 0) {
            roots.push_back(std::move(node));
        }
    }
    thread.Collect();
    Check(heap.Stats().live_ == roots.size());
    for (int i = 0; i < 8000; ++i) {
        Check(bool(Local<Node>::Make(thread, i)));
    }
    thread.Collect();
    for (std::size_t i = 0; i < roots.size(); ++i) {
        Check(roots[i]->value_ == 3 * i);
    }
}

/**
 * @brief Tests an iterative graph walk with automatic collections during construction.
 */
void CheckDeepGraph() {
    /*
     * A small window forces many snapshots while roots are moving.
     */
    Heap        heap(256 * 1024);
    Thread      thread(heap);
    Local<Node> head;
    for (int i = 0; i < 100000; ++i) {
        /*
         * Link only after the node has a stable root.
         */
        auto node = Local<Node>::Make(thread, i);
        node.Store(&Node::links_, head);
        head = std::move(node);
    }
    thread.Collect();
    Check(heap.Stats().cycles_ > 1 && heap.Stats().live_ == 100000);
    for (int i = 99999; i >= 0; --i) {
        thread.Poll();
        Check(head->value_ == static_cast<std::uint64_t>(i));
        head = head.Load(&Node::links_);
    }
    thread.Collect();
    Check(heap.Stats().live_ == 0);
}

/**
 * @brief Ensures budget failures preserve old roots and reclaim dedicated pages.
 */
void CheckBudget() {
    /*
     * There is room for one large value, never two.
     */
    Heap   heap(95000, 95000);
    Thread thread(heap);
    auto   first = Local<Large>::Make(thread);
    Check(bool(first));
#if defined(UINTPTR_MAX)
    Check(reinterpret_cast<std::uintptr_t>(first.operator->()) % alignof(Large) == 0);
#endif
    Check(!Local<Large>::Make(thread));
    first.Reset();
    Check(bool(Local<Large>::Make(thread)));
    Check(heap.Stats().peak_bytes_ <= 95000);
}

#if !MEMORA_SINGLE_THREAD

/**
 * @brief Exercises automatic worker attachment, manual collection and parent root release.
 */
void CheckTasks() {
    /*
     * The child must retain its own target after the parent drops its last local.
     */
    Heap   heap;
    Thread gc(heap);
    auto   root = gc.Make<Node>(41);
    auto   weak = root.Weaken();
    {
        /*
         * Destruction joins with the parent temporarily inactive.
         */
        auto job = gc.Spawn(root, [](Thread& child, Local<Node>& local) {
            child.Collect();
            Check(local->value_ == 41 && local.Emplace(42));
        });
        root.Reset();
    }
    gc.Collect();
    Check(!weak.Lock(gc));
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)

    /*
     * Joining transfers exceptions only after the parent is active again.
     */
    auto item = gc.Make<int>(42);
    auto job  = gc.Spawn(item, [](Thread&, Local<int>&) { throw 17; });
    try {
        job.Join();
        Check(false);
    } catch (int value) {
        Check(value == 17);
    }
    job.Join();
    gc.Collect();
    Check(*item == 42);
#endif
}

/**
 * @brief Distinguishes isolated references from wide work without weakening exact liveness.
 */
void CheckSparseMarking() {
    /*
     * Even a small cell never shares a span with the next root in this sequence.
     */
    Heap   heap(32 * 1024 * 1024);
    Thread gc(heap);
    auto   roots = gc.MakeBatch<Node>(128);
    Check(roots.Capacity() == 128);
    for (std::size_t i = 0; i < roots.Capacity(); ++i) {
        Check(roots.Emplace(i));
        for (std::size_t j = 1; j < 2048; ++j) {
            Check(bool(gc.Make<Node>(j)));
        }
    }
    gc.Collect();
    gc.Collect();

    /*
     * Only roots contribute to the pending queue, even on the first full sweep.
     */
    const auto stats = heap.Stats();
    Check(stats.live_ == roots.Size() && stats.cycles_ == 2);
    Check(!stats.parallel_cycles_ && !stats.helper_blocks_);
    for (std::size_t i = 0; i < roots.Size(); ++i) {
        Check(roots.Get(i)->value_ == i);
    }
}

/**
 * @brief A request submitted after snapshot capture must be serviced after an inline cycle.
 */
void CheckFollowUp() {
    /*
     * An unattached requester cannot delay either pause on the main thread.
     */
    Heap   heap(32 * 1024 * 1024);
    Thread gc(heap);
    auto   root = gc.Make<Node>(42);
    for (std::size_t i = 0; i < 32768; ++i) {
        /*
         * Keep the coordinator tracing while the requester observes the snapshot.
         */
        auto next = gc.Make<Node>(i);
        next.Set(root);
        root = std::move(next);
    }

    /*
     * Bound the wait even when the request races completion of the inline cycle.
     */
    const auto  limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    std::thread requester([&] {
        while (!heap.Stats().pauses_) {
            Check(std::chrono::steady_clock::now() < limit);
            std::this_thread::yield();
        }
        heap.RequestCollection();
    });
    gc.Collect();
    gc.CallNative([&] {
        requester.join();
        while (heap.Stats().cycles_ < 2) {
            Check(std::chrono::steady_clock::now() < limit);
            std::this_thread::yield();
        }
    });
    Check(heap.Stats().live_ == 32769 && root->value_ == 32767);

    /*
     * With no intervening poll, a burst can enter at most two epochs.
     */
    const auto before = heap.Stats().cycles_;
    for (std::size_t i = 0; i < 10000; ++i) {
        gc.RequestCollection();
    }
    gc.Collect();

    /*
     * The final request may share an idle snapshot or follow the first claimed one.
     */
    const auto cycles = heap.Stats().cycles_ - before;
    Check(cycles >= 1 && cycles <= 2);
}

/**
 * @brief Races weak promotion with removal of the final strong edge and a subsequent sweep.
 */
void CheckSharedReaders() {
    /*
     * A promoted object must keep its child alive even across a second handshake.
     */
    Heap                   heap(16 * 1024 * 1024);
    Thread                 gc(heap);
    auto                   anchor = gc.Make<Node>(1);
    const Persistent<Node> shared(anchor);
    auto                   parent = gc.Make<Node>(2);
    Check(parent.Emplace(3));
    anchor.Set(parent);
    const auto weak = parent.Weaken();
    parent.Reset();

    /*
     * Readers borrow the same stable handles and own separate intrusive root lists.
     */
    std::atomic<unsigned>      ready{0};
    std::array<std::thread, 4> readers;
    for (auto& reader : readers) {
        reader = std::thread([&] {
            Thread child(heap);
            Check(weak.Lock(child).Get()->value_ == 3);
            ++ready;
            for (unsigned i = 0; i < 20000; ++i) {
                Check(shared.Lock(child)->value_ == 1);

                /*
                 * A successful promotion must protect the entire graph through collection.
                 */
                auto local = weak.Lock(child);
                if (!local) {
                    Check(!weak.Lock(child));
                    break;
                }
                if (i % 2048 == 0) {
                    child.Collect();
                }
                Check(local->value_ == 2 && local.Get()->value_ == 3);
            }
        });
    }
    while (ready != readers.size()) {
        gc.Poll();
    }
    anchor.Clear();
    for (unsigned i = 0; i < 12; ++i) {
        gc.Collect();
    }
    gc.CallNative([&] {
        for (auto& reader : readers) {
            reader.join();
        }
    });
    gc.Collect();
    Check(!weak.Lock(gc) && heap.Stats().live_ == 1);
}

/**
 * @brief Stresses duplicate discovery, private work donation and concurrent weak promotion.
 */
void CheckParallel() {
    /*
     * The same graph must remain exact with one marker or multiple workers.
     */
    using Fixture::WideNode;
    for (std::size_t workers : {1u, 4u}) {
        Heap   heap(32 * 1024 * 1024, 0, workers);
        Thread gc(heap);
        auto   roots = gc.MakeBatch<WideNode>(768);
        for (std::size_t i = 0; i < roots.Capacity(); ++i) {
            Check(roots.Emplace());
        }

        /*
         * Keep an additional root overlapping the first bitmap word.
         */
        auto anchor = roots.Get(0);
        for (std::size_t i = 0; i < 520; ++i) {
            /*
             * Children are accessible only through the wide root. Each links back.
             */
            auto child = gc.Make<WideNode>();
            child.Set(anchor);
            anchor.Set(child, i);
        }
        for (std::size_t i = 1; i < roots.Size(); ++i) {
            /*
             * All markers compete to discover a common child.
             */
            auto parent = roots.Get(i);
            parent.Set(anchor.Get(519));
            parent.Set(roots.Get((i + 1) % roots.Size()), 1);
        }

        /*
         * A repeated weak promotion observes the common child without retaining it.
         */
        auto weak = anchor.Get(519).Weaken();
        for (unsigned pass = 0; pass < 4; ++pass) {
            gc.Collect();
            Check(heap.Stats().live_ == roots.Size() + 520 && weak.Lock(gc).Get());
        }
        if (workers == 1) {
            Check(!heap.Stats().helper_blocks_);
        } else {
            Check(heap.Stats().parallel_cycles_ && heap.Stats().helper_blocks_);
        }

        /*
         * Concurrent mutation races SATB logging with both private and global scanning.
         */
        auto job = gc.Spawn(anchor, [&weak](Thread& child, Local<WideNode>& local) {
            /*
             * Race batch reuse with snapshots on the parent.
             */
            auto values = child.MakeBatch<int>(1024);
            for (int n = 0; n < 80; ++n) {
                Check(values.Generate([n](std::size_t) noexcept { return n; }));
                for (std::size_t i = 0; i < 256; ++i) {
                    local.Set(weak.Lock(child), i);
                }
                Check(values[1023] == n);
                values.Clear();
            }
        });
        for (int n = 0; n < 8; ++n) {
            gc.Collect();
        }
        job.Join();
        gc.Collect();
        Check(heap.Stats().live_ == roots.Size() + 264);
        roots.Clear();
        anchor.Reset();
        gc.Collect();
        Check(!weak.Lock(gc) && heap.Stats().reserved_bytes_ == 0);
    }
}

/**
 * @brief Keeps a native call blocked until a second thread finishes several cycles.
 */
void CheckNative() {
    /*
     * The managed caller owns the only strong reference during the wait.
     */
    Heap       heap;
    Thread     thread(heap);
    auto       root = Local<Node>::Make(thread, 912);
    Weak<Node> weak(root);
    const auto result = thread.CallNative([&] {
        /*
         * A callback attaches separately while the original context stays frozen.
         */
        std::thread worker([&] {
            Thread callback(heap);
            for (int i = 0; i < 12; ++i) {
                callback.Collect();
                Check(weak.Lock(callback)->value_ == 912);
            }
        });
        worker.join();
        return 47;
    });
    Check(result == 47 && root->value_ == 912 && heap.Stats().cycles_ == 12);
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        thread.CallNative([] { throw 19; });
    } catch (int error) {
        Check(error == 19);
    }
    thread.Collect();
    Check(root->value_ == 912);
#endif
}

/**
 * @brief Stresses competing atomic writers, weak promotions and explicit requests.
 */
void CheckWriters() {
    /*
     * Writers race on both slots while the main thread drives fresh snapshots.
     */
    Heap                       heap(512 * 1024);
    Thread                     thread(heap);
    auto                       root = Local<Node>::Make(thread, 1);
    Persistent<Node>           published(root);
    std::array<std::thread, 4> writers;
    std::atomic<unsigned>      ready{0};
    for (auto& writer : writers) {
        writer = std::thread([&] {
            /*
             * Locking the persistent root creates a thread-private local.
             */
            Thread context(heap);
            auto   owner = published.Lock(context);
            ++ready;
            for (unsigned i = 1; i <= 80000; ++i) {
                /*
                 * Publish a fully initialized back edge before racing the next writer.
                 */
                auto item = Local<Node>::Make(context, i);
                item.Store(&Node::links_, owner);
                owner.Store(&Node::links_, item, i % 2);

                /*
                 * A different writer may already have replaced our node.
                 */
                auto seen = owner.Load(&Node::links_, i % 2);
                Check(seen->value_ > 0 && seen.Load(&Node::links_)->value_ == 1);
                if (i % 4000 == 0) {
                    /*
                     * The local must keep the weak promotion valid across this cycle.
                     */
                    Weak<Node> weak(seen);
                    context.Collect();
                    Check(weak.Lock(context)->value_ == seen->value_);
                }
            }
        });
    }
    while (ready != writers.size()) {
        thread.Poll();
    }
    for (int i = 0; i < 25; ++i) {
        thread.Collect();
    }
    thread.CallNative([&] {
        for (auto& writer : writers) {
            writer.join();
        }
    });
    thread.Collect();
    Check(heap.Stats().live_ == 3);
}
#endif

}

/**
 * @brief Runs the same graph checks on hosted and threadless builds.
 * @return Zero after every invariant has passed.
 */
int main() {
    CheckBatch();
    CheckPartialBatch();
    CheckRecycling();
    CheckSimpleApi();
    CheckScopeExit();
    CheckPageReuse();
    CheckEmplaceFailure();
    CheckRequests();
    CheckGraph();
    CheckModel();
    CheckRootWords();
    CheckLocalRelease();
    CheckDeepGraph();
    CheckBudget();
#if !MEMORA_SINGLE_THREAD
    CheckTasks();
    CheckSparseMarking();
    CheckFollowUp();
    CheckSharedReaders();
    CheckParallel();
    CheckNative();
    CheckWriters();
#endif
    std::puts("Memora checks passed");
    return 0;
}
