/**
 * @file host.cc
 * @brief Loads and exercises the starter counter through the installed XCOM SDK.
 */

#include "component-ids.h"
#include "counter.h"
#include "components/xcom/xcom.h"

#include <cstdio>
#include <filesystem>
#include <string>

#if defined(XCOM_STATIC_PLUGIN)
XCOM_DECLARE_MODULE(XcomStarterEntry);
#endif

namespace {

/**
 * @brief Activate a counter and demonstrate the lifetime of an acquired plugin instance.
 * @param library Path to the built starter plugin.
 * @return Zero after activation, invocation and retirement succeed.
 */
int Run(const std::filesystem::path& library) {
    using namespace XOS::Xcom;
    using namespace XcomStarter;

    Registry    registry;
    Id          module{};
    std::string diagnostic;
#if defined(XCOM_STATIC_PLUGIN)
    static_cast<void>(library);
    auto status = registry.RegisterModule(XcomStarterEntry, module);
#else
    auto status = registry.LoadModule(library, module, &diagnostic);
#endif
    if (status != XCOM_OK) {
        std::fprintf(stderr, "Load failed (%s) %s\n", StatusName(status), diagnostic.c_str());
        return 1;
    }

    XComPtr<Counter> counter;
    status = registry.CreateInstance(kCounterContract, counter);
    if (status != XCOM_OK) {
        std::fprintf(stderr, "Activation failed (%s)\n", StatusName(status));
        return 1;
    }
    const auto initial = counter->Add(1);
    status             = registry.UnregisterModule(module);
    if (status != XCOM_OK) {
        std::fprintf(stderr, "Unregister failed (%s)\n", StatusName(status));
        return 1;
    }
    // The acquired interface still pins the plugin after new activations are disabled.
    const auto value = counter->Add(2);
    if (initial != 1 || value != 3 || registry.CreateInstance<Counter>(kCounterContract)) {
        std::fputs("The starter counter returned an unexpected result.\n", stderr);
        return 1;
    }
    std::puts("XCOM counter value: 3");
    return 0;
}

}  // namespace

#if defined(XCOM_STATIC_PLUGIN)
/**
 * @brief Run the host with the plugin linked into the executable.
 * @return Process exit status.
 */
int main() {
    return Run({});
}
#else
#if defined(_WIN32) && !defined(__CYGWIN__)
/**
 * @brief Run the host with a native Windows path.
 * @param argc Number of command-line arguments.
 * @param argv Program name and plugin path in UTF-16.
 * @return Process exit status.
 */
int wmain(int argc, wchar_t** argv) {
#else
/**
 * @brief Run the host with a native POSIX path.
 * @param argc Number of command-line arguments.
 * @param argv Program name and plugin path.
 * @return Process exit status.
 */
int main(int argc, char** argv) {
#endif
    if (argc != 2) {
        std::fputs("Usage: host <plugin-file>\n", stderr);
        return 2;
    }
    return Run(argv[1]);
}
#endif
