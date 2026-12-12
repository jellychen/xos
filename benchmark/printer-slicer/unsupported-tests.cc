/**
 * @file
 * @brief Verifies the fail-closed implementation even with exceptions disabled.
 */

#include "components/printer-slicer/slicer.h"
#include "components/printer-slicer/hosts/http-print-host.h"

#include <sstream>

namespace XOS::PrinterSlicer::Tests {

/**
 * @brief Requires the same structured result from all variant-returning operations.
 * @param result Result returned by a public operation.
 * @return True only for an explicit unsupported failure.
 */
template <typename Value>
bool IsUnsupported(const std::variant<Value, SliceError>& result) {
    const auto* failure = std::get_if<SliceError>(&result);
    return failure && failure->code_ == ErrorCode::UNSUPPORTED &&
           failure->message_ == "unsupported";
}

}

/**
 * @brief Verifies that no data is consumed or emitted and no callbacks are executed.
 * @return Zero on success or a failing operation group.
 */
int main() {
    using namespace XOS::PrinterSlicer;
    using namespace XOS::PrinterSlicer::Tests;
    constexpr auto                  kCode = ErrorCode::UNSUPPORTED;
    const MeshView                  mesh;
    const std::span<const Triangle> faces;
    std::ostringstream              output;
    std::istringstream              input("record");
    bool                            called = false;
    Pipeline                        pipeline;
    pipeline.observer_ = [&](Stage, std::span<const Layer>) { called = true; };
    if (IsCurrentSystemSupported() != XOS::SystemSupport::UNSUPPORTED ||
        IsSupportPhysicsAvailable() || pipeline.SetPrinterProfile({}).code_ != kCode ||
        !IsUnsupported(Slice(mesh, pipeline)) || !IsUnsupported(Slice(faces)) ||
        !IsUnsupported(SliceModel(mesh)) || !IsUnsupported(Slicer{}.Slice(faces)) ||
        !IsUnsupported(Slicer{}.Gcode(mesh)) || Slicer{}.Gcode(faces, output).code_ != kCode) {
        return 1;
    }
    if (ValidateGcodePlan({}).code_ != kCode || WriteGcode(output, {}).code_ != kCode ||
        SliceToGcode(mesh, output).code_ != kCode || SliceToGcode(faces, output).code_ != kCode ||
        !IsUnsupported(EstimatePrintTime({})) ||
        !IsUnsupported(EstimatePrintTime({}, {}, {}, {})) ||
        !IsUnsupported(MeasureSupportMaterial({})) || !IsUnsupported(BuildPreviewMesh({})) ||
        !IsUnsupported(BuildSupportMesh({})) || WriteLayer(output, {}, 0).code_ != kCode ||
        SlicedModel{}.WriteLayer(output, 0).code_ != kCode || !IsUnsupported(ReadLayer(input)) ||
        input.peek() != 'r' || !output.str().empty()) {
        return 2;
    }
    HttpPrintHost host(
        PrintProtocol::OCTOPRINT,
        "test.gcode",
        [&](std::string_view, StopToken) {
            called = true;
            return PhysicalPrinter{};
        },
        [&](const PhysicalPrinter&, const PrintUpload&, StopToken) {
            called = true;
            return 201u;
        });
    if (!IsUnsupported(host.Probe()) || host.UploadGcode(mesh, {}).code_ != kCode || called) {
        return 3;
    }
    return 0;
}
