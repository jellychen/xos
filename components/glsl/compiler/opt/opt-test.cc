/**
 * @file opt-test.cc
 * @brief Checks optimizer semantics, pass ordering and independent compiler lifetimes.
 */

#include "opt-condition-folding.h"
#include "opt-dead-code.h"
#include "opt-optimizer.h"
#include "opt-traversal.h"
#include "../ast/ir-arena.h"
#include "../ast/ir-nodes.h"
#include "../lexical/lexical-cxxwrap.h"
#include "../parser/parser-cxxwrap.h"
#include "../preprocesser/preprocess-cxxwrap.h"
#include "../compiler.h"
#include <array>
#include <atomic>
#include <iostream>
#include <memory_resource>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace GLSL {

namespace {

using S = IrSyntaxKind;

/**
 * @brief Reports test failures even when assertions are disabled.
 * @param result Condition that must be satisfied.
 * @param message Description to print on failure.
 */
void Check(bool result, const char* message) {
    if (!result) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Counts direct syntax nodes satisfying a predicate.
 * @param root Syntax scope under test.
 * @param matches Predicate applied to each node.
 * @return Number of matching nodes.
 */
template <typename Predicate>
std::size_t Count(const IrNode& root, Predicate matches) {
    std::size_t count = 0;
    for (auto* node = &root; node != nullptr; node = OptNextNode(root, *node)) {
        count += matches(*node);
    }
    return count;
}

/**
 * @brief Finds one function by source name.
 * @param root Translation unit.
 * @param name Source function name.
 * @return Borrowed definition, or throws if absent.
 */
const IrAggregate& FindFunction(const IrNode& root, std::string_view name) {
    for (const auto* node = root.GetChild(); node != nullptr; node = node->GetSibling()) {
        const auto* declaration = node->As<IrAggregate>();
        if (declaration != nullptr && declaration->syntax_ == S::FUNCTION_DEFINITION &&
            declaration->name_ == name) {
            return *declaration;
        }
    }
    throw std::runtime_error("Missing test function");
}

/**
 * @brief Finds occurrences of an integer constant in one syntax subtree.
 * @param root Tree to search.
 * @param value Integer constant of interest.
 * @return Number of occurrences with that payload.
 */
std::size_t CountInt(const IrNode& root, int value) {
    return Count(root, [value](const IrNode& node) {
        const auto* constant = node.As<IrConstantUnion>();
        if (constant == nullptr || constant->const_array_.Size() != 1) {
            return false;
        }
        const auto* integer = std::get_if<int>(&constant->const_array_[0].GetValue());
        return integer != nullptr && *integer == value;
    });
}

/**
 * @brief Counts control-flow nodes of one concrete family.
 * @param root Syntax tree.
 * @param kind Concrete family to count.
 * @return Number of matching nodes.
 */
std::size_t CountKind(const IrNode& root, IrNodeKind kind) {
    return Count(root, [kind](const IrNode& node) { return node.GetKind() == kind; });
}

/**
 * @brief Verifies branch/loop pruning, live effects, switch labels and specialization constants.
 */
void TestControlFlow() {
    Compiler compiler;
    compiler.UseDefaultOptimization();
    const auto* tree = compiler
                           .Compile(R"(#version 460
int effect;
int hit(){ return ++effect; }
int choose(bool dynamic){
    if (false) { effect = 991; }
    if (true) { effect = 992; }
    int x = true ? hit() : hit() + 993;
    for (effect = 994; false; ++effect) { effect = 995; }
    while (false) { effect = 996; }
    do { effect = 997; } while (false);
    if (dynamic) { return x; } else { return 0; }
    effect = 998;
}
void main(){
    switch(effect){
    case 0: break;
    case 1: effect = 999; break;
    default: effect = 1000;
    }
}
)")
                           .GetRoot();
    Check(tree != nullptr, "Control flow shader did not parse");
    const auto& function = FindFunction(*tree, "choose");
    Check(CountKind(function, IrNodeKind::LOOP) == 1, "Pre-test loop folding lost do-while");
    Check(CountKind(function, IrNodeKind::SELECTION) == 1, "Constant selections remain");
    for (const auto value : {991, 993, 995, 996, 998}) {
        Check(CountInt(function, value) == 0, "Dead branch or suffix remains");
    }
    for (const auto value : {992, 994, 997, 999, 1000}) {
        Check(CountInt(*tree, value) == 1, "Pruning removed a reachable side effect");
    }

    CompileOptions options;
    options.target_ = GLSL_TARGET_VULKAN_1_4;
    tree            = compiler
               .Compile(
                   R"(#version 450
layout(constant_id=1) const bool option = false;
void main(){ if(option) { gl_Position = vec4(16.0); } }
)",
                   options)
               .GetRoot();
    Check(
        tree != nullptr && CountKind(*tree, IrNodeKind::SELECTION) == 1,
        "A specialization constant was folded");

    options.target_ = GLSL_TARGET_SOURCE;
    options.stage_  = IrShaderStage::EShLangFragment;
    tree            = compiler
               .Compile(
                   R"(#version 460
#extension GL_EXT_demote_to_helper_invocation : require
out int color;
void main() { demote; color = 123; }
)",
                   options)
               .GetRoot();
    Check(
        tree != nullptr && CountInt(*tree, 123) == 1, "Demote incorrectly terminated control flow");
}

/**
 * @brief Configurable test handler which records order, replaces a root, or terminates the chain.
 */
class TracePass final : public OptPass {
public:

    /**
     * @brief Initializes a named tracing operation.
     * @param trace Destination sequence of handler visits.
     * @param marker Character written by this handler.
     */
    TracePass(std::string& trace, char marker) noexcept : trace_(trace), marker_(marker) {
    }

    /**
     * @brief Traces the handler call and performs its configured action.
     * @param root Root supplied by the previous handler.
     * @param arena Pool available for replacement.
     * @return Replacement, unmodified root, or null for the stop handler.
     */
    IrNode* Run(IrNode& root, IrArena& arena) const override {
        trace_ += marker_;
        if (marker_ == 'r') {
            return arena.Make<IrBranch>();
        }
        if (marker_ == 'c') {
            Check(
                root.GetKind() == IrNodeKind::BRANCH, "Handler did not receive the replaced root");
        }
        return marker_ == 's' ? nullptr : &root;
    }

private:

    /**
     * @brief Shared log of calls made by the test pipeline.
     */
    std::string& trace_;

    /**
     * @brief Handler action and log label.
     */
    char marker_;
};

/**
 * @brief Checks custom order, short circuit, and reconfiguration of the compiler instance.
 */
void TestPassChain() {
    std::string     trace;
    const TracePass replace(trace, 'r');
    const TracePass check(trace, 'c');
    const TracePass stop(trace, 's');
    Compiler        compiler;
    compiler.SetOptimizationPasses({&replace, nullptr, &check, &stop, &check});
    Check(
        !compiler.Compile("void main(){}") && compiler.GetStatus() == Compiler::Status::SUCCESS &&
            trace == "rcs",
        "Chain order, replacement, or early termination was not preserved");
    compiler.SetOptimizationPasses({});
    const auto* tree = compiler.Compile("void main(){}").GetRoot();
    Check(
        tree != nullptr && tree->GetKind() == IrNodeKind::AGGREGATE && trace == "rcs",
        "Clearing the chain did not disable optimization");
}

/**
 * @brief Counts destruction of an object with a heap-owning payload in the request pool.
 */
struct ArenaPayload {
    /**
     * @brief Initializes a payload requiring a destructor on arena reset.
     * @param destroyed Counter incremented on destruction.
     */
    explicit ArenaPayload(unsigned& destroyed) : destroyed_(destroyed), text_(4096, 'x') {
    }

    /**
     * @brief Records successful destruction before member cleanup.
     */
    ~ArenaPayload() {
        ++destroyed_;
    }

    /**
     * @brief Counter belonging to the surrounding test.
     */
    unsigned& destroyed_;

    /**
     * @brief External allocation which makes destruction necessary.
     */
    std::string text_;
};

/**
 * @brief Records destruction order, including an object made during another constructor.
 */
struct ArenaCleanupProbe {
    /**
     * @brief Records an object that may complete after a nested allocation.
     * @param order Preallocated log for destructor observations.
     * @param id Sequence number assigned on construction completion.
     * @param arena Optional owner in which to construct the preceding object.
     */
    ArenaCleanupProbe(std::vector<unsigned>& order, unsigned id, IrArena* arena = nullptr)
        : order_(order), id_(id) {
        if (arena != nullptr) {
            arena->Make<ArenaCleanupProbe>(order, id - 1);
        }
    }

    /**
     * @brief Appends this object's marker to the reserved log.
     */
    ~ArenaCleanupProbe() {
        order_.push_back(id_);
    }

    /**
     * @brief Storage owned by the test across arena resets.
     */
    std::vector<unsigned>& order_;

    /**
     * @brief Position of this object in the completed construction sequence.
     */
    unsigned id_;
};

/**
 * @brief Checks that cleanup crosses block boundaries in reverse completion order on reuse.
 */
void TestArenaCleanupOrder() {
    constexpr auto        count = 137u;
    std::vector<unsigned> order;
    order.reserve(count);
    IrArena arena;
    for (unsigned request = 0; request < 2; ++request) {
        for (unsigned id = 0; id < 63; ++id) {
            arena.Make<ArenaCleanupProbe>(order, id);
        }
        arena.Make<ArenaCleanupProbe>(order, 64, &arena);
        for (unsigned id = 65; id < count; ++id) {
            arena.Make<ArenaCleanupProbe>(order, id);
        }
        arena.Reset();
        Check(order.size() == count, "Cleanup omitted a live object");
        for (unsigned i = 0; i < count; ++i) {
            Check(order[i] == count - 1 - i, "Allocator did not destroy in reverse order");
        }
        order.clear();
    }
}

/**
 * @brief Exercises arena destructor tracking and reuse with recurring, differently sized requests.
 */
void TestArenaLifetime() {
    TestArenaCleanupOrder();
    unsigned destroyed = 0;
    {
        IrArena     arena;
        std::size_t high_water = 0;
        for (unsigned i = 0; i < 1000; ++i) {
            arena.Make<ArenaPayload>(destroyed);
            (void)arena.Resource()->allocate(i % 2 == 0 ? 32000 : 2000000);
            (void)arena.Resource()->allocate(i % 2 == 0 ? 2000000 : 32000);
            arena.Reset();
            Check(destroyed == i + 1, "Reset did not destroy live arena objects");
            if (i == 7) {
                high_water = arena.PageCount();
            }
            if (i > 7) {
                Check(
                    arena.PageCount() == high_water, "Repeated requests kept increasing pool size");
            }
        }
        arena.Make<ArenaPayload>(destroyed);
        arena.Release();
        Check(destroyed == 1001 && arena.PageCount() == 0, "Release left live objects or pages");
        arena.Make<ArenaPayload>(destroyed);
    }
    Check(destroyed == 1002, "Arena destructor did not finalize its last request");
}

/**
 * @brief Verifies that unrelated macro settings, trees and failure states stay instance-local.
 */
void TestParallelCompilers() {
    constexpr unsigned               workers = 4;
    std::array<Compiler, workers>    compilers;
    std::array<std::thread, workers> threads;
    std::atomic<bool>                correct{true};
    for (unsigned i = 0; i < workers; ++i) {
        compilers[i].UseDefaultOptimization();
        compilers[i].GetPreprocessor().AddDefine("INSTANCE_VALUE", std::to_string(810 + i));
    }
    for (unsigned i = 0; i < workers; ++i) {
        threads[i] = std::thread([&compilers, &correct, i] {
            try {
                auto& compiler = compilers[i];
                for (unsigned iteration = 0; iteration < 512; ++iteration) {
                    const auto* tree = compiler
                                           .Compile(
                                               "int value(){if(true){return INSTANCE_VALUE;}return "
                                               "900;} void main(){}")
                                           .GetRoot();
                    Check(
                        tree != nullptr && CountInt(*tree, 810 + i) == 1 &&
                            CountInt(*tree, 900) == 0,
                        "Concurrent compiler instance produced the wrong AST");
                    if (iteration % 4 == 0) {
                        Check(
                            !compiler.Compile("#error deliberate") &&
                                compiler.GetStatus() == Compiler::Status::PREPROCESSING_FAILED &&
                                !compiler.GetDiagnostics().empty(),
                            "Reuse failed to report an independent preprocessing error");
                    }
                }
            } catch (...) {
                correct.store(false, std::memory_order_relaxed);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }
    Check(
        correct.load(std::memory_order_relaxed),
        "Parallel compiler instances did not stay isolated");

    // The same objects were created on the caller thread, used by workers, and reused here.
    for (auto& compiler : compilers) {
        Check(
            static_cast<bool>(compiler.Compile("void main(){}")),
            "Compiler failed after a thread handoff");
    }
}

}

}

/**
 * @brief Runs the optimizer test suite and reports the first failure.
 */
int main() {
    try {
        GLSL::TestControlFlow();
        GLSL::TestPassChain();
        GLSL::TestArenaLifetime();
        GLSL::TestParallelCompilers();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "AST optimization, reuse and parallel compiler tests passed\n";
    return 0;
}
