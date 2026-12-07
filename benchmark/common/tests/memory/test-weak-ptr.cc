/**
 * @file test-weak-ptr.cc
 * @brief Exercises weak generation ownership, base conversion and thread handoff.
 */

#include "../../../../common/memory/weak-ptr-factory.h"
#include "../../../../common/diagnostics/check.h"
#include "../../../../common/thread/waitable-event.h"

#include <chrono>
#include <memory>
#include <thread>
#include <utility>

namespace XOS::Common::Tests {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Base subobject that requires a runtime address adjustment.
 */
struct WeakTestBase {
    /**
     * @brief Value observed through the base pointer.
     */
    int value_;
};

/**
 * @brief Object with a virtual base and a factory destroyed before the rest of the target.
 */
class WeakTestTarget final : public virtual WeakTestBase {
public:

    /**
     * @brief Initialize a target whose weak handles share its factory's generation.
     * @param value Value to store in its virtual base.
     */
    explicit WeakTestTarget(int value) : WeakTestBase{value} {
    }

    /**
     * @brief Factory invalidated at the start of member destruction.
     */
    WeakPtrFactory<WeakTestTarget> factory_{this};
};

/**
 * @brief Verify generation rollover, permanent invalidation and stale virtual base conversion.
 */
void CheckGenerationsAndConversions() {
    WeakPtr<WeakTestTarget> stale;
    {
        const auto target = std::make_unique<WeakTestTarget>(47);
        auto       first  = target->factory_.GetWeakPtr();
        CHECK(first.Get() == target.get() && first->value_ == 47);
        const WeakPtr<const WeakTestTarget> qualified =
            std::as_const(target->factory_).GetWeakPtr();
        const WeakPtr<const WeakTestBase> base = qualified;
        CHECK(base.Get() == static_cast<const WeakTestBase*>(target.get()));
        CHECK((*base).value_ == 47 && target->factory_.HasWeakPtrs());

        target->factory_.InvalidateWeakPtrs();
        CHECK(first == nullptr && first.WasInvalidated() && !first.MaybeValid());
        CHECK(!base && base.WasInvalidated() && !target->factory_.HasWeakPtrs());
        first.Reset();
        CHECK(nullptr == first && !first.WasInvalidated());

        stale = target->factory_.GetWeakPtr();
        CHECK(stale && !qualified);
    }
    CHECK(stale == nullptr && stale.WasInvalidated());
    const WeakPtr<WeakTestBase> expiredBase = stale;
    CHECK(expiredBase == nullptr && expiredBase.WasInvalidated());
    const WeakPtr<const WeakTestBase> movedBase = std::move(stale);
    CHECK(!movedBase && movedBase.WasInvalidated() && !stale.WasInvalidated());

    WeakTestTarget doomed(52);
    const auto     current = doomed.factory_.GetWeakPtr();
    doomed.factory_.InvalidateWeakPtrsAndDoom();
    CHECK(!current.MaybeValid() && current.WasInvalidated() && !doomed.factory_.HasWeakPtrs());
    CHECK(!doomed.factory_.GetWeakPtr() && !std::as_const(doomed.factory_).GetWeakPtr());
}

/**
 * @brief Allow a generation to bind elsewhere once its last external handle is dropped.
 */
void CheckFirstUseAndRebinding() {
    WeakTestTarget target(63);
    auto           first = target.factory_.GetWeakPtr();
    std::thread    worker([reference = std::move(first)] {
        CHECK(reference.MaybeValid() && reference.Get()->value_ == 63);
    });
    worker.join();
    CHECK(!first && !target.factory_.HasWeakPtrs());

    const auto onOwner = target.factory_.GetWeakPtr();
    CHECK(onOwner.Get() == &target);
    target.factory_.InvalidateWeakPtrs();
    CHECK(!onOwner.MaybeValid());
}

/**
 * @brief Observe invalidation from another thread through the advisory query.
 */
void CheckCrossThreadHint() {
    WeakTestTarget target(74);
    const auto     reference = target.factory_.GetWeakPtr();
    CHECK(reference.Get() == &target);
    WaitableEvent observed(WaitableEvent::ResetMode::MANUAL);
    WaitableEvent invalidated(WaitableEvent::ResetMode::MANUAL);
    std::thread   observer([&, other = reference] {
        const WeakPtr<const WeakTestTarget> qualified = other;
        CHECK(qualified.MaybeValid());
        observed.Signal();
        CHECK(invalidated.WaitUntil(Deadline::After(5s)));
        CHECK(!qualified.MaybeValid());
      });
    CHECK(observed.WaitUntil(Deadline::After(5s)));
    target.factory_.InvalidateWeakPtrs();
    invalidated.Signal();
    observer.join();
    CHECK(reference.WasInvalidated());
}

}  // namespace

/**
 * @brief Run the weak pointer lifetime regressions.
 */
void TestWeakPtr() {
    CheckGenerationsAndConversions();
    CheckFirstUseAndRebinding();
    CheckCrossThreadHint();
}

}  // namespace XOS::Common::Tests
