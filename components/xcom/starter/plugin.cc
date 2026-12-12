/**
 * @file plugin.cc
 * @brief Exports a starter counter from a native XCOM plugin.
 */

#include "component-ids.h"
#include "counter.h"
#include "counter-impl.h"
#include "components/xcom/factory.h"

namespace XcomStarter {

/**
 * @brief Contract names used to create a counter.
 */
constexpr const char* kAliases[]{kCounterContract};

/**
 * @brief Bind the implementation to its public interface and export the module.
 */
XCOM_EXPORT_MODULE(kModuleId, XOS::Xcom::MakeClass<CounterImpl, Counter>(kCounterClassId, kAliases))

}  // namespace XcomStarter
