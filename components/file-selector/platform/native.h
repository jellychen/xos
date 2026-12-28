/**
 * @file native.h
 * @brief Connects validated requests to the picker selected at build time.
 */

#ifndef XOS_FILE_SELECTOR_PLATFORM_NATIVE_H
#define XOS_FILE_SELECTOR_PLATFORM_NATIVE_H

#include "../file-selector.h"

#include <string_view>

namespace XOS::FileSelector::Detail {

/**
 * @brief Construct a selection failure in the portable error category.
 * @param error Generic reason the picker could not deliver a selection.
 * @return Failure without any paths.
 */
[[nodiscard]] inline Selection Fail(std::errc error) noexcept {
    return Selection::Failure(std::make_error_code(error));
}

/**
 * @brief Strip one optional dot or wildcard prefix without allocating.
 * @param extension Borrowed suffix in the caller's spelling.
 * @return View of the suffix body with the input's lifetime.
 */
[[nodiscard]] std::string_view Suffix(std::string_view extension) noexcept;

/**
 * @brief Match an ASCII suffix at a dot boundary, preserving the native filename encoding.
 * @param name Borrowed final filename component.
 * @param extensions Validated alternatives. An empty list matches any name.
 * @return True when the filename passes the filter.
 */
[[nodiscard]] bool Matches(
    std::basic_string_view<std::filesystem::path::value_type> name,
    const std::vector<std::string>&                           extensions) noexcept;

/**
 * @brief Display a desktop dialog or report that modal selection is unavailable.
 * @param mode Validated item type and count.
 * @param options Validated settings borrowed for this call on the UI thread.
 * @return Native paths or a single dialog error.
 * @throws std::bad_alloc If native argument or path storage cannot be allocated.
 */
[[nodiscard]] Selection SelectNative(Mode mode, const Options& options);

#if defined(XOS_FILE_SELECTOR_UIKIT)
/**
 * @brief Start a UIKit document request on the main thread.
 * @param mode Validated item type and count.
 * @param options Validated settings borrowed during presentation.
 * @param complete Receiver transferred to the document delegate.
 * @throws std::bad_alloc If delegate state cannot be allocated.
 */
void PresentNative(Mode mode, const Options& options, Completion complete);
#endif

}

#endif
