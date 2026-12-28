/**
 * @file random.cc
 * @brief Checks observable equivalence after every optimizer pass and native publication.
 */

#include "random-program.h"

#include "asm/opt/checkpoint.h"
#include "asm/opt/effects.h"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

namespace XOS::ASM::Benchmark {
namespace {

using Detail::Stage;

/**
 * @brief Diagnostic labels in the same order as the instrumented pass boundaries.
 */
constexpr const char* kNames[] = {
    "trim",        "locals",  "pack",  "constants", "memory", "vector",    "copies",
    "predicate",   "combine", "fold",  "strength",  "reuse",  "simplify",  "eliminate",
    "fallthrough", "prune",   "hoist", "compact",   "exit",   "registers", "result"};
static_assert(std::size(kNames) == unsigned(Stage::RESULT) + 1);

/**
 * @brief All supported optimization policies in their public numeric order.
 */
constexpr Optimization kLevels[] = {
    Optimization::NONE,
    Optimization::FAST,
    Optimization::BALANCED,
    Optimization::AGGRESSIVE};

/**
 * @brief Compares two instructions field by field, ignoring padding.
 * @param a Previously observed instruction.
 * @param b Current instruction.
 * @return True when no opcode, register or immediate changed.
 */
[[nodiscard]] bool Same(const Instruction& a, const Instruction& b) noexcept {
    return a.opcode_ == b.opcode_ && a.destination_ == b.destination_ && a.left_ == b.left_ &&
           a.right_ == b.right_ && a.value_ == b.value_;
}

/**
 * @brief Owns one case's replay buffers and cumulative counters for a worker.
 * @details Generated addresses point into working_ throughout the entire case.
 * Snapshots are restored by assignment without relocating the backing objects.
 */
struct Worker {
    /**
     * @brief Replay identity, policy and original instructions retained for diagnostics.
     */
    Word                         index_ = 0;
    Optimization                 level_ = Optimization::NONE;
    std::span<const Instruction> source_;

    /**
     * @brief Stable input words, initial effects and original observable outputs.
     */
    std::array<Word, 4> args_{};
    Effects             initial_, working_, expected_;
    Word                result_ = 0;

    /**
     * @brief Prior snapshot for counting passes that actually changed the instruction stream.
     */
    std::array<Instruction, 128> previous_{};
    std::size_t                  length_ = 0;

    /**
     * @brief Dynamic opcode visits in originals, verified boundaries and effective rewrites.
     */
    std::array<Word, kOperations>       visits_{};
    std::array<Word, std::size(kNames)> checks_{}, changes_{};
    Word                                native_ = 0;

    /**
     * @brief Restores a consistent reproducer identity and prints the first discrepancy.
     * @param phase Failed pass or execution path.
     * @param reason Validation or observation that failed.
     * @param actual Result word observed when the discrepancy was detected.
     */
    [[noreturn]] void Fail(const char* phase, const char* reason, Word actual = 0) const noexcept {
        std::fprintf(
            stderr,
            "FAILED --case %llu level=%u pass=%s reason=%s expected=%llx actual=%llx\n",
            static_cast<unsigned long long>(index_),
            unsigned(level_),
            phase,
            reason,
            static_cast<unsigned long long>(result_),
            static_cast<unsigned long long>(actual));
        for (const auto& ins : source_) {
            std::fprintf(
                stderr,
                "op=%u d=%u a=%u b=%u immediate=%llx\n",
                unsigned(ins.opcode_),
                unsigned(ins.destination_),
                unsigned(ins.left_),
                unsigned(ins.right_),
                static_cast<unsigned long long>(ins.value_));
        }
        std::exit(1);
    }

    /**
     * @brief Checks the full result and every externally visible write, including callback order.
     * @param phase Name used to identify the first failing transformation.
     * @param actual Result obtained after resetting the input state.
     */
    void Compare(const char* phase, Word actual) const noexcept {
        if (actual != result_) {
            Fail(phase, "return", actual);
        }
        if (working_.bytes_ != expected_.bytes_) {
            Fail(phase, "memory", actual);
        }
        if (working_.count_ != expected_.count_ || working_.calls_ != expected_.calls_) {
            Fail(phase, "callback", actual);
        }
        if (working_ != expected_) {
            Fail(phase, "atomic", actual);
        }
    }

    /**
     * @brief Runs a bounded interpreter replay from the original memory state.
     * @param phase Current checkpoint name.
     * @param program Borrowed instruction view, revalidated independently by Evaluate.
     * @param counts Optional pointer to the original program's dynamic counters.
     * @return Complete result word on success.
     */
    [[nodiscard]] Word EvaluateCase(
        const char*                  phase,
        std::span<const Instruction> program,
        Word*                        counts = nullptr) noexcept {
        /*
         * Generated loops execute at most five iterations. A much larger
         * limit detects a broken edge without hanging subsequent cases.
         */
        Detail::ExecutionProbe probe{1024, counts};
        Detail::probe     = &probe;
        working_          = initial_;
        Word       actual = 0;
        const auto status = Evaluate(program, args_, actual);
        Detail::probe     = nullptr;
        if (status != Status::READY) {
            Fail(phase, probe.remaining_ ? "invalid IR" : "step budget");
        }
        return actual;
    }

    /**
     * @brief Saves a private copy so a pass cannot silently mutate its own baseline.
     * @param program Borrowed instructions at a verified boundary.
     */
    void Save(std::span<const Instruction> program) noexcept {
        if (program.size() > previous_.size()) {
            Fail("snapshot", "program size");
        }
        std::copy(program.begin(), program.end(), previous_.begin());
        length_ = program.size();
    }

    /**
     * @brief Compares a complete intermediate program to the original execution.
     * @param stage Current pass or local transformation.
     * @param program Borrowed snapshot before the next pass.
     * @param targets Optional branch map used by native emission.
     */
    void
    Verify(Stage stage, std::span<const Instruction> program, const std::size_t* targets) noexcept {
        const auto id   = unsigned(stage);
        const auto name = kNames[id];
        if (targets) {
            /*
             * Evaluate resolves labels again. Check the compiler's actual
             * relocation map independently so a stale offset cannot hide.
             */
            for (std::size_t i = 0; i < program.size(); ++i) {
                if (Detail::IsBranch(program[i].opcode_)) {
                    const auto target = targets[i];
                    if (target >= program.size() || program[target].opcode_ != Opcode::LABEL ||
                        program[target].value_ != program[i].value_) {
                        Fail(name, "jump map");
                    }
                }
            }
        }
        Compare(name, EvaluateCase(name, program));
        ++checks_[id];
        if (program.size() != length_ ||
            !std::equal(program.begin(), program.end(), previous_.begin(), Same)) {
            ++changes_[id];
            Save(program);
        }
    }

    /**
     * @brief Verifies one independent program in all optimization policies.
     * @param index Global case identifier used for replay.
     * @param publish True to additionally compile and execute every native entry.
     */
    void Run(Word index, bool publish) noexcept {
        index_ = index;
        level_ = Optimization::NONE;
        RandomProgram generator;
        source_           = generator.Generate(index, working_, args_);
        initial_          = working_;
        const auto anchor = index % kOperations;
        const auto before = visits_[anchor];
        result_           = EvaluateCase("original", source_, visits_.data());
        if (visits_[anchor] == before) {
            Fail("original", "unreachable anchor");
        }
        expected_ = working_;
        for (auto level : kLevels) {
            level_ = level;
            Save(source_);
            if (publish) {
                const auto code  = CompileFunction(source_, level);
                const auto entry = code.Entry<NativeFunction>();
                if (!entry) {
                    Fail("publication", "missing entry");
                }
                working_          = initial_;
                const auto actual = entry(args_[0], args_[1], args_[2], args_[3]);
                Compare("native", actual);
                ++native_;
            } else {
                /*
                 * On systems without executable mappings use the same
                 * pass pipeline on a private writable source copy.
                 */
                std::array<Instruction, 128> copy;
                std::copy(source_.begin(), source_.end(), copy.begin());
                const auto optimized =
                    OptimizeInPlace(std::span(copy).first(source_.size()), level);
                Compare("portable", EvaluateCase("portable", optimized));
            }
        }
        source_ = {};
    }
};

/**
 * @brief Active worker for synchronous pass observations and the native callback ABI.
 */
thread_local Worker* current = nullptr;

/**
 * @brief Forwards the borrowed snapshot to this worker before any subsequent rewrite.
 * @param stage Transformation just completed.
 * @param program Current validated slots.
 * @param targets Optional relocated branch indices.
 */
void Inspect(
    Stage                        stage,
    std::span<const Instruction> program,
    const std::size_t*           targets) noexcept {
    current->Verify(stage, program, targets);
}

/**
 * @brief Parses one nonnegative decimal option without accepting an ignored suffix.
 * @param text Null-terminated command line argument.
 * @return Parsed word, terminating with a usage error on malformed input.
 */
[[nodiscard]] Word Number(const char* text) noexcept {
    Word       value  = 0;
    const auto end    = text + std::strlen(text);
    const auto parsed = std::from_chars(text, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        std::exit(2);
    }
    return value;
}

}

/**
 * @brief Records the arguments and order of each user callback before returning.
 * @param a First scalar word.
 * @param b Second scalar word.
 * @param c Third scalar word.
 * @param d Fourth scalar word.
 * @return Mix of all inputs and the ordinal of this call.
 */
Word RecordCall(Word a, Word b, Word c, Word d) noexcept {
    auto& effects = current->working_;
    if (effects.count_ == effects.calls_.size()) {
        current->Fail("callback", "unexpected call");
    }
    effects.calls_[effects.count_++] = {a, b, c, d};
    return (a + std::rotl(b, 13)) ^ (c + std::rotl(d, 37)) ^ effects.count_;
}

}

/**
 * @brief Runs a smoke test, a ten-million-program campaign or an exact replay range.
 * @param argc Number of arguments including the program name.
 * @param argv Borrowed options selecting the program numbers and publication policy.
 * @return Zero for complete coverage, one for a mismatch or two for invalid arguments.
 */
int main(int argc, char** argv) {
    using namespace XOS::ASM;
    using namespace XOS::ASM::Benchmark;
    Word first = 0, count = 4096;
    bool publish = CompileFunction({{Opcode::RETURN}}).GetStatus() == Status::READY;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        if (arg == "--stress") {
            count = 10000000;
        } else if (arg == "--case" && i + 1 < argc) {
            first = Number(argv[++i]);
            count = 1;
        } else if (arg == "--range" && i + 2 < argc) {
            first = Number(argv[++i]);
            count = Number(argv[++i]);
        } else if (arg == "--portable") {
            publish = false;
        } else {
            std::fprintf(
                stderr,
                "Usage: %s [--stress | --case ID | --range FIRST COUNT] [--portable]\n",
                argv[0]);
            return 2;
        }
    }
    if (!count || first > ~Word{0} - (count - 1)) {
        return 2;
    }

    /*
     * Workers share no program or memory buffers. Disjoint ranges can
     * be run independently while retaining identical replay identifiers.
     */
    Worker worker;
    current          = &worker;
    Detail::observer = Inspect;
    for (Word i = 0; i < count; ++i) {
        worker.Run(first + i, publish);
        if ((i + 1) % 100000 == 0) {
            std::printf("verified=%llu\n", static_cast<unsigned long long>(i + 1));
            std::fflush(stdout);
        }
    }
    Detail::observer = nullptr;
    current          = nullptr;
    const auto covered =
        std::count_if(worker.visits_.begin(), worker.visits_.end(), [](Word n) { return n != 0; });
    for (unsigned i = 0; i < std::size(kNames); ++i) {
        std::printf(
            "stage=%s checks=%llu changes=%llu\n",
            kNames[i],
            static_cast<unsigned long long>(worker.checks_[i]),
            static_cast<unsigned long long>(worker.changes_[i]));
        if (count >= 4096 && !worker.checks_[i]) {
            return 1;
        }
    }
    std::printf(
        "first=%llu programs=%llu opcodes=%u/%u native=%llu\n",
        static_cast<unsigned long long>(first),
        static_cast<unsigned long long>(count),
        unsigned(covered),
        kOperations,
        static_cast<unsigned long long>(worker.native_));
    return count >= kOperations && covered != kOperations ? 1 : 0;
}
