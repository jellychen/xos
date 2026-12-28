/**
 * @file size.h
 * @brief Describes nominal input values for thread standards.
 * @details C++20 adaptation of SolidCore thread geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_THREADS_SIZE_H
#define TS_SOLID_THREADS_SIZE_H

#include <cstdint>
#include <string_view>

namespace XOS::TS::Solid::Threads {

/**
 * @brief Stable series identifiers in catalogue order.
 */
enum class Item : std::uint8_t {
    /**
     * @brief ISO metric coarse (M).
     */
    ISO_METRIC_COARSE,
    /**
     * @brief ISO metric fine (M).
     */
    ISO_METRIC_FINE,
    /**
     * @brief MJ.
     */
    MJ,
    /**
     * @brief UNC.
     */
    UNC,
    /**
     * @brief UNF.
     */
    UNF,
    /**
     * @brief UNEF.
     */
    UNEF,
    /**
     * @brief UN constant pitch.
     */
    UN_CONSTANT_PITCH,
    /**
     * @brief UNS special sizes.
     */
    UNS,
    /**
     * @brief UNJ.
     */
    UNJ,
    /**
     * @brief NPT.
     */
    NPT,
    /**
     * @brief NPTF.
     */
    NPTF,
    /**
     * @brief NPSM.
     */
    NPSM,
    /**
     * @brief NPSL.
     */
    NPSL,
    /**
     * @brief NPSH.
     */
    NPSH,
    /**
     * @brief BSPP (G).
     */
    BSPP_G,
    /**
     * @brief BSPT (R, Rp, Rc).
     */
    BSPT_R,
    /**
     * @brief Pg.
     */
    PG,
    /**
     * @brief Acme.
     */
    ACME,
    /**
     * @brief Stub Acme.
     */
    STUB_ACME,
    /**
     * @brief Trapezoidal (Tr).
     */
    TRAPEZOIDAL,
    /**
     * @brief Square.
     */
    SQUARE,
    /**
     * @brief Buttress, metric (DIN 513).
     */
    BUTTRESS_METRIC,
    /**
     * @brief Buttress, inch (ANSI B1.9).
     */
    BUTTRESS_INCH,
    /**
     * @brief Whitworth BSW.
     */
    WHITWORTH_BSW,
    /**
     * @brief Whitworth BSF.
     */
    WHITWORTH_BSF,
    /**
     * @brief BA.
     */
    BA,
    /**
     * @brief Knuckle (Rd, DIN 405).
     */
    KNUCKLE,
    /**
     * @brief STI, inch.
     */
    STI_INCH,
    /**
     * @brief STI, metric.
     */
    STI_METRIC,
    /**
     * @brief Camera filter (ISO 1948).
     */
    CAMERA_FILTER,
    /**
     * @brief Custom.
     */
    CUSTOM
};

/**
 * @brief Material side of a thread.
 */
enum class Side : std::uint8_t {
    /**
     * @brief Shaft.
     */
    EXTERNAL,
    /**
     * @brief Hole.
     */
    INTERNAL
};

/**
 * @brief One listed thread size, expressed in the native unit of the series.
 */
struct Size {
    /**
     * @brief Canonical designation borrowed from the immutable catalogue.
     */
    std::string_view name_;
    /**
     * @brief Basic major diameter and pitch in millimetres or inches.
     */
    double major_, pitch_;
    /**
     * @brief One-based index into additional standard dimensions, zero when unnecessary.
     */
    std::uint16_t detail_ = 0;
    /**
     * @brief External and internal applicability in the low two bits.
     */
    std::uint8_t sides_ = 3;
};

}

#endif
