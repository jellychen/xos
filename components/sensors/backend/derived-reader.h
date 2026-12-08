/**
 * @file derived-reader.h
 * @brief Adapts a physical sensor stream to a derived sensor kind.
 */

#ifndef XOS_SENSORS_BACKEND_DERIVED_READER_H
#define XOS_SENSORS_BACKEND_DERIVED_READER_H

#include "../kind.h"
#include "../reader.h"

#include <memory>

namespace XOS::Sensors::Detail {

/**
 * @brief Owns a physical source and transforms its readings.
 */
class DerivedReader final : public Reader {
public:

    /**
     * @brief Takes ownership of a physical input stream.
     * @param kind Desired derived result.
     * @param source Open accelerometer or illuminance stream.
     */
    DerivedReader(Kind kind, std::unique_ptr<Reader> source) noexcept;

    /**
     * @brief Converts the next reading when one is available.
     * @return Derived reading, empty result or source error.
     */
    [[nodiscard]] Result<std::optional<Reading>> Poll() override;

private:

    /**
     * @brief Derived quantity and its physical source.
     */
    Kind                    kind_;
    std::unique_ptr<Reader> source_;
};

}  // namespace XOS::Sensors::Detail

#endif
