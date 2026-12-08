/**
 * @file test-observer-list.cc
 * @brief Exercises Common's observer contracts.
 */

#include "../../../../common/diagnostics/check.h"
#include "../../../../common/observer/list.h"

#include <stdexcept>
#include <vector>

namespace XOS::Common::Tests {

/**
 * @brief Verify observers can remove and add registrations during nested notification.
 */
void TestObservers() {
    int                            first  = 1;
    int                            second = 2;
    int                            third  = 3;
    XOS::Common::ObserverList<int> observers;
    CHECK(observers.Add(first) && observers.Add(second));
    CHECK(!observers.Add(first));

    // The outer notification skips a removed observer. The nested visit sees a new observer.
    std::vector<int> observed;
    observers.Notify([&](int& value) {
        observed.push_back(value);
        CHECK(observers.Remove(second));
        CHECK(observers.Add(third));
        observers.Notify([&](int& nested) { observed.push_back(nested); });
    });
    CHECK((observed == std::vector<int>{1, 1, 3}));

    // Unwinding must restore the traversal state and allow a new registration.
    try {
        observers.Notify([&](int& value) {
            CHECK(observers.Remove(value));
            throw std::runtime_error("observer failure");
        });
    } catch (const std::runtime_error&) {
    }
    CHECK(observers.Add(first));
    observed.clear();
    observers.Notify([&](int& value) { observed.push_back(value); });
    CHECK((observed == std::vector<int>{3, 1}));
    CHECK(!observers.Remove(second));
    CHECK(observers.Remove(third));
    observed.clear();
    observers.Notify([&](int& value) { observed.push_back(value); });
    CHECK(observed == (std::vector<int>{1}));
}

}  // namespace XOS::Common::Tests
