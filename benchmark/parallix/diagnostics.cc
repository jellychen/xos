/**
 * @file diagnostics.cc
 * @brief Verify observable kernel messages, ordering and bounded log storage.
 */

#include "diagnostics.h"

#include "comparison.h"
#include <parallix/core/nodes/atomic.h>
#include <parallix/core/nodes/diagnostic.h>
#include <parallix/core/nodes/tile.h>
#include <parallix/core/nodes/warp.h>
#include <parallix/core/task-graph.h>

#include <algorithm>
#include <array>
#include <csignal>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace XOS::Parallix {

namespace {

/**
 * @brief Redirect synchronous messages for one test and restore the stream on failure.
 * @tparam Run Device invocation callback.
 * @param run Work submitted to the selected computer.
 * @return Captured standard output bytes.
 * @throws std::exception Propagates execution errors.
 */
template <typename Run>
std::string Capture(Run run) {
    std::ostringstream output;
    auto*              prior = std::cout.rdbuf(output.rdbuf());
    try {
        run();
    } catch (...) {
        std::cout.rdbuf(prior);
        throw;
    }
    std::cout.rdbuf(prior);
    return output.str();
}

/**
 * @brief Ensure invalid format strings never reach the host formatter.
 * @throws std::runtime_error For a missed validation error.
 */
void CheckFormats() {
    const auto reject = [](const auto& body) {
        try {
            (void)Kernel([&] {
                Buffer("out").Store(Tid(), Constant(0));
                body();
            });
        } catch (const std::logic_error&) {
            return;
        }
        throw std::runtime_error("Malformed diagnostic accepted");
    };
    for (const auto* format :
         {"%",
          "%n",
          "%s",
          "%*u",
          "%lu",
          "%p",
          "%1024u",
          "%.500u",
          "%0c",
          "%#u",
          "%+u",
          "%1$u",
          "%f",
          "%u %u",
          "unused"}) {
        reject([&] { Printf(format, {UInt(1)}); });
    }
    reject([] { Printf("%u", {Constant(1)}); });
    reject([] { Printf("%i"); });
    reject([] { Printf("%s", {Constant(1)}); });
    reject([] { Printf("", std::vector<Value>(33, UInt(1))); });
    reject([] { Print(Input("bad")); });
    reject([] { ExpectNear(UInt(1), UInt(2)); });
    reject([] { ExpectNear(Constant(1), Constant(2), UInt(1)); });
    reject([] { (void)Exercised::ApplyComponents("printf", std::array{UInt(1)}); });
    reject([] { (void)Exercised::ApplyComponents("printf", std::span<const Value>{}); });
    reject([] { (void)Exercised::ApplyComponents("expect_near", std::array<Value, 4>{}); });
}

#if defined(SIGTRAP) && !defined(_MSC_VER)
/*
 * The controlled one-group launch runs on the calling thread. Keep
 * the temporary handler restricted to signal-safe scalar operations.
 */
volatile std::sig_atomic_t traps = 0;

/**
 * @brief Detect both a missing breakpoint and repeated traps in tail lanes.
 * @param signal Delivered signal number.
 */
void CatchTrap(int signal) {
    if (signal == SIGTRAP) {
        traps = traps == 0 ? 1 : 2;
    }
}
#endif

/**
 * @brief Check execution, rejection and resumption of actual debug instructions.
 * @param computer Current device under test.
 * @throws std::runtime_error If a backend silently ignores a breakpoint.
 */
void TestBreakpoint(const Computer& computer) {
    const auto kernel  = BreakpointProbe();
    const auto backend = computer.Target().backend_;
    const bool host =
        backend == Backend::CPU || backend == Backend::CPU_JIT || backend == Backend::CPP_JIT_LLVM;
    std::array<float, 2> armed{1, 2}, resumed{-1, -1};
    const auto           run = [&] { computer.Run(kernel, {armed, resumed}); };
    if (!host && backend != Backend::CUDA) {
        try {
            run();
        } catch (const std::invalid_argument& error) {
            if (std::string_view(error.what()).find("breakpoint") != std::string_view::npos &&
                resumed == std::array<float, 2>{-1, -1}) {
                return;
            }
            throw;
        }
        throw std::runtime_error("Unsupported device ignored a breakpoint");
    }
    /*
     * Only positive input reaches CUDA. No GPU debug trap is armed in
     * an unattended test. On a POSIX host catch the synchronous trap,
     * restore the prior handler and require execution to resume.
     */
    run();
    if (resumed != std::array<float, 2>{2, 2}) {
        throw std::runtime_error("Inactive breakpoint changed the output");
    }
#if defined(SIGTRAP) && !defined(_MSC_VER)
    if (host) {
        auto prior = std::signal(SIGTRAP, CatchTrap);
        if (prior == SIG_ERR) {
            throw std::runtime_error("Cannot install temporary trap handler");
        }
        traps    = 0;
        armed[1] = -1;
        resumed.fill(-1);
        try {
            run();
        } catch (...) {
            std::signal(SIGTRAP, prior);
            throw;
        }
        std::signal(SIGTRAP, prior);
        if (traps != 1 || resumed != std::array<float, 2>{2, 2}) {
            throw std::runtime_error("Breakpoint count or resumption mismatch");
        }
    }
#endif
}

}  // namespace

/**
 * @brief Record a guarded breakpoint with an inactive partial workgroup.
 * @param names Optional inventory of exercised Warp names.
 * @return Kernel requiring real debugger support at execution.
 * @throws std::logic_error For invalid graph operations.
 */
Kernel BreakpointProbe(std::set<std::string_view>* names) {
    return Kernel([&] {
        const auto x     = Input("armed")[Tid()];
        const auto first = TileBroadcast(x);
        If(x <= 0.0f, [&] {
            if (names) {
                names->insert("breakpoint");
            }
            if (!Exercised::ApplyComponents("breakpoint", {}).empty()) {
                throw std::logic_error("Unexpected breakpoint result");
            }
        });
        Buffer("resumed").Store(Tid(), first + 1.0f);
    });
}

/**
 * @brief Record output, graph ordering, tail masking and overflow probes.
 * @param names Optional inventory of exercised Warp names.
 * @return One graph for each diagnostic test.
 * @throws std::logic_error For invalid graph operations.
 */
std::vector<Kernel> DiagnosticProbes(std::set<std::string_view>* names) {
    const auto apply = [&](std::string_view name, std::initializer_list<Value> args) {
        if (names) {
            names->insert(name);
        }
        if (!Exercised::ApplyComponents(name, args).empty()) {
            throw std::logic_error("Diagnostic unexpectedly returned a value");
        }
    };
    std::vector<Kernel> programs;

    /*
     * The first emission is inside a branch. A single active lane gives
     * a stable transcript matching the original Warp kernel byte for byte.
     */
    programs.push_back(Kernel([&] {
        const auto t = Tid(), x = Input("x");
        If((t ^ UInt(1)) < UInt(1), [&] {
            const auto v = x[t];
            apply("print", {Warp::Text("begin")});
            apply("print", {v});
            apply("print", {UInt(42)});
            apply("print", {v < 0.0f});
            apply("print", {v, Constant(0), Constant(4.5f)});
            apply("printf", {Warp::Text("lane %u %+.2f 0x%04x %%\n"), t, v, UInt(255)});
            ForRange(UInt(2), [&](Value j) { apply("printf", {Warp::Text("step %d\n"), j}); });
            apply("expect_near", {v, v});
            apply("expect_near", {v, v + 0.5f, Constant(0.5f)});
            apply("expect_near", {v, Constant(0)});
            apply(
                "expect_near",
                {v, Constant(1), Constant(3), v, Constant(1), Constant(4), Constant(0.25f)});
            apply("print", {Warp::Text("end")});
        });
    }));

    /*
     * Declare user atomic storage after an inner emission. Its slot must
     * remain first even when a later task reuses the shared log.
     */
    programs.push_back(Kernel([] {
        If(Tid() < UInt(1), [] { Printf("%s", {Warp::Text("tick%")}); });
        const auto count = AtomicBuffer("count", 1);
        If(Tid() < UInt(1), [&] {
            const auto old = AtomicAdd(count, UInt(0), UInt(1));
            Printf("%u\n", {old});
        });
    }));
    programs.push_back(Kernel([] {
        const auto x     = Input("x")[Tid()];
        const auto value = TileBroadcast(x);
        Printf("%u %.0f\n", {Tid(), value});
    }));
    programs.push_back(Kernel([] { Print("x"); }));
    return programs;
}

/**
 * @brief Compare a Warp transcript and check parallel delivery and replay.
 * @param computer Selected backend.
 * @throws std::runtime_error For invalid references or inconsistent device results.
 */
void TestDiagnostics(const Computer& computer) {
    CheckFormats();
    TestBreakpoint(computer);
    std::ifstream     input("benchmark/parallix/diagnostic-reference.txt");
    const std::string expected(std::istreambuf_iterator<char>{input}, {});
    if (expected.empty()) {
        throw std::runtime_error("Missing Warp diagnostic reference");
    }
    const auto           graphs = DiagnosticProbes();
    std::array<float, 3> x{100, -1.25f, 200};
    const auto           actual = Capture([&] { computer.Run(graphs[0], {x}); });
    if (actual != expected) {
        throw std::runtime_error("Warp diagnostic mismatch: " + actual);
    }
    for (std::size_t i = 0; i < actual.size(); i += 4) {
        std::uint32_t word = 0;
        for (unsigned j = 0; j < 4 && i + j < actual.size(); ++j) {
            word |= std::uint32_t(static_cast<unsigned char>(actual[i + j])) << (j * 8);
        }
        ObserveWord("diagnostic.bytes", word);
    }

    /*
     * Replay must preserve the ordering across distinct programs and
     * must start each new submission with an empty log.
     */
    TaskGraph replay({graphs[0], graphs[1]});
    replay.Repeat(2);
    std::array<std::uint32_t, 1> state{};
    const auto trace = Capture([&] { computer.Run(replay, {x}, {}, {}, {state}); });
    if (trace != expected + "tick%0\n" + expected + "tick%1\n" || state[0] != 2) {
        throw std::runtime_error("Diagnostic replay order or user atomic binding mismatch");
    }
    ObserveWord("diagnostic.counter", state[0]);

    /*
     * Check entry integrity without imposing a cross-thread scheduling
     * order. A partial second workgroup may only emit three records.
     */
    std::array<float, 67> values{};
    values[0]  = 5;
    values[64] = 17;
    std::istringstream       stream(Capture([&] { computer.Run(graphs[2], {values}); }));
    std::array<unsigned, 67> seen{};
    std::string              line;
    while (std::getline(stream, line)) {
        std::istringstream fields(line);
        unsigned           lane, value;
        std::string        tail;
        if (!(fields >> lane >> value) || lane >= seen.size() || value != (lane < 64 ? 5u : 17u) ||
            fields >> tail) {
            throw std::runtime_error("Corrupt parallel diagnostic line");
        }
        ++seen[lane];
    }
    for (const auto count : seen) {
        if (count != 1) {
            throw std::runtime_error("Repeated or missing device diagnostic");
        }
        ObserveWord("diagnostic.lane", count);
    }

    /*
     * Refuse a partial transcript, including for dispatches without
     * any user-visible output or input binding.
     */
    bool       overflow  = false;
    const auto truncated = Capture([&] {
        try {
            computer.Run(graphs[3], Dispatch{Detail::kDiagnosticWords - 1, {}});
        } catch (const std::overflow_error&) {
            overflow = true;
        }
    });
    if (!overflow || !truncated.empty()) {
        throw std::runtime_error("Missing diagnostic overflow failure");
    }
}

}  // namespace XOS::Parallix
