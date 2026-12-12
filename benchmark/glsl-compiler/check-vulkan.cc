/**
 * @file check-vulkan.cc
 * @brief Executes independent and generated compute modules on a local Vulkan device.
 */

#define VULKAN_HPP_ENABLE_DYNAMIC_LOADER_TOOL 0
#include <vulkan/vulkan_raii.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <string_view>
#include <cstdlib>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

#include <dlfcn.h>

namespace XOS::Glsl::Test {

using Words = std::vector<std::uint32_t>;

/**
 * @brief Reads a complete array of native words.
 * @param path Module or expected result file.
 * @return Owned words.
 * @throws std::runtime_error If the input is empty, truncated or unreadable.
 */
static Words Read(const char* path) {
    std::ifstream        input(path, std::ios::binary | std::ios::ate);
    const std::streamoff bytes = input.tellg();
    if (bytes <= 0 || bytes % 4) {
        throw std::runtime_error(path);
    }
    Words words(std::size_t(bytes) / 4);
    input.seekg(0);
    if (!input.read(reinterpret_cast<char*>(words.data()), bytes)) {
        throw std::runtime_error(path);
    }
    return words;
}

/**
 * @brief Runs one module with a fresh buffer and checks the two words beyond the dispatch.
 * @param gpu Physical device for memory selection.
 * @param device Logical device with one compute queue.
 * @param family Compute queue family.
 * @param input Initial buffer shared with the Metal test.
 * @param expected Reference words including the guards.
 * @param path SPIR-V module to execute.
 * @param specialize Override the boolean and integer constants in the specialization test.
 * @return True on exact agreement at every index.
 * @throws std::runtime_error On a device or input failure.
 */
static bool Dispatch(
    const vk::raii::PhysicalDevice& gpu,
    const vk::raii::Device&         device,
    std::uint32_t                   family,
    const Words&                    input,
    const Words&                    expected,
    const char*                     path,
    bool                            specialize) {
    /*
     * Declare memory first so the buffer is destroyed before its backing allocation.
     */
    const auto             size = expected.size() * sizeof(std::uint32_t);
    vk::raii::DeviceMemory memory(nullptr);
    const auto buffer = device.createBuffer({{}, size, vk::BufferUsageFlagBits::eStorageBuffer});
    const auto requirements = buffer.getMemoryRequirements();
    const auto properties   = gpu.getMemoryProperties();
    constexpr auto kFlags =
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent;
    for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if ((requirements.memoryTypeBits & (1u << i)) &&
            (properties.memoryTypes[i].propertyFlags & kFlags) == kFlags) {
            memory = device.allocateMemory({requirements.size, i});
            break;
        }
    }
    if (!*memory) {
        throw std::runtime_error("No coherent host-visible memory");
    }
    buffer.bindMemory(*memory, 0);
    auto* data = static_cast<std::uint32_t*>(memory.mapMemory(0, size));
    std::copy(input.begin(), input.end(), data);

    /*
     * All test languages share a single std430 uint array at set zero, binding one.
     */
    constexpr auto                       kStorage = vk::DescriptorType::eStorageBuffer;
    const vk::DescriptorSetLayoutBinding binding(1, kStorage, 1, vk::ShaderStageFlagBits::eCompute);
    const auto                   layout = device.createDescriptorSetLayout({{}, 1, &binding});
    const vk::DescriptorPoolSize count(kStorage, 1);
    const auto                   pool = device.createDescriptorPool(
        {vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet, 1, 1, &count});
    const auto                     sets = device.allocateDescriptorSets({*pool, 1, &*layout});
    const vk::DescriptorBufferInfo range(*buffer, 0, size);
    device.updateDescriptorSets(
        vk::WriteDescriptorSet(*sets[0], 1, 0, 1, kStorage, nullptr, &range), {});
    const auto pipelineLayout = device.createPipelineLayout({{}, 1, &*layout});
    /*
     * Build each pipeline from the exact words already checked by spirv-val.
     */
    const auto words  = Read(path);
    const auto module = device.createShaderModule({{}, words.size() * 4, words.data()});
    const vk::SpecializationMapEntry entries[] = {
        {0, 0, 4},
        {1, 4, 4}
    };
    const std::uint32_t                     values[] = {1u, 17u};
    const vk::SpecializationInfo            overrides(2, entries, sizeof(values), values);
    const vk::PipelineShaderStageCreateInfo stage(
        {}, vk::ShaderStageFlagBits::eCompute, *module, "main", specialize ? &overrides : nullptr);
    const auto pipeline = device.createComputePipeline(nullptr, {{}, stage, *pipelineLayout});
    const auto commands = device.createCommandPool({{}, family});
    const auto buffers =
        device.allocateCommandBuffers({*commands, vk::CommandBufferLevel::ePrimary, 1});
    const auto&    command  = buffers[0];
    constexpr auto kCompute = vk::PipelineBindPoint::eCompute;
    command.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    command.bindPipeline(kCompute, *pipeline);
    command.bindDescriptorSets(kCompute, *pipelineLayout, 0, *sets[0], {});
    command.dispatch(std::uint32_t((expected.size() - 2) / 8), 1, 1);

    /*
     * Wait for shader stores to become visible to the host before reading mapped memory.
     */
    const vk::MemoryBarrier barrier(
        vk::AccessFlagBits::eShaderWrite, vk::AccessFlagBits::eHostRead);
    command.pipelineBarrier(
        vk::PipelineStageFlagBits::eComputeShader,
        vk::PipelineStageFlagBits::eHost,
        {},
        barrier,
        {},
        {});
    command.end();
    auto queue = device.getQueue(family, 0);
    queue.submit(vk::SubmitInfo(0, nullptr, nullptr, 1, &*command));
    queue.waitIdle();
    bool ok = true;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (data[i] != expected[i]) {
            std::cerr << path << " lane " << i << " expected " << expected[i] << " got " << data[i]
                      << "\n";
            ok = false;
            break;
        }
    }
    memory.unmapMemory();
    return ok;
}

/**
 * @brief Draws two Picasso instances with distinct packed colors and compares every pixel.
 * @param gpu Physical Vulkan device.
 * @param device Logical device with one graphics queue.
 * @param family Graphics queue family.
 * @param files Two vertex paths followed by two fragment paths.
 * @return True when all four pipeline combinations produce the same expected image.
 * @throws std::runtime_error If device allocation, module loading or rendering fails.
 */
static bool Raster(
    const vk::raii::PhysicalDevice& gpu,
    const vk::raii::Device&         device,
    std::uint32_t                   family,
    char**                          files) {
    constexpr std::uint32_t kWidth  = 32;
    constexpr std::uint32_t kHeight = 16;
    constexpr std::uint32_t kOffset = 256;
    constexpr auto          kFormat = vk::Format::eR8G8B8A8Unorm;
    constexpr auto          kColor  = vk::ImageAspectFlagBits::eColor;
    const auto allocate = [&](vk::MemoryRequirements requirements, vk::MemoryPropertyFlags flags) {
        const auto properties = gpu.getMemoryProperties();
        for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
            if ((requirements.memoryTypeBits & (1u << i)) &&
                (properties.memoryTypes[i].propertyFlags & flags) == flags) {
                return device.allocateMemory({requirements.size, i});
            }
        }
        throw std::runtime_error("Missing memory type for raster test");
    };

    /*
     * The first two 40-byte records hold instance attributes. The transfer writes
     * only the disjoint pixel region beginning at kOffset.
     */
    vk::raii::DeviceMemory host(nullptr), backing(nullptr);
    const auto             buffer = device.createBuffer(
        {{},
                     kOffset + kWidth * kHeight * 4,
                     vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eTransferDst});
    host = allocate(
        buffer.getMemoryRequirements(),
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    buffer.bindMemory(*host, 0);
    auto*               bytes    = static_cast<std::uint8_t*>(host.mapMemory(0, VK_WHOLE_SIZE));
    const std::uint32_t colors[] = {0xff17395b, 0x80d2a643};
    for (int i = 0; i < 2; ++i) {
        const auto  x        = float(i) - 1.0f;
        const float coords[] = {x, x + 1, x, x + 1, 0.5f, 0.5f, -0.5f, -0.5f};
        std::memcpy(bytes + i * 40, coords, 32);
        std::memcpy(bytes + i * 40 + 32, &colors[i], 4);
        std::memset(bytes + i * 40 + 36, 255, 4);
    }
    const auto image = device.createImage({
        {},
        vk::ImageType::e2D,
        kFormat,
        {kWidth, kHeight, 1},
        1,
        1,
        vk::SampleCountFlagBits::e1,
        vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc
    });
    backing          = allocate(image.getMemoryRequirements(), {});
    image.bindMemory(*backing, 0);
    const auto                      view = device.createImageView({
        {},
        *image, vk::ImageViewType::e2D, kFormat, {},
        {kColor, 0, 1, 0, 1}
    });
    const vk::AttachmentDescription attachment(
        {},
        kFormat,
        vk::SampleCountFlagBits::e1,
        vk::AttachmentLoadOp::eClear,
        vk::AttachmentStoreOp::eStore,
        vk::AttachmentLoadOp::eDontCare,
        vk::AttachmentStoreOp::eDontCare,
        vk::ImageLayout::eUndefined,
        vk::ImageLayout::eTransferSrcOptimal);
    const vk::AttachmentReference color(0, vk::ImageLayout::eColorAttachmentOptimal);
    const vk::SubpassDescription  subpass(
        {}, vk::PipelineBindPoint::eGraphics, 0, nullptr, 1, &color);
    const vk::SubpassDependency transfer(
        0,
        VK_SUBPASS_EXTERNAL,
        vk::PipelineStageFlagBits::eColorAttachmentOutput,
        vk::PipelineStageFlagBits::eTransfer,
        vk::AccessFlagBits::eColorAttachmentWrite,
        vk::AccessFlagBits::eTransferRead);
    const auto pass = device.createRenderPass({{}, 1, &attachment, 1, &subpass, 1, &transfer});
    const auto framebuffer = device.createFramebuffer({{}, *pass, 1, &*view, kWidth, kHeight, 1});
    const auto layout      = device.createPipelineLayout({});
    const vk::VertexInputBindingDescription   binding(0, 40, vk::VertexInputRate::eInstance);
    const vk::VertexInputAttributeDescription attributes[] = {
        {0, 0, vk::Format::eR32G32B32A32Sfloat,  0},
        {1, 0, vk::Format::eR32G32B32A32Sfloat, 16},
        {2, 0,         vk::Format::eR32G32Uint, 32}
    };
    const vk::PipelineVertexInputStateCreateInfo   vertex({}, 1, &binding, 3, attributes);
    const vk::PipelineInputAssemblyStateCreateInfo assembly(
        {}, vk::PrimitiveTopology::eTriangleStrip);
    const vk::Viewport                             viewport(0, 0, kWidth, kHeight, 0, 1);
    const vk::Rect2D                               rect({0, 0}, {kWidth, kHeight});
    const vk::PipelineViewportStateCreateInfo      viewportState({}, 1, &viewport, 1, &rect);
    const vk::PipelineRasterizationStateCreateInfo raster(
        {},
        false,
        false,
        vk::PolygonMode::eFill,
        vk::CullModeFlagBits::eNone,
        vk::FrontFace::eCounterClockwise,
        false,
        0,
        0,
        0,
        1);
    const vk::PipelineMultisampleStateCreateInfo samples;
    vk::PipelineColorBlendAttachmentState        write;
    write.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
                           vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
    const vk::PipelineColorBlendStateCreateInfo blend({}, false, vk::LogicOp::eCopy, 1, &write);
    auto                                        queue = device.getQueue(family, 0);
    const auto                                  pool  = device.createCommandPool({{}, family});
    for (int variant = 0; variant < 4; ++variant) {
        const auto vs = Read(files[variant / 2]);
        const auto fs = Read(files[2 + variant % 2]);
        const auto v  = device.createShaderModule({{}, vs.size() * 4, vs.data()});
        const auto f  = device.createShaderModule({{}, fs.size() * 4, fs.data()});
        const vk::PipelineShaderStageCreateInfo shaders[] = {
            {{},   vk::ShaderStageFlagBits::eVertex, *v, "main"},
            {{}, vk::ShaderStageFlagBits::eFragment, *f, "main"}
        };
        const auto pipeline = device.createGraphicsPipeline(
            nullptr,
            {{},
             2,
             shaders,
             &vertex,
             &assembly,
             nullptr,
             &viewportState,
             &raster,
             &samples,
             nullptr,
             &blend,
             nullptr,
             *layout,
             *pass});
        const auto commands =
            device.allocateCommandBuffers({*pool, vk::CommandBufferLevel::ePrimary, 1});
        const auto&          command = commands.front();
        const vk::ClearValue clear(vk::ClearColorValue(std::array<float, 4>{}));
        command.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
        command.beginRenderPass(
            {*pass, *framebuffer, rect, 1, &clear}, vk::SubpassContents::eInline);
        command.bindPipeline(vk::PipelineBindPoint::eGraphics, *pipeline);
        command.bindVertexBuffers(0, *buffer, vk::DeviceSize{0});
        command.draw(4, 2, 0, 0);
        command.endRenderPass();
        command.copyImageToBuffer(
            *image,
            vk::ImageLayout::eTransferSrcOptimal,
            *buffer,
            vk::BufferImageCopy(kOffset, 0, 0, {kColor, 0, 0, 1}, {0, 0, 0}, {kWidth, kHeight, 1}));
        command.pipelineBarrier(
            vk::PipelineStageFlagBits::eTransfer,
            vk::PipelineStageFlagBits::eHost,
            {},
            vk::MemoryBarrier(vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eHostRead),
            {},
            {});
        command.end();
        queue.submit(vk::SubmitInfo(0, nullptr, nullptr, 1, &*command));
        queue.waitIdle();

        /*
         * Only the middle eight rows receive fragments. The shader unpacks
         * little-endian BGRA and writes unclamped RGBA to the unorm target.
         */
        for (unsigned i = 0; i < kWidth * kHeight; ++i) {
            const auto     packed   = colors[(i % kWidth) / (kWidth / 2)];
            const unsigned shifts[] = {16, 8, 0, 24};
            for (unsigned j = 0; j < 4; ++j) {
                const unsigned expected =
                    i / kWidth < 4 || i / kWidth >= 12 ? 0 : (packed >> shifts[j]) & 255u;
                if (bytes[kOffset + 4 * i + j] != expected) {
                    std::cerr << "Raster mismatch in combination " << variant << " at pixel " << i
                              << " channel " << j << "\n";
                    host.unmapMemory();
                    return false;
                }
            }
        }
    }
    host.unmapMemory();
    std::cout
        << "Verified 2048 Picasso pixels across four vertex/fragment compiler combinations.\n";
    return true;
}

/**
 * @brief Selects a graphics or compute queue and runs every module for one expected buffer.
 * @param argc Argument count including program name.
 * @param argv Input, expected buffer followed by one or more modules.
 * @return Zero when every module passes.
 * @throws std::runtime_error On unavailable Vulkan resources or malformed inputs.
 */
int Run(int argc, char** argv) {
    const bool specialize = argc > 1 && std::string_view(argv[1]) == "--specialize";
    if (specialize) {
        --argc;
        ++argv;
    }
    if (argc < 4) {
        throw std::runtime_error("Expected input, a reference file and at least one shader");
    }
    const bool raster   = argc == 6 && std::string_view(argv[1]) == "--raster";
    const auto input    = raster ? Words{} : Read(argv[1]);
    const auto expected = raster ? Words{} : Read(argv[2]);
    if (!raster &&
        (expected.size() != input.size() || expected.size() < 10 || (expected.size() - 2) % 8)) {
        throw std::runtime_error("Invalid reference length");
    }
    /*
     * The optional loader override permits reproducible runs on a software Vulkan driver.
     */
    const auto* path = std::getenv("GLSL_VULKAN_LIBRARY");
#ifdef __APPLE__
    constexpr auto kLoader = "libvulkan.1.dylib";
#else
    constexpr auto kLoader = "libvulkan.so.1";
#endif
    auto* loader = dlopen(path ? path : kLoader, RTLD_NOW | RTLD_LOCAL);
    if (!loader) {
        throw std::runtime_error(dlerror());
    }
    const auto get =
        reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"));
    if (!get) {
        throw std::runtime_error(dlerror());
    }
    vk::raii::Context context(get);
    const auto        instance = context.createInstance({});
    for (const auto& gpu : instance.enumeratePhysicalDevices()) {
        const auto families = gpu.getQueueFamilyProperties();
        for (std::uint32_t i = 0; i < families.size(); ++i) {
            if (!(families[i].queueFlags &
                  (raster ? vk::QueueFlagBits::eGraphics : vk::QueueFlagBits::eCompute))) {
                continue;
            }
            const float                     priority = 1.0f;
            const vk::DeviceQueueCreateInfo queue({}, i, 1, &priority);
            const auto                      device = gpu.createDevice({{}, 1, &queue});
            if (raster) {
                return Raster(gpu, device, i, argv + 2) ? 0 : 1;
            }
            bool ok = true;
            for (int j = 3; j < argc; ++j) {
                if (!Dispatch(gpu, device, i, input, expected, argv[j], specialize)) {
                    ok = false;
                }
            }
            return ok ? 0 : 1;
        }
    }
    throw std::runtime_error("No Vulkan compute queue");
}

}

/**
 * @brief Reports Vulkan setup and execution failures to the test driver.
 * @param argc Argument count.
 * @param argv Input, expected data and input paths.
 * @return Nonzero on failure.
 */
int main(int argc, char** argv) {
    try {
        return XOS::Glsl::Test::Run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
