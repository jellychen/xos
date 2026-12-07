/**
 * @file apple.mm
 * @brief Publishes and reads MIME representations through Apple pasteboards.
 */

#include "native.h"

#include <memory>

#if defined(XOS_CLIPBOARD_APPKIT)
#include "apple-pasteboard.h"
#else
#import <UIKit/UIKit.h>
#endif

#import <ImageIO/ImageIO.h>

namespace XOS::Clipboard {
namespace {

/**
 * @brief Native identifier prefix for MIME types without a platform mapping.
 */
NSString* const kMimePrefix = @"org.xos.clipboard.mime.";

/**
 * @brief Encode a canonical public MIME name as a native pasteboard type.
 * @param mime Borrowed validated name.
 * @return Apple type identifier for the representation.
 */
NSString* NativeType(std::string_view mime) {
    if (mime == kText) {
        return @"public.utf8-plain-text";
    }
    if (mime == kHtml) {
        return @"public.html";
    }
    if (mime == kPng) {
        return @"public.png";
    }

    // Encode punctuation as well so the private identifier has a valid UTI spelling.
    NSMutableString* identifier = [kMimePrefix mutableCopy];
    for (const unsigned char byte : mime) {
        [identifier appendFormat:@"%02x", static_cast<unsigned int>(byte)];
    }
    return identifier;
}

/**
 * @brief Decode a hexadecimal digit from a private format name.
 * @param character UTF-16 code unit from a type identifier.
 * @return Digit value, or -1 for malformed input.
 */
int HexValue(unichar character) noexcept {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    return -1;
}

/**
 * @brief Resolve a native pasteboard type to its portable name.
 * @param type Type advertised by the source application.
 * @return Portable MIME name, or an empty name for an unknown type.
 */
std::string MimeType(NSString* type) {
    if ([type isEqualToString:@"public.utf8-plain-text"] ||
        [type isEqualToString:@"public.plain-text"] || [type isEqualToString:@"public.text"]) {
        return std::string(kText);
    }
    if ([type isEqualToString:@"public.html"]) {
        return std::string(kHtml);
    }
    if ([type isEqualToString:@"public.png"]) {
        return std::string(kPng);
    }
    if (![type hasPrefix:kMimePrefix]) {
        return {};
    }
    const NSUInteger length = type.length - kMimePrefix.length;
    if (length == 0 || length > 510 || length % 2 != 0) {
        return {};
    }
    std::string name;
    name.reserve(length / 2);
    for (NSUInteger i = kMimePrefix.length; i < type.length; i += 2) {
        const int high = HexValue([type characterAtIndex:i]);
        const int low  = HexValue([type characterAtIndex:i + 1]);
        if (high < 0 || low < 0) {
            return {};
        }
        name.push_back(static_cast<char>((high << 4) | low));
    }
    return name;
}

/**
 * @brief Read a native string's UTF-8 bytes.
 * @param value Borrowed native string.
 * @return Owned UTF-8 data, or nil when the conversion is unavailable.
 */
NSData* EncodeText(NSString* value) {
    if ([value lengthOfBytesUsingEncoding:NSUTF8StringEncoding] > Data::kMaxBytes) {
        return nil;
    }
    return [value dataUsingEncoding:NSUTF8StringEncoding];
}

/**
 * @brief Convert a native bitmap to PNG only when no encoded PNG is available.
 * @param image Borrowed native image.
 * @param item Destination MIME data.
 * @return Success or a size or encoding error.
 */
std::error_code StorePng(CGImageRef image, Data& item) {
    if (!image) {
        return {};
    }
    const auto height = CGImageGetHeight(image);
    const auto width  = CGImageGetWidth(image);
    if (height == 0 || width > Data::kMaxBytes / 8 / height) {
        return std::make_error_code(std::errc::message_size);
    }
    NSMutableData* encoded = [NSMutableData data];
    const auto     output  = CGImageDestinationCreateWithData(
        (__bridge CFMutableDataRef)encoded, CFSTR("public.png"), 1, nullptr);
    if (!output) {
        return std::make_error_code(std::errc::io_error);
    }
    CGImageDestinationAddImage(output, image, nullptr);
    const bool saved = CGImageDestinationFinalize(output);
    CFRelease(output);
    if (!saved) {
        return std::make_error_code(std::errc::io_error);
    }
    return item.Set(kPng, {static_cast<const std::byte*>(encoded.bytes), encoded.length});
}

/**
 * @brief Load standard and private pasteboard representations into a bounded item.
 * @param types Native types announced by the pasteboard.
 * @param requested MIME name to read, or empty for all readable types.
 * @param readBytes Callable that reads one announced type.
 * @return Owned data or a size error.
 */
template <typename Reader>
ReadResult ReadTypes(NSArray<NSString*>* types, std::string_view requested, Reader readBytes) {
    Data item;
    for (NSString* type in types) {
        const auto mime = MimeType(type);
        if (mime.empty() || (!requested.empty() && mime != requested) || item.Get(mime)) {
            continue;
        }
        NSData* bytes = readBytes(type);
        if (!bytes) {
            continue;
        }
        const auto error =
            item.Set(mime, {static_cast<const std::byte*>(bytes.bytes), bytes.length});
        if (error == std::errc::message_size) {
            return ReadResult::Failure(error);
        }
    }
    return ReadResult::Success(std::move(item));
}

#if defined(XOS_CLIPBOARD_APPKIT)
/**
 * @brief Convert AppKit's traditional TIFF clipboard image to the portable PNG format.
 * @param board Borrowed native clipboard or drag pasteboard.
 * @param item Destination data that may already contain PNG bytes.
 * @return Success or an image conversion error.
 */
std::error_code ReadImage(NSPasteboard* board, Data& item) {
    if (item.Get(kPng) || ![board availableTypeFromArray:@[ NSPasteboardTypeTIFF ]]) {
        return {};
    }
    NSData* bytes = [board dataForType:NSPasteboardTypeTIFF];
    if (!bytes || bytes.length > Data::kMaxBytes) {
        return std::make_error_code(bytes ? std::errc::message_size : std::errc::io_error);
    }
    const auto source = CGImageSourceCreateWithData((__bridge CFDataRef)bytes, nullptr);
    if (!source) {
        return std::make_error_code(std::errc::io_error);
    }
    NSDictionary* dimensions =
        CFBridgingRelease(CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr));
    const auto width =
        [dimensions[(__bridge NSString*)kCGImagePropertyPixelWidth] unsignedLongLongValue];
    const auto height =
        [dimensions[(__bridge NSString*)kCGImagePropertyPixelHeight] unsignedLongLongValue];
    if (width == 0 || height == 0 || width > Data::kMaxBytes / 8 / height) {
        CFRelease(source);
        return std::make_error_code(std::errc::message_size);
    }
    const auto image = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
    CFRelease(source);
    if (!image) {
        return std::make_error_code(std::errc::io_error);
    }
    const auto error = StorePng(image, item);
    CGImageRelease(image);
    return error;
}

/**
 * @brief Collect Finder file URLs or other URLs from a multi-item Apple pasteboard.
 * @param board Borrowed system pasteboard.
 * @param data Destination item already containing any portable URI representation.
 * @return Success or a representation size error.
 */
std::error_code ReadUrls(NSPasteboard* board, Data& data) {
    if (data.Get(kUriList)) {
        return {};
    }
    if (![board availableTypeFromArray:@[ NSPasteboardTypeFileURL, NSPasteboardTypeURL ]]) {
        return {};
    }
    NSArray<NSURL*>* urls = [board readObjectsForClasses:@[ NSURL.class ] options:nil];
    std::string      list;
    for (NSURL* url in urls) {
        NSData* bytes = EncodeText(url.absoluteString);
        if (!bytes || bytes.length == 0) {
            continue;
        }
        if (list.size() + bytes.length + 2 > Data::kMaxBytes) {
            return std::make_error_code(std::errc::message_size);
        }
        list.append(static_cast<const char*>(bytes.bytes), bytes.length);
        list.append("\r\n");
    }
    if (list.empty()) {
        return {};
    }
    return data.Set(kUriList, std::as_bytes(std::span(list)));
}

/**
 * @brief Add native URL items for applications that do not understand the private URI list.
 * @param items Prepared pasteboard items, with the first holding alternate representations.
 * @param bytes Borrowed UTF-8 URI list.
 */
void WriteUrls(NSMutableArray<NSPasteboardItem*>* items, std::span<const std::byte> bytes) {
    if (bytes.empty()) {
        return;
    }
    NSString*         text = [[NSString alloc] initWithBytes:bytes.data()
                                              length:bytes.size()
                                            encoding:NSUTF8StringEncoding];
    NSPasteboardItem* item = items.firstObject;
    for (NSString* line in
         [text componentsSeparatedByCharactersInSet:NSCharacterSet.newlineCharacterSet]) {
        if (line.length == 0 || [line hasPrefix:@"#"]) {
            continue;
        }
        NSURL* url = [NSURL URLWithString:line];
        if (!url.scheme) {
            continue;
        }
        if (!item) {
            item = [[NSPasteboardItem alloc] init];
            [items addObject:item];
        }
        [item setString:url.absoluteString
                forType:url.fileURL ? NSPasteboardTypeFileURL : NSPasteboardTypeURL];
        item = nil;
    }
}
#endif

}  // namespace

#if defined(XOS_CLIPBOARD_APPKIT)
/**
 * @brief Read one consistent AppKit pasteboard snapshot.
 * @param board Borrowed Apple clipboard or drag pasteboard.
 * @param mime Optional requested format.
 * @return Owned results or a retry error if the pasteboard changed during the read.
 */
ReadResult Detail::ReadPasteboard(NSPasteboard* board, std::string_view mime) {
    const auto revision = board.changeCount;
    auto       result   = ReadTypes(board.types, mime, [board](NSString* type) {
        if ([type isEqualToString:NSPasteboardTypeString]) {
            return EncodeText([board stringForType:type]);
        }
        return [board dataForType:type];
    });
    if (result && (mime.empty() || mime == kUriList)) {
        if (const auto error = ReadUrls(board, result.GetValue())) {
            return ReadResult::Failure(error);
        }
    }
    if (result && (mime.empty() || mime == kPng)) {
        if (const auto error = ReadImage(board, result.GetValue()); error && !mime.empty()) {
            return ReadResult::Failure(error);
        }
    }
    if (board.changeCount != revision) {
        return ReadResult::Failure(std::make_error_code(std::errc::resource_unavailable_try_again));
    }
    return result;
}

/**
 * @brief Prepare a native representation group and additional Finder-compatible file items.
 * @param data Borrowed portable item.
 * @return Native items ready for AppKit ownership, or nil on conversion failure.
 */
NSArray<NSPasteboardItem*>* Detail::MakePasteboardItems(const Data& data) {
    NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
    for (const auto& [mime, bytes] : data.GetRepresentations()) {
        bool prepared = false;
        if (mime == kText) {
            NSString* text = bytes.empty() ? @""
                                           : [[NSString alloc] initWithBytes:bytes.data()
                                                                      length:bytes.size()
                                                                    encoding:NSUTF8StringEncoding];
            prepared       = text && [item setString:text forType:NSPasteboardTypeString];
        } else {
            NSData* value = [NSData dataWithBytes:bytes.data() length:bytes.size()];
            prepared      = [item setData:value forType:NativeType(mime)];
        }
        if (!prepared) {
            return nil;
        }
    }
    NSMutableArray<NSPasteboardItem*>* items = [NSMutableArray array];
    if (item.types.count > 0) {
        [items addObject:item];
    }
    if (const auto urls = data.Get(kUriList)) {
        WriteUrls(items, *urls);
    }
    return items;
}
#endif

/**
 * @brief Run on the main thread or enqueue an operation without blocking the caller.
 * @param task Clipboard operation with owned inputs and completion.
 * @return Success once the main queue owns the task.
 */
std::error_code Detail::DispatchNative(std::function<void()> task) {
    if (NSThread.isMainThread) {
        task();
    } else {
        auto queued = std::make_unique<std::function<void()>>(std::move(task));
        dispatch_async_f(
            dispatch_get_main_queue(), queued.release(), +[](void* context) {
                const std::unique_ptr<std::function<void()>> work(
                    static_cast<std::function<void()>*>(context));
                (*work)();
            });
    }
    return {};
}

/**
 * @brief Read permitted representations from the main-thread system pasteboard.
 * @param mime Optional requested MIME name.
 * @return Owned data or a backend error.
 */
ReadResult Detail::ReadNative(std::string_view mime) {
    if (!NSThread.isMainThread) {
        return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    @autoreleasepool {
#if defined(XOS_CLIPBOARD_APPKIT)
        return Detail::ReadPasteboard(NSPasteboard.generalPasteboard, mime);
#else
        if (UIApplication.sharedApplication.applicationState != UIApplicationStateActive) {
            return ReadResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
        }
        UIPasteboard* board  = UIPasteboard.generalPasteboard;
        auto          result = ReadTypes(board.pasteboardTypes, mime, [board](NSString* type) {
            if (MimeType(type) == kText) {
                return EncodeText(board.string);
            }
            return [board dataForPasteboardType:type];
        });
        if (result && (mime.empty() || mime == kPng) && !result.GetValue().Get(kPng) &&
            board.hasImages) {
            if (const auto error = StorePng(board.image.CGImage, result.GetValue());
                error && !mime.empty()) {
                return ReadResult::Failure(error);
            }
        }
        return result;
#endif
    }
}

/**
 * @brief Translate the item before replacing the system clipboard.
 * @param data Borrowed portable MIME payload.
 * @return Success or a native publication error.
 */
std::error_code Detail::WriteNative(const Data& data) {
    if (!NSThread.isMainThread) {
        return std::make_error_code(std::errc::operation_not_permitted);
    }
    @autoreleasepool {
#if defined(XOS_CLIPBOARD_APPKIT)
        NSArray<NSPasteboardItem*>* items = Detail::MakePasteboardItems(data);
        if (!items) {
            return std::make_error_code(std::errc::io_error);
        }
        NSPasteboard* board = NSPasteboard.generalPasteboard;
        [board clearContents];
        if (items.count > 0 && ![board writeObjects:items]) {
            return std::make_error_code(std::errc::io_error);
        }
#else
        if (UIApplication.sharedApplication.applicationState != UIApplicationStateActive) {
            return std::make_error_code(std::errc::operation_not_permitted);
        }
        NSMutableDictionary<NSString*, id>* item = [NSMutableDictionary dictionary];
        for (const auto& [mime, bytes] : data.GetRepresentations()) {
            if (mime == kText) {
                item[NativeType(mime)] =
                    bytes.empty() ? @""
                                  : [[NSString alloc] initWithBytes:bytes.data()
                                                             length:bytes.size()
                                                           encoding:NSUTF8StringEncoding];
            } else {
                item[NativeType(mime)] = [NSData dataWithBytes:bytes.data() length:bytes.size()];
            }
        }
        UIPasteboard.generalPasteboard.items = item.count == 0 ? @[] : @[ item ];
#endif
        return {};
    }
}

}  // namespace XOS::Clipboard
