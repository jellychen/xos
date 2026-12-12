/**
 * @file
 * @brief Implements the public API for targets without the required slicing runtime.
 * @details No geometry, streams, user callbacks or printer connections are accessed.
 */

#include "hosts/http-print-host.h"

namespace XOS::PrinterSlicer {

namespace {

/**
 * @brief Allocation-free failure shared by every unavailable operation.
 */
constexpr SliceError kUnsupported{ErrorCode::UNSUPPORTED, "unsupported"};

}

/**
 * @brief Declines indexed slicing without invoking any pipeline stage.
 * @return UNSUPPORTED.
 */
SliceResult Slice(const MeshView&, const Pipeline&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines direct slicing without borrowing any triangle data.
 * @return UNSUPPORTED.
 */
SliceResult Slice(std::span<const Triangle>, const Pipeline&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines retained slicing without allocating a mesh copy.
 * @return UNSUPPORTED.
 */
std::variant<SlicedModel, SliceError> SliceModel(const MeshView&, const Pipeline&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines motion preflight.
 * @return UNSUPPORTED.
 */
SliceError ValidateGcodePlan(std::span<const Layer>, const GcodeOptions&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines motion replay.
 * @return UNSUPPORTED.
 */
std::variant<double, SliceError>
EstimatePrintTime(std::span<const Layer>, const GcodeOptions&, const MotionProfile&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines cancellable motion replay.
 * @return UNSUPPORTED.
 */
std::variant<double, SliceError> EstimatePrintTime(
    std::span<const Layer>,
    const GcodeOptions&,
    const MotionProfile&,
    StopToken) noexcept {
    return kUnsupported;
}

/**
 * @brief Leaves the caller's G-code stream untouched.
 * @return UNSUPPORTED.
 */
SliceError WriteGcode(std::ostream&, std::span<const Layer>, const GcodeOptions&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines mesh export without creating a partial file.
 * @return UNSUPPORTED.
 */
SliceError
SliceToGcode(const MeshView&, std::ostream&, const Pipeline&, const GcodeOptions&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines triangle export without creating a partial file.
 * @return UNSUPPORTED.
 */
SliceError SliceToGcode(
    std::span<const Triangle>,
    std::ostream&,
    const Pipeline&,
    const GcodeOptions&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines support extrusion measurement.
 * @return UNSUPPORTED.
 */
std::variant<SupportMaterial, SliceError> MeasureSupportMaterial(
    std::span<const Layer>,
    double) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines layer geometry extraction.
 * @return UNSUPPORTED.
 */
PreviewResult BuildPreviewMesh(std::span<const Layer>, const PreviewOptions&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines support geometry extraction.
 * @return UNSUPPORTED.
 */
PreviewResult BuildSupportMesh(std::span<const Layer>, const PreviewOptions&) noexcept {
    return kUnsupported;
}

/**
 * @brief Leaves the destination record stream untouched.
 * @return UNSUPPORTED.
 */
SliceError WriteLayer(std::ostream&, const Layer&, std::size_t, LayerPart) noexcept {
    return kUnsupported;
}

/**
 * @brief Leaves the input record stream untouched.
 * @return UNSUPPORTED.
 */
std::variant<LayerRecord, SliceError> ReadLayer(std::istream&) noexcept {
    return kUnsupported;
}

/**
 * @brief Refuses to advertise valid output options without an exporter.
 * @return False.
 */
bool GcodeOptions::IsValid() const noexcept {
    return false;
}

/**
 * @brief Preserves the raw machine fields for inspection.
 * @return The stored options, which cannot pass export validation.
 */
GcodeOptions PrinterProfile::Gcode() const noexcept {
    return machine_.gcode_;
}

/**
 * @brief Refuses to approve a profile without export validation.
 * @return UNSUPPORTED.
 */
SliceError PrinterProfile::Validate() const noexcept {
    return kUnsupported;
}

/**
 * @brief Declines to certify a physical match without validation.
 * @return False.
 */
bool PrinterProfile::SameHardwareAndSpool(const PrinterProfile&) const noexcept {
    return false;
}

/**
 * @brief Preserves the current pipeline settings.
 * @return UNSUPPORTED.
 */
SliceError Pipeline::SetPrinterProfile(const PrinterProfile&) noexcept {
    return kUnsupported;
}

/**
 * @brief Declines support configuration checks.
 * @return UNSUPPORTED.
 */
SliceError SupportProfile::Validate(double) const noexcept {
    return kUnsupported;
}

/**
 * @brief Declines mechanical calibration checks.
 * @return UNSUPPORTED.
 */
SliceError TreeSupportMechanics::Validate(double) const noexcept {
    return kUnsupported;
}

/**
 * @brief Reports the absence of mechanical sizing.
 * @return False.
 */
bool IsSupportPhysicsAvailable() noexcept {
    return false;
}

/**
 * @brief Rejects staging before contacting any printer.
 * @return UNSUPPORTED.
 */
SliceError
PrintHost::UploadGcode(const MeshView&, const PrinterProfile&, const Pipeline&) noexcept {
    return kUnsupported;
}

/**
 * @brief Preserves the protocol selection without retaining callbacks.
 * @param protocol Requested host protocol.
 */
HttpPrintHost::HttpPrintHost(PrintProtocol protocol, std::string, Identify, Post)
    : protocol_(protocol) {
    static_cast<void>(protocol_);
}

/**
 * @brief Declines device identification without issuing a request.
 * @return UNSUPPORTED.
 */
std::variant<PhysicalPrinter, SliceError> HttpPrintHost::Probe(StopToken) {
    return kUnsupported;
}

/**
 * @brief Declines staging without issuing a request.
 * @return UNSUPPORTED.
 */
SliceError HttpPrintHost::Upload(const PhysicalPrinter&, std::string_view, StopToken) {
    return kUnsupported;
}

}
