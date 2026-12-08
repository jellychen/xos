/**
 * @file reader.h
 * @brief Defines an open native sensor stream.
 */

#ifndef XOS_SENSORS_READER_H
#define XOS_SENSORS_READER_H

#include "error.h"
#include "reading.h"

namespace XOS::Sensors {

/**
 * @brief Owns the resources for one active sensor.
 * @details Create via Backend::Open. All calls and destruction occur on the opening thread.
 */
class Reader {
public:

    /**
     * @brief Stops the stream and releases its platform resources.
     */
    virtual ~Reader() = default;

    /**
     * @brief Obtains one immediately available sample without waiting for a new one.
     * @return A reading, an empty value while waiting, or a typed error.
     */
    [[nodiscard]] virtual Result<std::optional<Reading>> Poll() = 0;
};

}  // namespace XOS::Sensors

#endif
