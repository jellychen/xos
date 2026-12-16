/**
 * @file check-resize.swift
 * @brief Sample only the isolated test window after WindowServer composition.
 *
 * Run with the path to pocket_folder_tests. The test needs screen recording access.
 * It never captures system audio or persists window contents.
 */
import AppKit
import AVFoundation
import Foundation
import ScreenCaptureKit

/// Track the fixed canvas regions around the moving controls, in sRGB.
private final class PixelProbe: NSObject, SCStreamOutput {
    private var samples = 0
    private var blank = 0
    private var mismatches = 0
    private var widths = Set<Int>()

    /// The transparent surround has an explicit chroma key outside the rounded window.
    func stream(_ stream: SCStream, didOutputSampleBuffer sample: CMSampleBuffer,
                of type: SCStreamOutputType) {
        guard let image = sample.imageBuffer,
              let info = CMSampleBufferGetSampleAttachmentsArray(sample, createIfNecessary: false)
                  as? [[SCStreamFrameInfo: Any]],
              let status = info.first?[.status] as? Int,
              status == SCFrameStatus.complete.rawValue,
              CVPixelBufferLockBaseAddress(image, .readOnly) == kCVReturnSuccess else { return }
        defer { CVPixelBufferUnlockBaseAddress(image, .readOnly) }
        guard let pixels = CVPixelBufferGetBaseAddress(image)?.assumingMemoryBound(to: UInt32.self)
        else { return }
        let stride = CVPixelBufferGetBytesPerRow(image) / 4
        let width = CVPixelBufferGetWidth(image)
        let height = CVPixelBufferGetHeight(image)
        let x = width / 2
        let y = height / 2
        func rgb(_ i: Int, _ j: Int) -> UInt32 { pixels[j * stride + i] & 0xffffff }
        let key = rgb(0, 0)
        var top = 0, bottom = height - 1, left = 0, right = width - 1
        while top < height && rgb(x, top) == key { top += 1 }
        while bottom > top && rgb(x, bottom) == key { bottom -= 1 }
        while left < width && rgb(left, y) == key { left += 1 }
        while right > left && rgb(right, y) == key { right -= 1 }
        guard right - left > 800 && bottom - top > 600 else {
            blank += 1
            return
        }
        widths.insert(right - left + 1)
        samples += 1
        // The toolbar and status strip have the same fill at both backing scales.
        let mid = (left + right) / 2
        let bar = rgb(mid, top + 18)
        let footer = rgb(mid, bottom - 8)
        let edge = rgb(right - 46, bottom - 6)
        if bar != 0x181818 && bar == footer && footer == edge {
            blank += 1
        } else if bar != 0x181818 || footer != 0x181818 || edge != 0x181818 {
            mismatches += 1
        }
    }

    /// Reject incomplete or stationary captures even when there are no bad pixels.
    func verify() -> Bool {
        print("Visible frames=\(samples) widths=\(widths.count) blank=\(blank) mismatches=\(mismatches)")
        return samples >= 60 && widths.count >= 12 && blank == 0 && mismatches == 0
    }
}

@main private struct WindowTest {
    /// Launch a new test process and match both its PID and its reported window number.
    static func main() async throws {
        _ = NSApplication.shared
        guard CommandLine.arguments.count == 2 else { exit(2) }
        let process = Process()
        let output = Pipe()
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        process.executableURL = URL(fileURLWithPath: CommandLine.arguments[1])
        process.arguments = [folder.path]
        var environment = ProcessInfo.processInfo.environment
        environment["POCKET_RESIZE_TEST"] = "1"
        environment["POCKET_GPU_TEST"] = "1"
        environment["POCKET_MOVE_TEST"] = "1"
        process.environment = environment
        process.standardOutput = output
        try process.run()
        var verified = false
        for try await line in output.fileHandleForReading.bytes.lines {
            print(line)
            let prefix = "Resize window="
            guard line.hasPrefix(prefix), let number = UInt32(line.dropFirst(prefix.count)) else { continue }
            let content = try await SCShareableContent.excludingDesktopWindows(true, onScreenWindowsOnly: true)
            guard let window = content.windows.first(where: {
                $0.windowID == number && $0.owningApplication?.processID == process.processIdentifier
            }) else { exit(3) }
            let filter = SCContentFilter(desktopIndependentWindow: window)
            let settings = SCStreamConfiguration()
            settings.width = 2880
            settings.height = 1740
            settings.scalesToFit = false
            settings.minimumFrameInterval = CMTime(value: 1, timescale: 120)
            settings.ignoreShadowsSingleWindow = true
            settings.showsCursor = false
            settings.capturesAudio = false
            settings.pixelFormat = kCVPixelFormatType_32BGRA
            settings.colorSpaceName = CGColorSpace.sRGB
            let surround = CGColor(red: 0, green: 1, blue: 0, alpha: 1)
            defer { withExtendedLifetime(surround) {} }
            settings.backgroundColor = surround
            let stream = SCStream(filter: filter, configuration: settings, delegate: nil)
            let probe = PixelProbe()
            let queue = DispatchQueue(label: "window-test.pixels")
            try stream.addStreamOutput(probe, type: .screen, sampleHandlerQueue: queue)
            try await stream.startCapture()
            // Stop before the test window closes and its compositor surface disappears.
            try await Task.sleep(nanoseconds: 6_000_000_000)
            try await stream.stopCapture()
            verified = queue.sync { probe.verify() }
        }
        process.waitUntilExit()
        if !verified || process.terminationStatus != 0 { exit(1) }
    }
}
