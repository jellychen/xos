/**
 * @file double-spin-box.h
 * @brief Exposes a decimal spin box with desktop default precision.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_DOUBLE_SPIN_BOX_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_DOUBLE_SPIN_BOX_H

#include "spin-box.h"

namespace XOS::UI {

/**
 * @brief Numeric stepper with two default fractional digits.
 */
class DoubleSpinBox : public SpinBox {
public:

    /**
     * @brief Create a two-decimal stepper accepting native text input.
     */
    DoubleSpinBox();
};

}

#endif
