/**
 * @file position-feed.h
 * @brief Adapts an external receiver or host location event source into a request provider.
 */

#ifndef XOS_LOCATION_POSITION_FEED_H
#define XOS_LOCATION_POSITION_FEED_H

#include "request-options.h"

#include <memory>
#include <string_view>

namespace XOS::Location {

namespace Detail {
struct FeedState;
}

/**
 * @brief Holds the latest external fix and supplies it to concurrent requests.
 * @details Copies share the same feed. Threaded builds allow publication from any thread.
 */
class PositionFeed {
public:

    /**
     * @brief Create an empty feed.
     * @throws std::bad_alloc If storage cannot be allocated.
     */
    PositionFeed();

    /**
     * @brief Publish a fix when its coordinates and time are valid.
     * @param position External fix with a UTC timestamp at most one second ahead of the system
     * clock.
     * @return True for a valid fix, including fixes older than the one already stored.
     */
    bool Publish(const Position& position) const;

    /**
     * @brief Decode a GPS report and publish the resulting fix on success.
     * @param sentence One complete checksummed NMEA sentence.
     * @details Matching NMEA reports can add missing measurements to the cached fix.
     * @return Position decoded from the supplied sentence or a typed failure.
     */
    [[nodiscard]] PositionResult PublishNmea(std::string_view sentence) const;

    /**
     * @brief Create a provider that retains this feed after the handle is destroyed.
     * @return Callable for RequestOptions::provider_.
     * @throws std::bad_alloc If provider storage cannot be allocated.
     */
    [[nodiscard]] PositionProvider MakeProvider() const;

private:

    /**
     * @brief Shared storage retained by the publisher and all derived providers.
     */
    std::shared_ptr<Detail::FeedState> state_;
};

}  // namespace XOS::Location

#endif  // XOS_LOCATION_POSITION_FEED_H
