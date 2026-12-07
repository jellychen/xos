/**
 * @file binarize.h
 * @brief Converts luminance rows into the decoder's packed bit matrix.
 */

#ifndef NXR_COMPONENTS_BARCODE_BINARIZE_H
#define NXR_COMPONENTS_BARCODE_BINARIZE_H

#include "luminance-view.h"

#include <zxing/common/BitMatrix.h>

namespace XOS::Barcode::Detail {

/**
 * @brief Applies a single threshold inferred from sampled luminance.
 * @param image Validated luminance view.
 * @param matrix Same-size destination; each output word is overwritten.
 * @return True when both pixel classes are present.
 */
[[nodiscard]] bool BinarizeGlobal(LuminanceView image, zxing::BitMatrix& matrix);

/**
 * @brief Applies locally smoothed thresholds for uneven illumination.
 * @param image Validated luminance view at least 40 pixels wide and high.
 * @param matrix Same-size destination; each output word is overwritten.
 */
void BinarizeLocal(LuminanceView image, zxing::BitMatrix& matrix);

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_BINARIZE_H
