/**
 * @file file-selector-tests.cc
 * @brief Verifies portable picker contracts without opening interactive windows.
 */

#include "../../components/file-selector/file-selector.h"

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace {
using namespace XOS::FileSelector;

/**
 * @brief Keep checks active in release builds.
 * @param condition Required invariant.
 * @param message Diagnostic printed on failure.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

/**
 * @brief Exercise a host that completes after the original options have been destroyed.
 * @throws std::bad_alloc If test data cannot be allocated.
 */
void TestDeferred() {
    /*
     * Use native absolute paths on every desktop, including Windows drive roots.
     */
    const auto root    = std::filesystem::current_path();
    const auto image   = root / std::filesystem::path(u8"示例.JpG");
    const auto archive = root / "example.TaR.GZ";
    Completion pending;
    bool       delivered = false;
    {
        /*
         * The host owns only the callback after submission.
         */
        const Options options{
            {"png", ".JPG", "*.tar.gz"},
            "打开", root
        };
        Present(
            Mode::FILES,
            options,
            [&](Selection result) {
                Require(result && result.GetValue().size() == 2, "selection count");
                Require(result.GetValue()[0] == image && result.GetValue()[1] == archive, "order");
                delivered = true;
            },
            [&](Mode mode, const Options& request, Completion done) {
                Require(
                    mode == Mode::FILES && request.title_ == "打开" &&
                        request.initial_directory_ == root,
                    "request settings");
                pending = std::move(done);
            });
    }
    Require(pending && !delivered, "deferred submission");
    pending(Selection::Success({image, archive}));
    Require(delivered, "deferred completion");
}

/**
 * @brief Verify a result supplied by a synchronous application adapter.
 * @param mode Requested item type and count.
 * @param options Borrowed request settings.
 * @param input Owned host result transferred during the call.
 * @param expected Expected generic failure, or a default value for success.
 * @throws std::bad_alloc If the callback cannot be allocated.
 */
void CheckHost(Mode mode, const Options& options, Selection&& input, std::errc expected = {}) {
    /*
     * Count calls to ensure that failure paths also finish the request exactly once.
     */
    int count = 0;
    Present(
        mode,
        options,
        [&](Selection result) {
            ++count;
            if (expected == std::errc{}) {
                Require(static_cast<bool>(result), "successful host selection");
            } else {
                Require(!result && result.GetError() == expected, "host error");
            }
        },
        [&](Mode, const Options&, Completion done) { done(std::move(input)); });
    Require(count == 1, "callback count");
}

/**
 * @brief Reject invalid filters before reaching a backend and check returned filename boundaries.
 * @throws std::bad_alloc If test data cannot be allocated.
 */
void TestValidation() {
    /*
     * No invalid request should reach a desktop picker or even the supplied host.
     */
    for (const auto* suffix : {"", ".", "*", "*.*", ".*", "a/b", "x;y", "x?", "x..y", "x."}) {
        const auto result = SelectFile({.extensions_ = {suffix}});
        Require(!result && result.GetError() == std::errc::invalid_argument, "invalid suffix");
    }

    /*
     * The title and starting directory must be safe to pass to native string interfaces.
     */
    const auto folder   = SelectFolder({.extensions_ = {"txt"}});
    const auto title    = SelectFile({.title_ = std::string("a\0b", 3)});
    const auto utf8     = SelectFile({.title_ = "\xc0\x80"});
    const auto relative = SelectFiles({.initial_directory_ = "here"});
    Require(!folder && !title && !utf8 && !relative, "invalid inputs");
    Require(
        folder.GetError() == std::errc::invalid_argument &&
            title.GetError() == std::errc::invalid_argument &&
            utf8.GetError() == std::errc::invalid_argument &&
            relative.GetError() == std::errc::invalid_argument,
        "input errors");

    /*
     * Matching requires an actual stem and the complete compound suffix.
     */
    const auto    root = std::filesystem::current_path();
    const Options files{
        .extensions_ = {"*.tar.gz", "png"}
    };
    for (const auto* name : {"notpng", ".png", "x.gz", "a.png.txt", "a.png/leaf"}) {
        CheckHost(
            Mode::FILES,
            files,
            Selection::Success({root / "x.PNG", root / name}),
            std::errc::invalid_argument);
    }

    /*
     * All spellings of one extension must behave identically across filesystem locales.
     */
    for (const auto* suffix : {"jpg", "Jpg", "jPg", "jpG", "JPg", "JpG", "jPG", "JPG"}) {
        CheckHost(
            Mode::FILE,
            {.extensions_ = {"*.JpG"}},
            Selection::Success({root / (std::string("photo.") + suffix)}));
    }
    CheckHost(Mode::FILE, {}, Selection::Success({root / "README"}));
    CheckHost(Mode::FOLDER, {}, Selection::Success({root}));
    CheckHost(Mode::FILE, {}, Selection::Success({root / "a", root / "b"}), std::errc::io_error);
    CheckHost(Mode::FILES, {}, Selection::Success({}), std::errc::io_error);
    CheckHost(Mode::FOLDER, {}, Selection::Success({"relative"}), std::errc::io_error);
    CheckHost(
        Mode::FILE,
        {},
        Selection::Failure(std::make_error_code(std::errc::operation_canceled)),
        std::errc::operation_canceled);
    CheckHost(static_cast<Mode>(42), {}, Selection::Success({root}), std::errc::invalid_argument);
}

}

/**
 * @brief Check the selected capability level and all noninteractive request paths.
 * @return Zero when the component contract holds.
 * @throws std::bad_alloc If test resources cannot be allocated.
 */
int main() {
    static_assert(noexcept(IsCurrentSystemSupported()));
#if defined(XOS_TEST_GENERIC_SELECTOR)
    Require(IsCurrentSystemSupported() == XOS::SystemSupport::UNSUPPORTED, "generic support");

    /*
     * All three blocking entry points must stay callable without a linked desktop picker.
     */
    const auto file   = SelectFile();
    const auto files  = SelectFiles();
    const auto folder = SelectFolder();
    Require(
        !file && !files && !folder && file.GetError() == std::errc::operation_not_supported &&
            files.GetError() == std::errc::operation_not_supported &&
            folder.GetError() == std::errc::operation_not_supported,
        "generic picker");
#else
    Require(IsCurrentSystemSupported() == XOS::SystemSupport::SUPPORTED, "desktop support");
#endif
    TestDeferred();
    TestValidation();
    return 0;
}
