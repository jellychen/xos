/**
 * @file
 * @brief Maps OctoPrint and Moonraker jobs to the application's HTTP client.
 */

#ifndef PRINTER_SLICER_HOSTS_HTTP_PRINT_HOST_H
#define PRINTER_SLICER_HOSTS_HTTP_PRINT_HOST_H

#include "../print-host.h"

#include <array>
#include <functional>
#include <utility>

namespace XOS::PrinterSlicer {

/**
 * @brief Selects the server API independently of the mechanical printer model.
 */
enum class PrintProtocol {
    /**
     * @brief OctoPrint local upload storage.
     */
    OCTOPRINT,
    /**
     * @brief Moonraker G-code storage.
     */
    MOONRAKER,
};

/**
 * @brief Borrows a single multipart/form-data request for one synchronous POST.
 * @details The transport owns the server base URL, headers and multipart encoding.
 * Copy the views before retaining them beyond the callback.
 */
struct PrintUpload {
    /**
     * @brief API path relative to the selected host's base URL.
     */
    std::string_view path_;

    /**
     * @brief Multipart file field, destination basename and unmodified G-code bytes.
     */
    std::string_view file_field_, filename_, bytes_;

    /**
     * @brief Text fields sent alongside the file. Both protocols disable automatic printing.
     */
    std::array<std::pair<std::string_view, std::string_view>, 2> fields_;
};

/**
 * @brief Binds one host protocol to a caller-provided HTTP client and a destination file.
 * @details Each instance represents one physical endpoint. Bind both operations to
 * the same endpoint and choose a fresh filename for each new job.
 */
class HttpPrintHost final : public PrintHost {
public:

    /**
     * @brief GET the supplied API path and report the verified physical binding.
     * The server version alone cannot identify an installed nozzle or printer.
     */
    using Identify =
        std::function<std::variant<PhysicalPrinter, SliceError>(std::string_view, StopToken)>;

    /**
     * @brief Verify the target, post the supplied multipart request and return its HTTP
     * status. Return a SliceError on transport failure or an invalid server response.
     * The transport must not follow a redirect to another device or retry an uncertain POST.
     */
    using Post = std::function<
        std::variant<unsigned, SliceError>(const PhysicalPrinter&, const PrintUpload&, StopToken)>;

    /**
     * @brief Creates a host without opening a connection.
     * @param protocol API offered by this server.
     * @param filename Destination basename with a .gcode suffix, without directories.
     * @param identify Device verification operation.
     * @param post Multipart transfer operation.
     */
    HttpPrintHost(PrintProtocol protocol, std::string filename, Identify identify, Post post);

    /**
     * @brief Queries the protocol endpoint and obtains its device binding.
     * @param stop Cooperative cancellation.
     * @return Selected printer or a configuration or connection failure.
     */
    [[nodiscard]] std::variant<PhysicalPrinter, SliceError> Probe(StopToken stop = {}) override;

private:

    /**
     * @brief Submits validated commands for storage without starting or selecting a job.
     * @param device Physical destination returned by Probe.
     * @param gcode Complete command bytes.
     * @param stop Cooperative cancellation.
     * @return NONE for a successful upload or a structured failure.
     */
    [[nodiscard]] SliceError
    Upload(const PhysicalPrinter& device, std::string_view gcode, StopToken stop) override;

    /**
     * @brief Protocol and destination file for this job.
     */
    PrintProtocol protocol_;
    std::string   filename_;

    /**
     * @brief Client operations retained for the lifetime of this binding.
     */
    Identify identify_;
    Post     post_;
};

}

#endif
