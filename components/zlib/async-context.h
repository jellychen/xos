/**
 * @file async-context.h
 * @brief Declares the worker and reply destinations for codec callbacks.
 */

#ifndef NXR_COMPONENTS_ZLIB_ASYNC_CONTEXT_H
#define NXR_COMPONENTS_ZLIB_ASYNC_CONTEXT_H

#include "../../common/thread/run-loop.h"
#include "../../common/thread/task-runner.h"

namespace XOS::Zlib {

/**
 * @brief Borrows task destinations during submission of a codec operation.
 */
struct AsyncContext {
    /**
     * @brief Worker pool receiving the codec work.
     */
    Common::TaskRunner& worker_;

    /**
     * @brief Reply loop owned by the submitting thread.
     */
    Common::RunLoop& origin_;
};

}  // namespace XOS::Zlib

#endif
