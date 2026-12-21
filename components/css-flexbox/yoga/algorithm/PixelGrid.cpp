/*
 * Copyright (c) Meta Platforms, Inc. and affiliates.
 *
 * This source code is licensed under the MIT license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <yoga/Yoga.h>

#include <cmath>

#include <yoga/algorithm/PixelGrid.h>
#include <yoga/numeric/Comparison.h>

namespace facebook::yoga {
namespace {

// Subtract the truncated integer to get the remainder for a divisor of one.
// Keep the remainder's sign on zero for the subsequent subtraction.
double fractionalPart(double value) {
  return value == 0.0 ? value : value - std::trunc(value);
}

bool hasFractionalPixel(double scaledLength) {
  const double fraction = fractionalPart(scaledLength);
  return !yoga::inexactEquals(fraction, 0.0) &&
      !yoga::inexactEquals(fraction, 1.0);
}

} // namespace

float roundValueToPixelGrid(
    const double value,
    const double pointScaleFactor,
    const bool forceCeil,
    const bool forceFloor) {
  double scaledValue = value * pointScaleFactor;
  double fraction = fractionalPart(scaledValue);
  if (fraction < 0) {
    // Use the distance to the lower pixel even for a negative coordinate.
    ++fraction;
  }
  if (yoga::inexactEquals(fraction, 0)) {
    // First we check if the value is already rounded
    scaledValue = scaledValue - fraction;
  } else if (yoga::inexactEquals(fraction, 1.0)) {
    scaledValue = scaledValue - fraction + 1.0;
  } else if (forceCeil) {
    // Next we check if we need to use forced rounding
    scaledValue = scaledValue - fraction + 1.0;
  } else if (forceFloor) {
    scaledValue = scaledValue - fraction;
  } else {
    // Finally we just round the value
    scaledValue = scaledValue - fraction +
        (!std::isnan(fraction) &&
                 (fraction > 0.5 || yoga::inexactEquals(fraction, 0.5))
             ? 1.0
             : 0.0);
  }
  return (std::isnan(scaledValue) || std::isnan(pointScaleFactor))
      ? YGUndefined
      : (float)(scaledValue / pointScaleFactor);
}

void roundLayoutResultsToPixelGrid(
    yoga::Node* const node,
    const double absoluteLeft,
    const double absoluteTop) {
  const auto pointScaleFactor = node->getConfig()->getPointScaleFactor();

  const double nodeLeft = node->getLayout().position(PhysicalEdge::Left);
  const double nodeTop = node->getLayout().position(PhysicalEdge::Top);

  const double nodeWidth = node->getLayout().dimension(Dimension::Width);
  const double nodeHeight = node->getLayout().dimension(Dimension::Height);

  const double absoluteNodeLeft = absoluteLeft + nodeLeft;
  const double absoluteNodeTop = absoluteTop + nodeTop;

  const double absoluteNodeRight = absoluteNodeLeft + nodeWidth;
  const double absoluteNodeBottom = absoluteNodeTop + nodeHeight;

  if (pointScaleFactor != 0.0f) {
    // If a node has a custom measure function we never want to round down its
    // size as this could lead to unwanted text truncation.
    const bool textRounding = node->getNodeType() == NodeType::Text;

    node->setLayoutPosition(
        roundValueToPixelGrid(nodeLeft, pointScaleFactor, false, textRounding),
        PhysicalEdge::Left);

    node->setLayoutPosition(
        roundValueToPixelGrid(nodeTop, pointScaleFactor, false, textRounding),
        PhysicalEdge::Top);

    const bool hasFractionalWidth =
        textRounding && hasFractionalPixel(nodeWidth * pointScaleFactor);
    const bool hasFractionalHeight =
        textRounding && hasFractionalPixel(nodeHeight * pointScaleFactor);

    node->setLayoutDimension(
        roundValueToPixelGrid(
            absoluteNodeRight,
            pointScaleFactor,
            hasFractionalWidth,
            (textRounding && !hasFractionalWidth)) -
            roundValueToPixelGrid(
                absoluteNodeLeft, pointScaleFactor, false, textRounding),
        Dimension::Width);

    node->setLayoutDimension(
        roundValueToPixelGrid(
            absoluteNodeBottom,
            pointScaleFactor,
            hasFractionalHeight,
            (textRounding && !hasFractionalHeight)) -
            roundValueToPixelGrid(
                absoluteNodeTop, pointScaleFactor, false, textRounding),
        Dimension::Height);
  }

  for (yoga::Node* child : node->getChildren()) {
    roundLayoutResultsToPixelGrid(child, absoluteNodeLeft, absoluteNodeTop);
  }
}

} // namespace facebook::yoga
