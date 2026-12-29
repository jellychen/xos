/**
 * @file data-request.h
 * @brief Identify a pending row request and reject stale deliveries.
 */

#ifndef XOS_UI_VIEW_MODEL_DATA_REQUEST_H
#define XOS_UI_VIEW_MODEL_DATA_REQUEST_H

#include "data-model.h"

namespace XOS::UI {

/**
 * @brief Identify a pending row request and reject stale deliveries.
 */
struct DataModel::Request {
private:

    friend class DataModel;

    /**
     * @brief Weak reference to the order so the data request does not extend its lifetime.
     */
    std::weak_ptr<const Order> order_;

    /**
     * @brief Request sequence number used to reject late replies.
     */
    std::uint64_t serial_ = 0;
};

}  // namespace XOS::UI

#endif  // XOS_UI_VIEW_MODEL_DATA_REQUEST_H
