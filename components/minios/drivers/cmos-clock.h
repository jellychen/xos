/**
 * @file cmos-clock.h
 * @brief Decode the MC146818 calendar on PC and Malta boards.
 */

#ifndef MINIOS_DRIVERS_CMOS_CLOCK_H
#define MINIOS_DRIVERS_CMOS_CLOCK_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Samples one consistent UTC date in binary or packed decimal mode.
 * @param read Board-specific register reader with the index transaction serialized.
 * @return Seconds since 1970 or zero when no stable date could be read.
 */
template <typename Reader>
uint64_t ReadCalendar(Reader read) noexcept {
    constexpr unsigned kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    for (unsigned attempt = 0; attempt < 4096; ++attempt) {
        if (read(10) & 0x80) {
            continue;
        }
        const unsigned mode   = read(11);
        const auto     decode = [mode](unsigned value) {
            return mode & 4 ? value : 10 * (value >> 4) + (value & 15);
        };
        const unsigned second    = decode(read(0));
        const unsigned minute    = decode(read(2));
        const unsigned rawHour   = read(4);
        unsigned       hour      = decode(rawHour & 0x7f);
        const unsigned day       = decode(read(7));
        const unsigned month     = decode(read(8));
        const unsigned shortYear = decode(read(9));
        const unsigned century   = decode(read(0x32));
        if ((read(10) & 0x80) || second != decode(read(0))) {
            continue;
        }
        if (!(mode & 2)) {
            hour = hour % 12 + (rawHour & 0x80 ? 12 : 0);
        }
        const unsigned year = century >= 19 && century <= 99
                                  ? century * 100 + shortYear
                                  : (shortYear < 70 ? 2000 : 1900) + shortYear;
        const auto leap = [](unsigned y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); };
        if (year < 1970 || month < 1 || month > 12 || !day ||
            day > kDays[month - 1] + (month == 2 && leap(year)) || hour > 23 || minute > 59 ||
            second > 59) {
            return 0;
        }
        unsigned days = day - 1;
        for (unsigned y = 1970; y < year; ++y) {
            days += 365 + leap(y);
        }
        for (unsigned m = 1; m < month; ++m) {
            days += kDays[m - 1] + (m == 2 && leap(year));
        }
        return static_cast<uint64_t>(days) * 86400 + hour * 3600 + minute * 60 + second;
    }
    return 0;
}

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_DRIVERS_CMOS_CLOCK_H
