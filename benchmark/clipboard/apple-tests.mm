/**
 * @file apple-tests.mm
 * @brief Verifies AppKit representation exchange on a private pasteboard.
 */

#include <components/clipboard/backend/apple-pasteboard.h>
#include <components/clipboard/backend/native.h>
#include <components/clipboard/host.h>
#include <common/functional/scope-exit.h>

#include <array>
#include <cstddef>
#include <thread>

namespace {

/**
 * @brief Verify import of common Apple pasteboard types offered by another application.
 * @param board Borrowed isolated AppKit pasteboard.
 * @return True when file URLs and TIFF images produce the portable representations.
 */
bool TestNativeFormats(NSPasteboard* board) {
    using namespace XOS::Clipboard;
    [board clearContents];
    if (![board writeObjects:@[ [NSURL fileURLWithPath:@"/tmp/clipboard-native.txt"] ]]) {
        return false;
    }
    const auto urls = Detail::ReadPasteboard(board, kUriList);
    if (!urls || !urls.GetValue().Get(kUriList) || urls.GetValue().Get(kUriList)->empty()) {
        return false;
    }
    NSBitmapImageRep* image =
        [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                pixelsWide:1
                                                pixelsHigh:1
                                             bitsPerSample:8
                                           samplesPerPixel:4
                                                  hasAlpha:YES
                                                  isPlanar:NO
                                            colorSpaceName:NSDeviceRGBColorSpace
                                               bytesPerRow:4
                                              bitsPerPixel:32];
    if (!image.bitmapData) {
        return false;
    }
    [image setColor:NSColor.redColor atX:0 y:0];
    [board clearContents];
    if (![board setData:image.TIFFRepresentation forType:NSPasteboardTypeTIFF]) {
        return false;
    }
    const auto png = Detail::ReadPasteboard(board, kPng);
    if (!png) {
        return false;
    }
    const auto bytes = png.GetValue().Get(kPng);
    return bytes && bytes->size() > 8 && (*bytes)[0] == std::byte{0x89} &&
           (*bytes)[1] == std::byte{'P'};
}

/**
 * @brief Verify worker submission to the real AppKit queue using a private pasteboard.
 * @param board Borrowed isolated pasteboard containing test text.
 * @return True when the callback runs on the main thread with the expected result.
 */
bool TestNativeDispatch(NSPasteboard* board) {
    using namespace XOS::Clipboard;
    auto host       = std::make_shared<Host>();
    host->dispatch_ = Detail::DispatchNative;
    host->read_  = [board](std::string_view mime) { return Detail::ReadPasteboard(board, mime); };
    host->write_ = [](const Data&) {
        return std::make_error_code(std::errc::operation_not_supported);
    };
    if (SetHost(host)) {
        return false;
    }
    const XOS::Common::ScopeExit reset([]() noexcept { static_cast<void>(SetHost(nullptr)); });
    const auto                   result = std::make_shared<std::atomic_int>(0);
    std::jthread                 worker([&]() {
        ReadTextAsync([result](TextResult text) {
            *result =
                NSThread.isMainThread && text && text.GetValue() == "portable clipboard" ? 1 : -1;
        });
    });
    worker.join();

    NSDate* timeout = [NSDate dateWithTimeIntervalSinceNow:2];
    while (*result == 0 && timeout.timeIntervalSinceNow > 0) {
        [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:timeout];
    }
    return *result == 1;
}

}  // namespace

/**
 * @brief Round-trip data through an isolated pasteboard without modifying the general board.
 * @return Zero when the native representations and selective reads are correct.
 */
int main() {
    using namespace XOS::Clipboard;
    @autoreleasepool {
        NSPasteboard* board = [NSPasteboard pasteboardWithUniqueName];
        if (!board) {
            return 2;
        }
        const XOS::Common::ScopeExit cleanup([board]() noexcept { [board releaseGlobally]; });
        constexpr std::string_view   html = "<p>clipboard</p>";
        constexpr std::string_view   uri  = "file:///tmp/clipboard-test.txt\r\n";
        constexpr std::array         binary{std::byte{0}, std::byte{8}, std::byte{255}};
        Data                         data;
        if (data.SetText("portable clipboard") || data.SetHtml(html) || data.SetUriList(uri) ||
            data.Set("application/x-clipboard-test", binary)) {
            return 1;
        }
        NSArray<NSPasteboardItem*>* items = Detail::MakePasteboardItems(data);
        if (![board writeObjects:items]) {
            return 2;
        }
        const auto format = Detail::ReadPasteboard(board, kText);
        const auto all    = Detail::ReadPasteboard(board, {});
        if (!format || !all || format.GetValue().GetText() != "portable clipboard" ||
            format.GetValue().GetRepresentations().size() != 1 || !all.GetValue().Get(kHtml) ||
            !all.GetValue().Get(kUriList) || !all.GetValue().Get("application/x-clipboard-test")) {
            return 3;
        }
        if (!TestNativeDispatch(board) || !TestNativeFormats(board)) {
            return 4;
        }
    }
    return 0;
}
