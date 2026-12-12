# UI component performance

Local macOS arm64 Release comparison against the working tree immediately before this optimization pass. Each gallery page uses the same data and control settings on both runs. The benchmark warms each operation four times and samples it forty times on the UI thread. The baseline is one run. The optimized timing is the median P95 from five subsequent runs, and allocation counts were checked across all five. Small timing differences are sensitive to machine load.

CPU paint draws the configured subtree on an 800 × 600 raster surface at 1×. Resize alternates between widths of 784 and 800 logical pixels. Bubble dispatches a semantic change from the fixture root to one listening parent. Allocation counts and payload bytes track ordinary C++ scalar allocation requests on this thread. Direct malloc, aligned allocation, other threads, driver allocations and retained memory are outside the counter. GPU frame submission, editing, scrolling and media decoding are separate workloads.

Each table entry gives the before and after values. For all 56 raster fixtures the tested event changed from one 16-byte allocation to zero.

| Fixture | Paint P95 (µs) | Paint allocations | Paint allocated bytes | Resize allocations |
| --- | ---: | ---: | ---: | ---: |
| Box Shadow | 221.67 → 560.92 | 204 → 204 | 11304 → 11304 | 1 → 0 |
| Controls | 69.83 → 70.62 | 78 → 77 | 11136 → 10981 | 1 → 0 |
| Button | 43.17 → 42.17 | 52 → 45 | 7558 → 7350 | 1 → 0 |
| TextField | 22.62 → 22.79 | 18 → 18 | 4932 → 4932 | 1 → 0 |
| RichText | 28.5 → 28.88 | 32 → 32 | 1928 → 1928 | 1 → 0 |
| RichEditor | 26.58 → 26.38 | 11 → 11 | 684 → 684 | 1 → 0 |
| MarkdownView | 60.04 → 61.25 | 48 → 47 | 3149 → 2994 | 1 → 0 |
| MarkdownEditor | 238 → 98.75 | 47 → 47 | 5516 → 5516 | 1 → 0 |
| Console | 10.12 → 10.04 | 0 → 0 | 0 → 0 | 4 → 0 |
| sublime-editor | 30.79 → 30.92 | 24 → 24 | 2940 → 2940 | 1 → 0 |
| ComboBox | 6.17 → 6 | 4 → 3 | 1029 → 874 | 1 → 0 |
| CheckBox | 7.96 → 8 | 9 → 9 | 1954 → 1954 | 2 → 0 |
| RadioButton | 5.67 → 5.67 | 6 → 6 | 1428 → 1428 | 2 → 0 |
| Switch | 11.5 → 11.62 | 15 → 15 | 3750 → 3750 | 1 → 0 |
| Slider | 6.04 → 6.04 | 9 → 9 | 1607 → 1607 | 1 → 0 |
| SpinBox | 13.04 → 12.88 | 35 → 33 | 2310 → 2000 | 1 → 0 |
| DoubleSpinBox | 12.92 → 12.92 | 35 → 33 | 2310 → 2000 | 1 → 0 |
| DatePicker | 12.75 → 12.79 | 48 → 47 | 2335 → 2180 | 1 → 0 |
| DateRangePicker | 13.33 → 13.33 | 48 → 47 | 2335 → 2180 | 1 → 0 |
| CalendarView | 509.21 → 49.21 | 1227 → 77 | 56558 → 2958 | 1 → 0 |
| Carousel | 702.92 → 314.79 | 48 → 48 | 5123 → 5123 | 1 → 0 |
| Charts | 401.83 → 191.96 | 34 → 34 | 4445 → 4445 | 1 → 0 |
| Charts Donut | 69.67 → 68 | 26 → 26 | 2520 → 2520 | 1 → 0 |
| Charts Scatter | 810.42 → 679.42 | 306 → 306 | 69088 → 69088 | 1 → 0 |
| Charts Line | 107.12 → 208.88 | 32 → 32 | 3897 → 3897 | 1 → 0 |
| Charts Area | 430.46 → 192.5 | 32 → 32 | 3897 → 3897 | 1 → 0 |
| Charts Bars | 73.88 → 173.33 | 23 → 23 | 1698 → 1698 | 1 → 0 |
| Charts Pie | 56.29 → 55.92 | 26 → 26 | 2520 → 2520 | 1 → 0 |
| Charts Radar | 352.21 → 305.21 | 31 → 31 | 3246 → 3246 | 1 → 0 |
| Charts Gauge | 74.5 → 211.96 | 26 → 26 | 2479 → 2479 | 1 → 0 |
| Charts Tree | 110.17 → 113.5 | 30 → 30 | 3328 → 3328 | 1 → 0 |
| Charts Treemap | 782.42 → 4634.96 | 31 → 31 | 3890 → 3890 | 1 → 0 |
| Charts Graph | 80.58 → 478.71 | 36 → 36 | 4076 → 4076 | 1 → 0 |
| Charts Chord | 320.58 → 479.46 | 22 → 22 | 1424 → 1424 | 1 → 0 |
| Charts Sankey | 716.12 → 1241.46 | 35 → 35 | 4286 → 4286 | 1 → 0 |
| ListView | 217.46 → 208.58 | 96 → 96 | 9450 → 9450 | 2 → 0 |
| TreeView | 281.25 → 250.58 | 85 → 67 | 13971 → 10737 | 1 → 0 |
| ScrollView | 89.71 → 42.29 | 52 → 52 | 3144 → 3144 | 3 → 0 |
| ScrollBar | 2.08 → 2.08 | 2 → 2 | 548 → 548 | 1 → 0 |
| TabView | 28.96 → 71.46 | 41 → 41 | 3422 → 3422 | 4 → 0 |
| StackedView | 23.75 → 62.83 | 37 → 37 | 3326 → 3326 | 4 → 0 |
| SplitView | 38.33 → 115.12 | 60 → 60 | 2336 → 2336 | 4 → 0 |
| ElementGroup | 21.33 → 68.62 | 26 → 26 | 2520 → 2520 | 2 → 0 |
| Element | 6.42 → 15.58 | 2 → 2 | 694 → 694 | 1 → 0 |
| ColorPickerWindow | 11726.8 → 7021.29 | 167 → 152 | 29378 → 28807 | 13 → 1 |
| FilePickerWindow | 1180.58 → 6751.62 | 438 → 346 | 36602 → 33743 | 28 → 0 |
| Label | 7.17 → 17.92 | 6 → 6 | 144 → 144 | 2 → 0 |
| Divider | 2.42 → 5.79 | 0 → 0 | 0 → 0 | 2 → 0 |
| ProgressBar | 7.62 → 16.96 | 15 → 15 | 3392 → 3392 | 2 → 0 |
| ActivityIndicator | 8.58 → 21.17 | 6 → 6 | 1839 → 1839 | 2 → 0 |
| ImageView | 646.58 → 740.54 | 26 → 26 | 1138 → 1138 | 1 → 0 |
| GifView | 58.83 → 169.38 | 3 → 3 | 248 → 248 | 1 → 0 |
| SvgView | 5.92 → 6.04 | 4 → 4 | 840 → 840 | 1 → 0 |
| LottieView | 0.71 → 0.71 | 0 → 0 | 0 → 0 | 1 → 0 |
| CanvasView | 13.38 → 13.5 | 0 → 0 | 0 → 0 | 1 → 0 |
| CanvasBoard | 23.25 → 23.17 | 6 → 6 | 2082 → 2082 | 3 → 0 |

## Scope and reproduction

The five native-host gallery entries are MenuWindow, Popup, Dialog, MessageBox, WebView. Their launcher buttons are excluded from the CPU figures. The color picker and file picker entries measure their actual content. Chart variants are counted as separate gallery fixtures. Pages and panes embedded in other controls are measured with their parent.

The largest repeatable reduction in paint allocations was the calendar, from 1,227 to 77 per redraw. Its P95 fell from 509 to 49 µs. File picker allocations also fell, from 438 to 346, but its timing was worse in this sample. Its five optimized P95s ranged from 1.78 to 12.13 ms. The file picker and scatter plot still merit separate tracing.

On the same macOS host, all 61 gallery entries submitted GPU frames. Separate native checks exercised popup and modal windows, GPU tiles, text input, file and color pickers, and CPU/GPU WebView. Optional VideoView passed file, memory, paint and transport checks, using decoder fallback where VideoToolbox initialization failed. NerionView passed its Metal, ordinary-window and layered-window checks.

The dense workload used 50,000 visible rectangular elements with independent opacity animations on a 60 Hz display at 1600 × 1000 physical pixels. Over 160 samples Metal submitted 59.70 frames/s, with 11.82 ms P95 frame work and 17.54 ms P95 between submissions. CPU submitted 39.83 frames/s, with 14.61 ms P95 frame work and 30.05 ms P95 between submissions. These are measurements for this scene on macOS. Windows and Linux have no native timing results in this comparison.

The code editor also ran a 5,078,631-character C++ workload at 2×. CPU scroll and draw took 3.57 ms P95, insertion and draw 22.51 ms, and undo and draw 21.76 ms. Those editing operations still exceed a 60 Hz frame budget at P95.

With the UI targets configured in Release and Skia available, run the following. The native check requires an interactive desktop. It selects each gallery entry and waits for a GPU submission with zero reported pixel-readback time.

```sh
xmake build ui_component_costs
xmake run ui_component_costs
xmake run ui_component_costs --gpu
```
