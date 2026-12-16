/**
 * @file native-window.h
 * @brief Inspect the native window tree for the optional AppKit regression test.
 */

#ifndef BENCHMARK_POCKET_FOLDER_NATIVE_WINDOW_H
#define BENCHMARK_POCKET_FOLDER_NATIVE_WINDOW_H

namespace XOS::PocketFolder {
class Desktop;
}

namespace XOS::PocketFolder::Detail {

/**
 * @brief Exercise both AppKit live tracking and ordinary frame changes on an isolated owner.
 * @param desktop Test session with a fully attached main window.
 * @param gpu Whether every submitted frame must be hardware accelerated.
 * @return True when published rasters cover every visible content rectangle.
 */
[[nodiscard]] bool CheckResize(Desktop& desktop, bool gpu);

/**
 * @brief Request a regular macOS quit without bypassing the test application's delegate.
 * @return True if the application deferred termination to its desktop controller.
 */
[[nodiscard]] bool RequestQuit();

/**
 * @brief Inspect and cancel an isolated file sheet after its presentation.
 * @param desktop Test session owning the panel.
 * @param mode Zero for open, one for directory and two for save.
 * @param firstRun Check the file type filter or destination title on the welcome screen.
 * @return True if the requested sheet type was present and cancelled.
 */
[[nodiscard]] bool CheckPanel(Desktop& desktop, unsigned mode, bool firstRun = false);

/**
 * @brief Query the visibility of the running test application.
 * @return True after AppKit has hidden the application.
 */
[[nodiscard]] bool Hidden();

/**
 * @brief Return the visible key window for this process.
 * @return Stable positive window number, or zero while inactive.
 */
[[nodiscard]] long ActiveWindow();

/**
 * @brief Compare the main window's client area, native frame and compositor rectangle.
 * @return True when AppKit can lay out the entire 1060 by 670 client area.
 */
[[nodiscard]] bool AuditOwner();

/**
 * @brief Resolve the visible unoccluded test owner without taking keyboard focus.
 * @return Native window identifier for the test process, zero if unavailable.
 */
[[nodiscard]] long HistoryWindow();

/**
 * @brief Launch a second copy of the test executable with the isolated lock directory.
 * @param profile Absolute path for the test session.
 * @return True after the child reports that it notified the primary process.
 */
[[nodiscard]] bool Secondary(const char* profile);

/**
 * @brief Check the test process's sole modal against its native parent and layout.
 * @param step Zero-based modal index.
 * @param width Expected full-size content width in points.
 * @param height Expected full-size content height in points.
 * @return True when client title controls, dimensions and placement are correct.
 */
[[nodiscard]] bool AuditModal(unsigned step, int width, int height);

}  // namespace XOS::PocketFolder::Detail

#endif  // BENCHMARK_POCKET_FOLDER_NATIVE_WINDOW_H
