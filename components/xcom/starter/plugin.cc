/**
 * @file plugin.cc
 * @brief Exports a starter counter from a native XCOM plugin.
 */

#include "component-ids.h"
#include "counter.h"
#include "counter-impl.h"
#include "components/xcom/xcom.h"

namespace XcomStarter {
namespace {

using namespace XOS::Xcom;

/**
 * @brief Exposes the ordinary C++ counter through the native plugin interface.
 */
using CounterComponent = Component<CounterImpl, Counter>;

/**
 * @brief Contract names used to create a counter.
 */
constexpr const char* kAliases[]{kCounterContract};

/**
 * @brief Factory registrations provided by the starter plugin.
 */
constexpr XcomClass kClasses[]{MakeClass<CounterComponent>(kCounterClassId, kAliases)};

/**
 * @brief Immutable descriptor returned to the host during ABI negotiation.
 */
constexpr XcomModule kModule = MakeModule(kModuleId, kClasses);

}  // namespace
}  // namespace XcomStarter

/**
 * @brief Export the plugin's factories for a compatible host.
 * @param abiVersion Requested XCOM ABI version.
 * @return Borrowed descriptor or null if the version is unsupported.
 */
XCOM_MODULE_ENTRY(uint32_t abiVersion) XCOM_NOEXCEPT {
    return abiVersion == XCOM_ABI_VERSION ? &XcomStarter::kModule : nullptr;
}
