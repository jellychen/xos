/**
 * @file thread-fence.h
 * @brief Provides explicit release and acquire fences for shared state.
 */

#ifndef TS_BASE_PARALLEL_THREAD_FENCE_H
#define TS_BASE_PARALLEL_THREAD_FENCE_H

#include "base/require.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Provides explicit release and acquire fences for shared state.
 */
class ThreadFence final {
public:

    /**
     * @brief Publishes the supplied value.
     */
    static void Store();

    /**
     * @brief Reads the current value.
     */
    static void Load();
};

}

#endif
