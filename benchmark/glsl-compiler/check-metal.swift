/**
 * @file check-metal.swift
 * @brief Compiles emitted Metal stages and checks buffer results and offscreen pixels on the local GPU.
 */

import Foundation
import Metal

/**
 * @brief Reads native words without assuming alignment of the underlying Data storage.
 * @param url Fixture file including two trailing guard words.
 * @return One word per buffer element.
 * @throws An error if the fixture is unreadable or contains a partial workgroup.
 */
func readWords(_ url: URL) throws -> [UInt32] {
    let data = try Data(contentsOf: url)
    guard data.count >= 40 && (data.count - 8) % 32 == 0 else {
        throw NSError(domain: "Invalid buffer size at \(url.path)", code: 8)
    }
    return data.withUnsafeBytes { bytes in
        (0..<(data.count / 4)).map { bytes.loadUnaligned(fromByteOffset: $0 * 4, as: UInt32.self) }
    }
}

/**
 * @brief Checks vertex shading, interpolation, fragment coordinates, discard and swizzling.
 * @param device Local GPU.
 * @param vertex Vertex fixture consuming a position and normal per vertex.
 * @param fragment Fragment fixture discarding the left half of the target.
 * @return Total number of pixels compared.
 * @throws An error for any pipeline failure or mismatched component.
 */
func checkRaster(_ device: MTLDevice, _ vertex: MTLFunction, _ fragment: MTLFunction) throws -> Int {
    let layout = MTLVertexDescriptor()
    for index in 0..<2 {
        layout.attributes[index].format = .float3
        layout.attributes[index].offset = index * 12
        layout.attributes[index].bufferIndex = 0
    }
    layout.layouts[0].stride = 24
    let descriptor = MTLRenderPipelineDescriptor()
    descriptor.vertexDescriptor = layout
    descriptor.vertexFunction = vertex
    descriptor.fragmentFunction = fragment
    descriptor.colorAttachments[0].pixelFormat = .rgba8Unorm
    let pipeline = try device.makeRenderPipelineState(descriptor: descriptor)
    let size = 16
    let surface = MTLTextureDescriptor.texture2DDescriptor(pixelFormat: .rgba8Unorm, width: size,
                                                          height: size, mipmapped: false)
    surface.usage = .renderTarget
    surface.storageMode = .shared
    guard let texture = device.makeTexture(descriptor: surface), let queue = device.makeCommandQueue() else {
        throw NSError(domain: "Cannot allocate Metal render target", code: 9)
    }
    let pass = MTLRenderPassDescriptor()
    pass.colorAttachments[0].texture = texture
    pass.colorAttachments[0].loadAction = .clear
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0)
    pass.colorAttachments[0].storeAction = .store
    for normal: Float in [1, -1] {
        let vertices: [Float] = [-1, -1, 0, 0, normal, 0, 3, -1, 0, 0, normal, 0, -1, 3, 0, 0, normal, 0]
        guard let commands = queue.makeCommandBuffer(),
              let encoder = commands.makeRenderCommandEncoder(descriptor: pass) else {
            throw NSError(domain: "Cannot encode Metal draw", code: 10)
        }
        encoder.setRenderPipelineState(pipeline)
        vertices.withUnsafeBytes { bytes in
            encoder.setVertexBytes(bytes.baseAddress!, length: bytes.count, index: 0)
        }
        encoder.drawPrimitives(type: .triangle, vertexStart: 0, vertexCount: 3)
        encoder.endEncoding()
        commands.commit()
        commands.waitUntilCompleted()
        if let error = commands.error { throw error }
        var pixels = [UInt8](repeating: 0, count: size * size * 4)
        texture.getBytes(&pixels, bytesPerRow: size * 4, from: MTLRegionMake2D(0, 0, size, size), mipmapLevel: 0)
        let color = normal > 0 ? [115, 184, 230, 255] : [77, 51, 38, 255]
        for i in pixels.indices {
            let x = i / 4 % size
            let expected = x < 8 ? 0 : color[i % 4]
            let tolerance = x < 8 || i % 4 == 3 ? 0 : 1
            guard abs(Int(pixels[i]) - expected) <= tolerance else {
                throw NSError(domain: "Pixel byte \(i) expected \(expected) got \(pixels[i])", code: 11)
            }
        }
    }
    return size * size * 2
}

guard let device = MTLCreateSystemDefaultDevice() else {
    throw NSError(domain: "No Metal device", code: 1)
}

let sources = CommandLine.arguments.dropFirst()
var lanes = 0
var vertex, fragment: MTLFunction?
for path in sources {
    let source = try String(contentsOfFile: path, encoding: .utf8)
    let library = try device.makeLibrary(source: source, options: nil)
    guard let function = library.makeFunction(name: "main0") else {
        throw NSError(domain: "Missing main0 in \(path)", code: 2)
    }
    let file = URL(fileURLWithPath: path)
    let semantic = file.deletingLastPathComponent().lastPathComponent == "semantic"
    if !semantic && !path.hasSuffix(".comp.metal") {
        let expected: MTLFunctionType = path.hasSuffix(".vert.metal") ? .vertex : .fragment
        guard function.functionType == expected else {
            throw NSError(domain: "Unexpected Metal stage in \(path)", code: 3)
        }
        if file.lastPathComponent == "0.vert.metal" { vertex = function }
        if file.lastPathComponent == "23.frag.metal" { fragment = function }
        continue
    }

    /*
     * The two guard words must survive every dispatch, including partial writes.
     */
    let pipeline = try device.makeComputePipelineState(function: function)
    let input: [UInt32]
    let expected: [UInt32]
    if semantic {
        let folder = file.deletingLastPathComponent()
        input = try readWords(folder.appendingPathComponent("input.bin"))
        expected = try readWords(file.deletingPathExtension().appendingPathExtension("expected"))
        guard input.count == expected.count else {
            throw NSError(domain: "Invalid reference for \(path)", code: 7)
        }
    } else {
        input = (0..<10).map { UInt32($0 * 3 + 1) }
        expected = input.indices.map { input[$0] + ($0 < 8 ? 1 : 0) }
    }
    let count = input.count - 2
    guard let buffer = device.makeBuffer(bytes: input, length: input.count * 4, options: .storageModeShared),
          let queue = device.makeCommandQueue(),
          let commands = queue.makeCommandBuffer(),
          let encoder = commands.makeComputeCommandEncoder() else {
        throw NSError(domain: "Cannot create Metal test resources", code: 4)
    }
    encoder.setComputePipelineState(pipeline)
    encoder.setBuffer(buffer, offset: 0, index: 1)
    encoder.dispatchThreadgroups(MTLSize(width: count / 8, height: 1, depth: 1),
                                 threadsPerThreadgroup: MTLSize(width: semantic ? 8 : 4, height: semantic ? 1 : 2, depth: 1))
    encoder.endEncoding()
    commands.commit()
    commands.waitUntilCompleted()
    if let error = commands.error {
        throw error
    }
    let result = buffer.contents().bindMemory(to: UInt32.self, capacity: input.count)
    for i in input.indices {
        guard result[i] == expected[i] else {
            throw NSError(domain: "\(path) lane \(i) expected \(expected[i]) got \(result[i])", code: 5)
        }
    }
    lanes += count
}
guard lanes > 0 else {
    throw NSError(domain: "Missing compute fixture", code: 6)
}
guard let vertex, let fragment else {
    throw NSError(domain: "Missing raster fixtures", code: 12)
}
let pixels = try checkRaster(device, vertex, fragment)
print("Compiled \(sources.count) MSL shaders and verified \(lanes) compute results and \(pixels) pixels on \(device.name).")
