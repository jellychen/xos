/**
 * @file double-spin-box.cc
 * @brief Supplies the decimal stepper's default precision.
 */

#include "double-spin-box.h"

namespace XOS::UI {

/**
 * @brief Initialize the shared editor and stepper with two fractional digits.
 */
DoubleSpinBox::DoubleSpinBox() : SpinBox(2) {
}

}
