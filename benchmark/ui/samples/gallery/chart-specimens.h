/**
 * @file chart-specimens.h
 * @brief Declares the data presets for the native chart workbench.
 */

#ifndef NXR_UI_SAMPLE_CHART_SPECIMENS_H
#define NXR_UI_SAMPLE_CHART_SPECIMENS_H

#include <string_view>

namespace XOS::UI {

class Charts;

namespace Sample {

/**
 * @brief Install the data represented by a chart's catalog entry.
 * @param view Chart loaded by the catalog.
 * @param specimen Catalog title.
 * @return True for a registered and valid fixture.
 */
bool ConfigureCharts(Charts& view, std::string_view specimen);

}

}

#endif
