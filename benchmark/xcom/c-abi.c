/**
 * @file c-abi.c
 * @brief Confirms that a C consumer can use the native ABI without including C++ headers.
 */

#include "components/xcom/module-descriptor.h"
#include "counter-abi.h"

/**
 * @brief Report the C compiler's layout for the native module header.
 * @return Size of the descriptor interpreted as C.
 */
uint32_t XCOM_CALL XcomCModuleSize(void) {
    return (uint32_t)sizeof(XcomModule);
}

/**
 * @brief Invoke a generated interface from C using the same returned native handle.
 * @param interface Borrowed counter interface.
 * @return Current value of the counter.
 */
uint32_t XCOM_CALL XcomCReadCounter(const XcomInterface* interface) {
    const XOS_Xcom_Test_Counter_VTable* table =
        (const XOS_Xcom_Test_Counter_VTable*)interface->ops_;
    return table->read_(interface->object_);
}
