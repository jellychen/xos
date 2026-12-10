/**
 * @file chart-specimens.cc
 * @brief Exercises the public Charts shortcuts and multi-series API in the workbench.
 */

#include "chart-specimens.h"

#include "ui/view/controller/ext/charts/charts.h"

namespace XOS::UI::Sample {

/**
 * @brief Install the named preset using the same shortcuts available to applications.
 * @param view Chart view owned by the workbench.
 * @param specimen Catalog title.
 * @return True when valid sample data was assigned.
 */
bool ConfigureCharts(Charts& view, std::string_view specimen) {
    if (specimen == "Charts Radar") {
        return static_cast<bool>(view.SetData(
            {ChartSeries::Radar({86, 72, 93, 66, 80}, "Desktop"),
             ChartSeries::Radar({72, 90, 77, 85, 69}, "Mobile")},
            {"Speed", "Coverage", "Stability", "Reach", "Quality"}));
    }
    if (specimen == "Charts Gauge") {
        return static_cast<bool>(view.SetGauge(73, 0, 100, "Utilization %"));
    }
    if (specimen == "Charts Tree") {
        return static_cast<bool>(view.SetTree(
            {
                {"Workspace"},
                {   "Editor"},
                { "Renderer"},
                {   "Search"},
                {"Documents"},
                {    "Metal"},
                {      "CPU"},
                {    "Index"}
        },
            {{0, 1}, {0, 2}, {0, 3}, {1, 4}, {2, 5}, {2, 6}, {3, 7}}));
    }
    if (specimen == "Charts Treemap") {
        return static_cast<bool>(view.SetTreemap(
            {
                {"Core"},
                {"UI"},
                {"Tools"},
                {"Runtime", 29},
                {"Storage", 17},
                {"Controls", 24},
                {"Drawing", 18},
                {"Packaging", 8},
                {"Debugging", 4}
        },
            {{0, 3}, {0, 4}, {1, 5}, {1, 6}, {2, 7}, {2, 8}}));
    }
    if (specimen == "Charts Graph") {
        return static_cast<bool>(view.SetGraph(
            {
                {  "Editor"},
                { "Storage"},
                {   "Index"},
                {  "Search"},
                { "Windows"},
                {"Renderer"}
        },
            {{0, 1, 6},
             {0, 2, 3},
             {1, 3, 2},
             {2, 3, 7},
             {3, 0, 3},
             {4, 0, 4},
             {4, 5, 7},
             {5, 0, 3}}));
    }
    if (specimen == "Charts Chord") {
        return static_cast<bool>(view.SetChord(
            {
                {"North"},
                { "West"},
                {"South"},
                { "East"}
        },
            {{0, 1, 16}, {0, 2, 5}, {1, 3, 12}, {2, 3, 18}, {3, 0, 4}}));
    }
    if (specimen == "Charts Sankey") {
        return static_cast<bool>(view.SetSankey(
            {
                {  "Search"},
                {  "Direct"},
                { "Partner"},
                {"Evaluate"},
                {   "Trial"},
                {    "Paid"},
                {"Inactive"}
        },
            {{0, 3, 32},
             {0, 4, 16},
             {1, 3, 13},
             {1, 4, 15},
             {2, 4, 24},
             {3, 5, 28},
             {3, 6, 17},
             {4, 5, 38},
             {4, 6, 17}}));
    }
    if (specimen == "Charts Pie") {
        return static_cast<bool>(view.SetPie(
            {
                {  "Direct", 48},
                {  "Search", 28},
                {"Partners", 17},
                {"Referral",  7}
        },
            "Orders"));
    }
    if (specimen == "Charts Donut") {
        return static_cast<bool>(view.SetDonut(
            {
                {  "Direct", 48},
                {  "Search", 28},
                {"Partners", 17},
                {"Referral",  7}
        },
            "Orders"));
    }
    if (specimen == "Charts Scatter") {
        std::vector<ChartPoint> primary;
        std::vector<ChartPoint> secondary;
        primary.reserve(140);
        secondary.reserve(140);
        for (int i = 0; i < 140; ++i) {
            const double x = 10 + (i * 47) % 190;
            primary.push_back({x, x * .40 + (i * 37) % 61});
            secondary.push_back({x, x * .29 + (i * 67) % 44 + 34});
        }
        std::vector<ChartSeries> series;
        series.push_back(ChartSeries::Scatter(std::move(primary), "North"));
        series.push_back(ChartSeries::Scatter(std::move(secondary), "South"));
        return static_cast<bool>(view.SetData(std::move(series)));
    }
    std::vector<std::string> days{"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    if (specimen == "Charts Line") {
        return static_cast<bool>(
            view.SetLine({45, 53, 57, 49, 67, 72, 84}, "Orders", std::move(days)));
    }
    if (specimen == "Charts Area") {
        return static_cast<bool>(
            view.SetArea({32, 37, 58, 51, 64, 72, 79}, "Volume", std::move(days)));
    }
    if (specimen == "Charts Bars") {
        return static_cast<bool>(
            view.SetBars({28, 36, 34, 43, 52, 46, 58}, "Online", std::move(days)));
    }
    if (specimen != "Charts") {
        return false;
    }
    return static_cast<bool>(view.SetData(
        {ChartSeries::Area({42, 55, 51, 68, 78, 72, 85}, "Forecast"),
         ChartSeries::Bars({28, 36, 34, 43, 52, 46, 58}, "Online"),
         ChartSeries::Bars({14, 19, 17, 25, 29, 24, 35}, "In store")},
        std::move(days)));
}

}
