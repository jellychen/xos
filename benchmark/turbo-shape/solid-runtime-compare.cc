/**
 * @file solid-runtime-compare.cc
 * @brief Emits every counter, stop and observer transition for direct Rust comparison.
 */

#include <solid/runtime/work-scope.h>

#include <algorithm>
#include <atomic>
#include <iostream>
#include <stdexcept>

namespace {
using namespace XOS::TS::Solid;

/**
 * @brief Thread-safe observer for the scope transfer trace.
 */
class Observer final : public Watch {
public:

    /**
     * @brief Last bounded progress value.
     */
    std::atomic<std::size_t> done_{0};

    /**
     * @brief Signals a stop after positive progress.
     * @return Whether any unit completed.
     */
    [[nodiscard]] bool Cancelled() const noexcept override {
        return done_.load(std::memory_order_relaxed) > 0;
    }

    /**
     * @brief Records progress under the installed observer.
     * @param stage Must be the conversion stage.
     * @param done Completed units.
     * @param total Number of units.
     */
    void Progress(std::string_view stage, std::size_t done, std::size_t total) noexcept override {
        done_.store(
            stage == "converting" ? std::min(done, total) : SIZE_MAX, std::memory_order_relaxed);
    }
};

/**
 * @brief Exercises two nested operation chains with shared or repeated signals.
 * @param first Stop threshold of the counted token.
 * @param fuel Initial work budget.
 * @param actions Two composition bits followed by twelve four-bit events.
 */
void Operations(std::uint64_t first, std::uint64_t fuel, std::uint64_t actions) {
    const auto        a = CancelToken::AfterPolls(first);
    const auto        b = CancelToken::WithFuel(fuel);
    const CancelToken c;
    const auto        left  = (actions & 1) == 0 ? a.Either(b) : c.Either(a);
    const auto        right = (actions & 2) == 0 ? b.Either(c) : a.Either(c);
    const WorkScope   outer(right);
    {
        const WorkScope inner(left);
        const auto      joined = WorkScope::Current().token_.value();
        for (unsigned i = 0; i < 12; ++i) {
            switch ((actions >> (i * 4 + 2)) & 15) {
            case 1:  a.Cancel(); break;
            case 2:  b.Cancel(); break;
            case 3:  c.Cancel(); break;
            case 4:  joined.Cancel(); break;
            case 5:  a.Reset(); break;
            case 6:  b.Reset(); break;
            case 7:  c.Reset(); break;
            case 8:  joined.Reset(); break;
            case 9:  (void)b.IsCancelled(); break;
            case 10: (void)a.IsCancelled(); break;
            default: break;
            }
            const bool stopped        = WorkScope::Cancelled();
            const auto [spent, limit] = joined.OutOfFuel().value_or(std::pair{0, 0});
            std::cout << stopped << ' ' << joined.IsExplicitlyCancelled() << ' '
                      << joined.Polls().value_or(UINT64_MAX) << ' ' << a.Polls().value() << ' '
                      << b.Polls().value() << ' ' << spent << ' ' << limit << ' ';
        }
    }
    std::cout << WorkScope::Cancelled() << ' ';
}

/**
 * @brief Compares parent isolation, job sharing and a temporarily silenced observer.
 * @param actions Job relationship, stop choice and progress count.
 */
void Jobs(std::uint64_t actions) {
    const Stop outer;
    const Stop inner = (actions & 4) == 0 ? Stop{} : outer;
    if (actions & 8) {
        inner.Request();
    }
    const auto      watch = std::make_shared<Observer>();
    const WorkScope observer(watch);
    const WorkScope parent(outer);
    {
        const WorkScope child(inner);
        const auto      token = WorkScope::StopToken().value();
        std::cout << token.IsCancelled() << ' ';
        switch ((actions >> 4) & 3) {
        case 0:  outer.Request(); break;
        case 1:  inner.Request(); break;
        case 2:  token.Cancel(); break;
        default: break;
        }
        const auto done = std::min<std::size_t>((actions >> 6) & 15, 8);
        WorkScope::Current().watch_->Progress("converting", done, 8);
        bool muted = false;
        {
            const WorkScope quiet(std::shared_ptr<Watch>{});
            muted = WorkScope::Current().watch_ != nullptr;
        }
        std::cout << token.IsCancelled() << ' ' << outer.IsStopped() << ' ' << inner.IsStopped()
                  << ' ' << watch->done_.load() << ' ' << muted << ' '
                  << WorkScope::Current().watch_->Cancelled() << ' ';
    }
    std::cout << WorkScope::StopToken()->IsCancelled() << '\n';
}
}

/**
 * @brief Emits ordered decimal integers without an intermediate digest.
 * @return Nonzero on incomplete input or leaked thread-local controls.
 */
int main() {
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);
    std::uint64_t first = 0, fuel = 0, actions = 0;
    while (std::cin >> first) {
        if (!(std::cin >> fuel >> actions)) {
            return 1;
        }
        Operations(first, fuel, actions);
        Jobs(actions);
        const auto context = WorkScope::Current();
        if (context.token_ || context.watch_ || context.stop_) {
            return 2;
        }
    }
    return std::cin.eof() ? 0 : 1;
}
