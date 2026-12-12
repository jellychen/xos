/**
 * @file unsupported.cc
 * @brief Check the public storage entry headers and capability query without a database SDK.
 */

#ifdef XOS_STORE_TEST_DB
#include <components/store/db/database.h>
#include <components/store/db/table.h>
static_assert(XOS_STORE_HAS_SQLITE == 0);
namespace Storage = XOS::Db;
#else
#include <components/store/kv.h>
static_assert(XOS_STORE_HAS_LEVELDB == 0);
namespace Storage = XOS::Store;
#endif

/**
 * @brief Verify that the linked library reports a missing backend.
 * @return Zero only for the explicit unsupported status.
 */
int main() {
    static_assert(noexcept(Storage::IsCurrentSystemSupported()));
    return Storage::IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED ? 0 : 1;
}
