/**
 * @file scripter-test.cc
 * @brief Executes Python modeling calls in host-owned interpreters and checks native results.
 */

#include <scripter/scripter.h>

#ifdef TS_HAS_SOUP
#include <soup/embedded/shapes.h>
#include <soup/soup.h>
#endif

#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace XOS;

/**
 * @brief Exercises package ownership and callable lifetime without a global interpreter.
 * @return Native function kept alive across destruction of its registration context.
 * @throws std::exception If name isolation or Python dispatch fails.
 */
Python::Object RetainFunction() {
    Python::Interpreter vm;
    TS::Scripter::Bind(vm, "host.model");
    vm.Run("from host.model.base import distance");
    try {
        TS::Scripter::Bind(vm, "host.model");
        throw std::runtime_error("duplicate registration replaced existing Python classes");
    } catch (const std::invalid_argument&) {
    }
    return vm.Get("distance");
}

#ifdef TS_HAS_SOUP
/**
 * @brief Verifies that callbacks return actual kernel instances and preserve native ownership.
 * @param vm Interpreter already bound to the default package.
 * @param types Native classes of this interpreter.
 * @throws std::exception On a conversion, identity or ownership failure.
 */
void CheckSharing(Python::Interpreter& vm, const TS::Scripter::Types& types) {
    auto native = std::make_shared<TS::Soup>();
    TS::SoupShapes::Cube(native.get(), 2, 2, 2);
    std::weak_ptr<TS::Soup> observer = native;
    vm.Bind("native", types.soup_.Wrap(native));
    if (vm.Get<std::shared_ptr<TS::Soup>>("native") != native) {
        throw std::runtime_error("native polygon identity changed");
    }
    native.reset();
    vm.Run("assert native.face_count == 6\ndel native");
    vm.CollectGarbage();
    if (!observer.expired()) {
        throw std::runtime_error("Python retained an unreachable model");
    }
}
#endif

/**
 * @brief Checks ownership and runs the package matrix for the active component set.
 * @throws std::exception For a failed assertion or binding error.
 */
void CheckPackages() {
    auto                function = RetainFunction();
    Python::Interpreter vm;
    const auto          types = TS::Scripter::Bind(vm);
    TS::Scripter::Bind(vm, "host.model");
    vm.Bind("retained", function);
    vm.Bind("expected_modules", std::string(TS_SCRIPTER_TEST_MODULES));
    vm.Run(R"py(
import turbo_shape as ts
from host.model import base
assert ts.base.concurrency() >= 1
assert retained((0,0,0), [0,3,4]) == base.distance([0,0,0], [3,0,4]) == 5
assert ts.base.cross((1,0,0), (0,1,0)) == (0,0,1)
assert ts.base.dot((1,2,3), (0,0,1)) == 3
assert sorted(set(ts.__all__)) == ts.__all__
)py");
#ifdef TS_HAS_SOUP
    CheckSharing(vm, types);
#else
    static_cast<void>(types);
#endif
    vm.RunFile(TS_SCRIPTER_TEST_PATH);
}

}

/**
 * @brief Reports the Python traceback or the corresponding native test failure.
 * @return Zero only after both the Python and C++ checks pass.
 */
int main() {
    try {
        CheckPackages();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
