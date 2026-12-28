/**
 * @file solid-runtime-failure-compare.cc
 * @brief Replays guarded callbacks, thread policy and independent failure records.
 */

#include "solid/runtime/runtime.h"

#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

using namespace XOS::TS::Solid;
using Answer  = Refusable<std::uint32_t, std::string>;
using Session = GuardResult<Answer>;

/**
 * @brief Requires an invariant in release builds.
 * @param ok Condition expected to hold.
 */
void Check(bool ok) {
    if (!ok) {
        throw std::runtime_error("invalid runtime state");
    }
}

/**
 * @brief Makes a retained adapter failure with a distinct identity.
 * @param kind Stable numeric kind to preserve.
 * @return Code with explicit source class.
 */
FailureCode Code(std::uint16_t kind) {
    return {"blend", kind, "blend::original", "refusal"};
}

/**
 * @brief Prints every stored field, including the class.
 * @param code Optional retained, translated or consumed identity.
 */
void PrintCode(const std::optional<FailureCode>& code) {
    if (code) {
        std::cout << code->call_ << ',' << code->kind_ << ',' << code->operation_ << ','
                  << code->class_;
    } else {
        std::cout << '-';
    }
}

/**
 * @brief Forms an operation response under an active session guard.
 * @param mode Chosen operation action.
 * @param value Test-specific payload.
 * @return A value or typed refusal, unless the callback deliberately throws.
 */
Answer Operate(unsigned mode, std::uint32_t value) {
    Check(Runtime::IsGuarded());
    if (mode == 5 || mode == 11) {
        return std::string("declined");
    }
    if (mode == 6 || mode == 13) {
        throw std::runtime_error("panic");
    }
    if (mode == 7) {
        const auto nested =
            Runtime::GuardedRefusable("inner", "Inner", []() -> Answer { return 1u; });
        Check(nested.index() == 1);
        return std::get<1>(nested).Text();
    }
    return value;
}

/**
 * @brief Runs a refusable operation, optionally cancelled at a specific poll.
 * @param mode Operation action.
 * @param value Test-specific payload.
 */
void SessionStep(unsigned mode, std::uint32_t value) {
    const auto action = [&] {
        return Runtime::GuardedRefusable("sum", "Sum", [&] { return Operate(mode, value); });
    };
    const auto print = [](const Session& result) {
        if (result.index() == 1) {
            std::cout << "error " << std::get<1>(result).Text();
        } else if (const auto& answer = std::get<0>(result); answer.index() == 1) {
            std::cout << "refusal " << std::get<1>(answer);
        } else {
            std::cout << "ok " << std::get<0>(answer);
        }
    };
    if (mode < 8) {
        print(action());
        return;
    }
    const auto      token = CancelToken::AfterPolls(mode == 13 ? 2 : mode - 8);
    const WorkScope scope(token);
    print(action());
    std::cout << ' ' << *token.Polls();
}

/**
 * @brief Exercises the adapter records without modifying the pending session code.
 * @param mode State change or query.
 * @param value Stable code discriminator.
 */
void AdapterStep(unsigned mode, std::uint32_t value) {
    const RuntimeError mapped{RuntimeErrorKind::INVALID, "mapped"};
    const auto         code = Code(static_cast<std::uint16_t>(value % 256));
    switch (mode) {
    case 14: PrintCode(Runtime::TakeFailureCode()); break;
    case 15: Runtime::ClearFailures(); break;
    case 16: Runtime::RecordFailure(code, "断面"); break;
    case 17: Runtime::RecordFailure(code, ""); break;
    case 18: Runtime::RecordFailure(code, "invalid input: mapped"); break;
    case 19: (void)Runtime::WithCode(mapped, Code(134)); break;
    case 20: (void)Runtime::WithCode({RuntimeErrorKind::FAILED, "mapped"}, code); break;
    case 21: (void)Runtime::WithCode(mapped, {}); break;
    case 22: std::cout << Runtime::CornerEdgesNotComputed(code); break;
    case 23: std::cout << Runtime::CornerEdgesNotComputed(Code(134)); break;
    }
}

/**
 * @brief Replays one step, retaining every thread-local slot for subsequent actions.
 * @param value Pseudorandom input controlling the action and payload.
 */
void Step(std::uint32_t value) {
    const unsigned mode = (value >> 16) % 24;
    std::cout << value << ' ' << mode << ' ';
    if (mode < 2) {
        std::cout
            << (Runtime::SetThreadRigor(mode ? Rigor::FAST : Rigor::CERTIFIED) == Rigor::FAST);
    } else if (mode < 4) {
        const auto result = Runtime::Guarded("probe", [&] {
            Check(Runtime::IsGuarded());
            if (mode == 3) {
                throw std::runtime_error("boom");
            }
            return value;
        });
        if (result.index() == 1) {
            std::cout << std::get<1>(result).Text();
        } else {
            std::cout << std::get<0>(result);
        }
    } else if (mode < 14) {
        SessionStep(mode, value);
    } else {
        AdapterStep(mode, value);
    }
    Check(!Runtime::IsGuarded());
    std::cout << ' ' << (Runtime::ThreadRigor() == Rigor::FAST);
    for (const auto& code :
         {Runtime::LastFailure(),
          Runtime::FailureCodeIn("检查断面后"),
          Runtime::FailureCodeIn("断"),
          Runtime::FailureCodeFor({RuntimeErrorKind::INVALID, "mapped"}),
          Runtime::FailureCodeFor({RuntimeErrorKind::FAILED, "mapped"})}) {
        std::cout << ' ';
        PrintCode(code);
    }
    std::cout << '\n';
}

/**
 * @brief Ensures a new thread cannot observe, consume or replace its creator's records.
 */
void CheckIsolation() {
    Check(Runtime::SetThreadRigor(Rigor::FAST) == Rigor::CERTIFIED);
    Runtime::RecordFailure(Code(134), "outer");
    const auto result =
        Runtime::GuardedRefusable("outer", "Outer", []() -> Answer { return std::string("no"); });
    Check(result.index() == 0 && std::get<0>(result).index() == 1);
    std::thread worker([] {
        Check(Runtime::ThreadRigor() == Rigor::CERTIFIED);
        Check(!Runtime::LastFailure() && !Runtime::TakeFailureCode());
        Runtime::RecordFailure(Code(7), "inner");
        Check(Runtime::Guarded("inner", [] { throw 42; }).index() == 1);
    });
    worker.join();
    Check(Runtime::SetThreadRigor(Rigor::CERTIFIED) == Rigor::FAST);
    Check(Runtime::LastFailure() == Code(134));
    Runtime::ClearFailures();
    Check(Runtime::TakeFailureCode() == FailureCode{"outer", 0, "Outer"});
    Check(!Runtime::TakeFailureCode() && !Runtime::LastFailure());
}

}

/**
 * @brief Replays a deterministic sequence of successful, refused, cancelled and exceptional
 * operations.
 * @param argc Argument count including executable.
 * @param argv Optional step count.
 * @return Zero when all state invariants held.
 */
int main(int argc, char** argv) {
    std::ios::sync_with_stdio(false);
    CheckIsolation();
    const auto    count = argc == 2 ? std::stoul(argv[1]) : 100000ul;
    std::uint32_t state = 274061;
    for (unsigned long i = 0; i < count; ++i) {
        state = state * 1664525u + 1013904223u;
        Step(state);
    }
    return 0;
}
