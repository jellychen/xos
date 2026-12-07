/**
 * @file binarize.h
 * @brief Converts luminance rows into the decoder's packed bit matrix.
 */

#ifndef NXR_COMPONENTS_BARCODE_BINARIZE_H
#define NXR_COMPONENTS_BARCODE_BINARIZE_H

#include "luminance-view.h"

#include "bit-matrix.h"

namespace XOS::Barcode::Detail {

/**
 * @brief Infers a single cutoff from sampled luminance.
 * @param image Validated luminance view.
 * @return Inclusive black cutoff, or -1 for a flat frame.
 */
[[nodiscard]] int GlobalThreshold(LuminanceView image);

/**
 * @brief Applies a single threshold to the entire frame.
 * @param image Validated luminance view.
 * @param threshold Inclusive cutoff for black pixels.
 * @param matrix Same-size destination; each output word is overwritten.
 * @return True when both pixel classes are present.
 */
[[nodiscard]] bool BinarizeGlobal(LuminanceView image, int threshold, BitMatrix& matrix);

/**
 * @brief Builds a half-resolution bitmap by sampling alternate pixels and rows.
 * @param image Validated full-resolution luminance view.
 * @param threshold Inclusive cutoff for black pixels.
 * @param matrix Destination with each dimension equal to half the source dimension rounded down.
 */
void BinarizePreview(LuminanceView image, int threshold, BitMatrix& matrix);

/**
 * @brief Applies locally smoothed thresholds for uneven illumination.
 * @param image Validated luminance view at least 40 pixels wide and high.
 * @param matrix Same-size destination; each output word is overwritten.
 */
void BinarizeLocal(LuminanceView image, BitMatrix& matrix);

}  // namespace XOS::Barcode::Detail

#endif  // NXR_COMPONENTS_BARCODE_BINARIZE_H
