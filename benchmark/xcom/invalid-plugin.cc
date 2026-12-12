/**
 * @file invalid-plugin.cc
 * @brief Provides native libraries that fail at different stages of XCOM loading.
 */

#include "components/xcom/id.h"
#include "components/xcom/module-descriptor.h"

#if defined(XCOM_TEST_FOREIGN)
/**
 * @brief Export an unrelated function from an otherwise valid native library.
 * @return Constant fixture value.
 */
XCOM_EXTERN_C XCOM_EXPORT int XCOM_CALL UnrelatedFunction() noexcept {
    return 1;
}
#elif defined(XCOM_TEST_DATA)
extern "C" {
/**
 * @brief A same-name data symbol that a loader must never invoke as code.
 */
XCOM_EXPORT int XcomGetModule = 0;
}
#else
/**
 * @brief Reject the host ABI or offer a class lacking a callable factory.
 * @param abiVersion Version requested by the host.
 * @return A malformed descriptor or null.
 */
XCOM_MODULE_ENTRY(uint32_t abiVersion) XCOM_NOEXCEPT {
#if defined(XCOM_TEST_INCOMPATIBLE)
    static_cast<void>(abiVersion);
    return nullptr;
#else
    /**
     * @brief Structurally present class with an invalid factory.
     */
    static constexpr XcomClass kClass{
        XOS::Xcom::MakeId("a63b8d7a-aed7-4a75-977c-95462c4aca52"), 0, nullptr, nullptr};

    /**
     * @brief The header and IDs alone are sufficient to pass the initial ABI check.
     */
    static constexpr XcomModule kModule{
        XCOM_ABI_VERSION,
        sizeof(XcomModule),
        XOS::Xcom::MakeId("e490eff0-1ea4-4d97-8130-17ec9abd29de"),
        1,
        &kClass};
    return abiVersion == XCOM_ABI_VERSION ? &kModule : nullptr;
#endif
}
#endif
