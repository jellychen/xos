/**
 * @file
 * @brief Implements upload-only request mapping for supported printer hosts.
 */

#include "http-print-host.h"

#include <algorithm>

namespace XOS::PrinterSlicer {

/**
 * @brief Retains a protocol, filename and client operations without making a request.
 * @param protocol API for the endpoint.
 * @param filename Single destination file.
 * @param identify Printer verification callback.
 * @param post Synchronous multipart callback.
 */
HttpPrintHost::HttpPrintHost(
    PrintProtocol protocol,
    std::string   filename,
    Identify      identify,
    Post          post)
    : protocol_(protocol),
      filename_(std::move(filename)),
      identify_(std::move(identify)),
      post_(std::move(post)) {
}

/**
 * @brief Verifies the transport setup before querying the selected print service.
 * @param stop Cancellation token passed to the HTTP client.
 * @return Bound physical printer or a structured failure.
 */
std::variant<PhysicalPrinter, SliceError> HttpPrintHost::Probe(StopToken stop) {
    if (stop.stop_requested()) {
        return SliceError{ErrorCode::CANCELLED, "Cancelled before printer identification."};
    }
    if (protocol_ != PrintProtocol::OCTOPRINT && protocol_ != PrintProtocol::MOONRAKER) {
        return SliceError{ErrorCode::UNSUPPORTED, "unsupported"};
    }
    if (!identify_ || !post_) {
        return SliceError{ErrorCode::INVALID_OPTIONS, "Missing printer transport."};
    }
    if (filename_.size() <= 6 || !filename_.ends_with(".gcode") || filename_.front() == '.' ||
        filename_.find_first_of("/\\\"") != std::string::npos ||
        std::ranges::any_of(filename_, [](unsigned char c) { return c < 32 || c == 127; })) {
        return SliceError{ErrorCode::INVALID_OPTIONS, "Expected a single G-code filename."};
    }
    try {
        const auto path = protocol_ == PrintProtocol::OCTOPRINT ? "/api/version" : "/server/info";
        return identify_(path, stop);
    } catch (const std::bad_alloc&) {
        return SliceError{ErrorCode::RESOURCE_LIMIT, "Insufficient memory to identify printer."};
    } catch (...) {
        return SliceError{ErrorCode::IO_ERROR, "Printer identification failed."};
    }
}

/**
 * @brief Maps a verified upload to the host's native multipart fields.
 * @param device Physical target the client must still be connected to.
 * @param gcode Command bytes borrowed during transfer.
 * @param stop Cooperative cancellation.
 * @return NONE on creation, otherwise an error without automatically retrying.
 */
SliceError
HttpPrintHost::Upload(const PhysicalPrinter& device, std::string_view gcode, StopToken stop) {
    const bool  octo = protocol_ == PrintProtocol::OCTOPRINT;
    PrintUpload request{
        octo ? "/api/files/local" : "/server/files/upload", "file", filename_, gcode, {}};
    request.fields_[0] = {"print", "false"};
    request.fields_[1] = octo ? std::pair{"select", "false"} : std::pair{"root", "gcodes"};
    const auto reply   = post_(device, request, stop);
    if (const auto* error = std::get_if<SliceError>(&reply)) {
        if (error->code_ != ErrorCode::NONE) {
            return *error;
        }
        return {ErrorCode::IO_ERROR, "Missing upload confirmation."};
    }
    const auto status = std::get<unsigned>(reply);
    /*
     * Both upload endpoints confirm creation with HTTP 201. A generic 200
     * can be a web page from the front end and does not confirm file creation.
     */
    if (status == 201) {
        return {};
    }
    if (status == 409) {
        return {ErrorCode::IO_ERROR, "Print host reported a file conflict."};
    }
    return {ErrorCode::IO_ERROR, "Print host did not confirm file creation."};
}

}
