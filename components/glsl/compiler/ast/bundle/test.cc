/**
 * @file test.cc
 * @brief Verifies round trips, reference identity, file I/O and rejection of corrupt AST bundles.
 */

#include "bundle.h"
#include "../ir-arena.h"
#include "../ir-nodes.h"
#include "../../compiler.h"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>

namespace {

using namespace GLSL;
using Bytes = std::vector<std::byte>;

/**
 * @brief Serializes a real shader and compares the recovered program and its deterministic bytes.
 * @return True when the loaded AST remains usable after the compiler and input buffer are gone.
 */
bool TestShader() {
    constexpr auto source = R"(#version 450
struct Color { vec4 value; };
layout(location=0) out vec4 result;
uniform sampler2D image;
float saturate(float x);
void main() {
    precise vec4 sampleColor = texture(image, vec2(0.5));
    vec4 tint = sampleColor;
    Color pixel = Color(tint);
    for (int i = 0; i < 2; ++i) {
        if (pixel.value[i] < 0.0) { continue; }
        pixel.value[i] = saturate(pixel.value[i]);
    }
    switch (int(pixel.value.x)) {
        case 0: result = vec4(1.0, 2.0, 3.0, 4.0); break;
        default: result = pixel.value; break;
    }
}
float saturate(float x) { return clamp(x, 0.0, 1.0); }
)";

    Bytes bytes;
    {
        Compiler       compiler;
        CompileOptions options;
        options.stage_     = IrShaderStage::EShLangFragment;
        const auto program = compiler.Compile(source, options);
        if (!program || !AstBundle::Serialize(*program.GetRoot(), bytes)) {
            std::cerr << "Shader fixture failed to compile or serialize\n";
            return false;
        }
    }

    AstBundle   loaded;
    std::string error;
    auto        original = bytes;
    const auto* root     = loaded.Load(bytes.data(), bytes.size(), &error);
    Bytes{}.swap(bytes);
    if (root == nullptr) {
        std::cerr << error << '\n';
        return false;
    }

    const Program program(root);
    const auto    main     = program.FindFunction("main");
    const auto    overload = program.FindFunction("saturate");
    const auto*   result   = program.FindGlobal("result");
    if (!main || !overload || result == nullptr || result->type_.qualifier_.layout_location_ != 0 ||
        main.GetBody() == nullptr || main.GetNode()->location_.line_ != 6 ||
        program.GetRoot()->GetParent() != nullptr) {
        std::cerr << "Loaded shader metadata failed"
                  << " main=" << static_cast<bool>(main)
                  << " overload=" << static_cast<bool>(overload)
                  << " result=" << (result != nullptr)
                  << " line=" << (main ? main.GetNode()->location_.line_ : -1) << '\n';
        return false;
    }

    const auto* tint_declaration = main.GetBody()->GetChild()->GetSibling();
    const auto* tint             = tint_declaration->GetLastChild()->As<IrAggregate>();
    if (tint == nullptr || tint->syntax_ != IrSyntaxKind::DECLARATOR ||
        !tint->initializer_no_contraction_) {
        std::cerr << "Initializer operation qualifier was not preserved\n";
        return false;
    }

    if (!AstBundle::Serialize(*root, bytes, &error) || !error.empty() || bytes != original) {
        std::cerr << "Bundle identity failed for serialized size " << original.size() << " -> "
                  << bytes.size() << ' ' << error << '\n';
        return false;
    }
    return true;
}

/**
 * @brief Writes all unusual payload families and checks the aliases that must survive decoding.
 * @param bytes Destination for a successful canonical archive.
 * @return True when the reconstructed object graph preserves values and edges.
 */
bool TestGraph(Bytes& bytes) {
    IrArena arena;
    auto*   resource = arena.Resource();
    auto*   root     = arena.Make<IrAggregate>(IrOperatorKind::EOpSequence);
    root->syntax_    = IrSyntaxKind::TRANSLATION_UNIT;
    root->pragma_table_.emplace();
    root->pragma_table_->emplace("debug", "on");

    auto*               text     = arena.Make<std::string>("a\0b", 3);
    const std::uint64_t nan_bits = 0x7FF800000000002Au;
    double              nan;
    std::memcpy(&nan, &nan_bits, sizeof(nan));
    const std::array values{
        IrConstant(std::numeric_limits<int>::min()),
        IrConstant(static_cast<signed char>(-120)),
        IrConstant(static_cast<unsigned char>(250)),
        IrConstant(static_cast<short>(-29000)),
        IrConstant(static_cast<unsigned short>(60000)),
        IrConstant(4200000000u),
        IrConstant(std::numeric_limits<long long>::min()),
        IrConstant(std::numeric_limits<unsigned long long>::max()),
        IrConstant(true),
        IrConstant(nan),
        IrConstant(static_cast<const std::string*>(text)),
    };
    auto* value                  = arena.MakeConstant(IrType{}, values.data(), values.size());
    value->literal_              = true;
    auto* symbol                 = arena.Make<IrSymbol>();
    symbol->name_                = "light";
    symbol->id_                  = std::numeric_limits<long long>::max();
    symbol->location_            = {arena.Make<std::string>("included.glsl"), -2, 74, 9};
    symbol->span_                = {0x12345, 7};
    symbol->const_array_         = value->const_array_;
    symbol->const_subtree_       = value;
    symbol->type_.basic_type_    = IrBasicType::EbtReference;
    symbol->type_.type_name_     = &symbol->name_;
    symbol->type_.referent_type_ = &root->type_;
    symbol->type_.qualifier_.semantic_name_           = "TEST_SEMANTIC";
    symbol->type_.qualifier_.layout_location_         = 321;
    symbol->type_.qualifier_.layout_buffer_reference_ = true;
    symbol->type_.qualifier_.spirv_decorate_          = arena.Make<IrSpirvDecorate>(resource);
    symbol->type_.qualifier_.spirv_decorate_->decorate_strings_.try_emplace(5635).first->second = {
        value};
    auto* shape = arena.Make<IrArraySizes>(resource);
    shape->sizes_.push_back({4, value});
    symbol->type_.array_sizes_ = shape;
    root->type_.array_sizes_   = shape;

    root->type_.structure_ = arena.Make<std::pmr::vector<IrTypeLocation>>(resource);
    root->type_.structure_->push_back({&symbol->type_, symbol->location_});
    auto* spirv_type         = arena.Make<IrSpirvType>(resource);
    spirv_type->spirv_inst_  = {"Test.Instructions", 31};
    spirv_type->type_params_ = {&symbol->type_, value};
    root->type_.type_parameters_ =
        arena.Make<IrTypeParameters>(IrTypeParameters{IrBasicType::EbtFloat, shape, spirv_type});
    root->type_.spirv_type_ = spirv_type;

    auto* module = arena.Make<IrSpirvModule>(resource);
    module->requirements_.extensions_.insert("TEST_extension");
    module->requirements_.capabilities_.insert(999);
    module->execution_modes_.mode_ids_.try_emplace(7).first->second = {symbol};
    module->execution_modes_.modes_.try_emplace(8).first->second    = {value};
    module->vulkan_memory_model_                                    = true;
    root->spirv_module_                                             = module;

    auto* occurrence             = arena.Make<IrChildOccurrence>(value);
    occurrence->location_        = {symbol->location_.name_, 0, 17, 2};
    occurrence->span_            = {44, 2};
    auto* empty_slot             = arena.Make<IrChildOccurrence>();
    auto* detached               = arena.Make<IrAggregate>(IrOperatorKind::EOpFunction);
    detached->name_              = "external";
    detached->resolved_function_ = root;
    root->resolved_function_     = detached;
    if (!root->AppendChild(*symbol) || !root->AppendChild(*occurrence) ||
        !root->AppendChild(*empty_slot) || !root->AppendChild(*value) ||
        !AstBundle::Serialize(*root, bytes)) {
        return false;
    }

    std::string error;
    AstBundle   loaded;
    const auto* tree = loaded.Load(bytes.data(), bytes.size(), &error);
    if (tree == nullptr) {
        std::cerr << error << '\n';
        return false;
    }

    const auto& group    = *tree->As<IrAggregate>();
    const auto& copy     = *group.GetChild()->As<IrSymbol>();
    const auto& edge     = *copy.GetSibling();
    const auto* constant = group.GetLastChild()->As<IrConstantUnion>();
    const auto* ref      = group.resolved_function_;
    const auto& type     = group.type_;
    if (constant == nullptr || edge.GetTarget() != constant || !group.MayHaveSharedChildren() ||
        edge.GetSibling()->GetTarget() != nullptr || constant->GetParent() != &group ||
        edge.span_.offset_ != 44 || edge.location_.line_ != 17 || !constant->literal_ ||
        copy.const_subtree_ != constant || &copy.const_array_[0] != &constant->const_array_[0] ||
        copy.id_ != symbol->id_ || copy.location_.name_ != edge.location_.name_ ||
        *copy.location_.name_ != "included.glsl" || copy.location_.string_ != -2 ||
        copy.location_.line_ != 74 || copy.span_.offset_ != 0x12345 ||
        type.structure_->front().type_ != &copy.type_ || copy.type_.referent_type_ != &type ||
        *copy.type_.type_name_ != "light" || copy.type_.array_sizes_ != type.array_sizes_ ||
        type.array_sizes_->sizes_.front().node_ != constant ||
        type.spirv_type_ != type.type_parameters_->spirv_type_ ||
        std::get<const IrType*>(type.spirv_type_->type_params_[0]) != &copy.type_ ||
        std::get<const IrConstantUnion*>(type.spirv_type_->type_params_[1]) != constant ||
        copy.type_.qualifier_.spirv_decorate_->decorate_strings_.at(5635).front() != constant ||
        std::string_view(copy.type_.qualifier_.semantic_name_) != "TEST_SEMANTIC" ||
        copy.type_.qualifier_.layout_location_ != 321 ||
        group.spirv_module_->execution_modes_.mode_ids_.at(7).front() != &copy ||
        group.spirv_module_->execution_modes_.modes_.at(8).front() != constant ||
        group.spirv_module_->requirements_.extensions_.count("TEST_extension") != 1 ||
        !group.spirv_module_->vulkan_memory_model_ || group.pragma_table_->at("debug") != "on" ||
        ref == nullptr || ref->resolved_function_ != &group) {
        return false;
    }

    for (std::size_t i = 0; i < values.size() - 2; ++i) {
        if (constant->const_array_[i].GetValue() != values[i].GetValue()) {
            return false;
        }
    }
    std::uint64_t recovered;
    const auto    floating = std::get<double>(constant->const_array_[9].GetValue());
    std::memcpy(&recovered, &floating, sizeof(recovered));
    Bytes       again;
    const auto* string = std::get<const std::string*>(constant->const_array_[10].GetValue());
    return recovered == nan_bits && *string == *text && AstBundle::Serialize(group, again) &&
           again == bytes;
}

/**
 * @brief Appends an independent IEEE CRC-32 to a handcrafted test bundle.
 * @param bytes Input bytes without a checksum.
 */
void AppendChecksum(Bytes& bytes) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const auto byte : bytes) {
        crc ^= std::to_integer<unsigned>(byte);
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1) != 0 ? 0xEDB88320u : 0u);
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        bytes.push_back(static_cast<std::byte>(((~crc) >> (i * 8)) & 0xFFu));
    }
}

/**
 * @brief Verifies version, checksum, truncation, topology and transaction boundaries.
 * @param bytes A successfully encoded graph.
 * @return True when each bad archive is rejected without invalidating the previous result.
 */
bool TestRejection(const Bytes& bytes) {
    AstBundle   loader;
    const auto* root = loader.Load(bytes.data(), bytes.size());
    if (root == nullptr) {
        return false;
    }

    std::string error;
    auto legacy = Bytes(bytes.begin(), bytes.end() - 4);
    legacy[7]   = std::byte{1};
    AppendChecksum(legacy);
    AstBundle v1;
    if (v1.Load(legacy.data(), legacy.size(), &error) == nullptr) {
        return false;
    }

    for (std::size_t size = 0; size < bytes.size(); ++size) {
        if (loader.Load(bytes.data(), size, &error) != nullptr || error.empty()) {
            return false;
        }
    }
    auto changed = bytes;
    changed[7]   = std::byte{99};
    if (loader.Load(changed.data(), changed.size(), &error) ||
        error.find("version") == std::string::npos) {
        return false;
    }
    changed = bytes;
    changed[8] ^= std::byte{1};
    if (loader.Load(changed.data(), changed.size(), &error) ||
        error.find("checksum") == std::string::npos) {
        return false;
    }

    // A checksum-valid archive with one loop whose body refers to itself.
    Bytes loop(bytes.begin(), bytes.begin() + 8);
    for (const unsigned byte : {0, 1, 8, 0, 0, 0, 1, 14, 1}) {
        loop.push_back(static_cast<std::byte>(byte));
    }
    AppendChecksum(loop);
    if (loader.Load(loop.data(), loop.size(), &error) || error.find("cycle") == std::string::npos) {
        return false;
    }

    IrChildOccurrence occurrence;
    return !AstBundle::Serialize(occurrence, changed, &error) &&
           error.find("root") != std::string::npos && changed[8] == (bytes[8] ^ std::byte{1}) &&
           loader.GetRoot() == root;
}

/**
 * @brief Writes a deep AST and reads its edges iteratively.
 * @return True when the reader restores every level without recursion.
 */
bool TestDeepTree() {
    IrArena arena;
    auto*   root = arena.Make<IrAggregate>(IrOperatorKind::EOpSequence);
    for (std::size_t i = 0; i < 20000; ++i) {
        auto* node = arena.Make<IrAggregate>(IrOperatorKind::EOpSequence);
        if (!node->AppendChild(*root)) {
            return false;
        }
        root = node;
    }
    Bytes     bytes;
    AstBundle loader;
    if (!AstBundle::Serialize(*root, bytes)) {
        return false;
    }
    auto*       node  = loader.Load(bytes.data(), bytes.size());
    std::size_t count = 0;
    for (; node != nullptr; node = node->GetChild()) {
        ++count;
    }
    if (count != 20001 || bytes.size() >= count * 24) {
        std::cerr << "Deep tree nodes=" << count << " bytes=" << bytes.size() << '\n';
        return false;
    }
    std::cout << "Deep tree: " << count << " nodes in " << bytes.size() << " bytes\n";
    return true;
}

/**
 * @brief Exercises file creation, replacement and loading with the same wire bytes as memory I/O.
 * @param directory Private test output directory.
 * @return True when file I/O preserves the graph and reports a missing path.
 */
bool TestFiles(const std::filesystem::path& directory) {
    AstBundle   loaded;
    IrAggregate root(IrOperatorKind::EOpSequence);
    root.name_       = "file";
    const auto  path = directory / "shader.bundle";
    std::string error;
    if (!AstBundle::WriteFile(root, path, &error) || loaded.LoadFile(path, &error) == nullptr) {
        std::cerr << error << '\n';
        return false;
    }

    root.name_ = "replacement";
    if (!AstBundle::WriteFile(root, path, &error) || !AstBundle::WriteFile(root, path, &error)) {
        return false;
    }
    const auto* tree = loaded.LoadFile(path, &error);
    if (tree == nullptr || tree->As<IrAggregate>()->name_ != root.name_) {
        return false;
    }

    Bytes expected;
    return AstBundle::Serialize(root, expected) &&
           std::filesystem::file_size(path) == expected.size() &&
           loaded.LoadFile(directory / "missing", &error) == nullptr && !error.empty() &&
           loaded.GetRoot() == tree;
}

}

/**
 * @brief Runs AST bundle regression tests and returns a test-compatible process status.
 * @return Zero when all checks succeed.
 */
int main() {
    Bytes bytes;
    if (!TestShader()) {
        std::cerr << "AST bundle shader round trip failed\n";
        return 1;
    }
    if (!TestGraph(bytes)) {
        std::cerr << "AST bundle graph round trip failed\n";
        return 1;
    }
    if (!TestRejection(bytes)) {
        std::cerr << "AST bundle malformed-input checks failed\n";
        return 1;
    }
    if (!TestDeepTree()) {
        std::cerr << "AST bundle deep-tree round trip failed\n";
        return 1;
    }

    const auto ticket = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto directory =
        std::filesystem::temp_directory_path() / ("glsl-ast-bundle-test-" + std::to_string(ticket));
    if (!std::filesystem::create_directory(directory)) {
        return 1;
    }
    const bool passed = TestFiles(directory);
    std::filesystem::remove_all(directory);
    if (!passed) {
        std::cerr << "AST bundle file checks failed\n";
        return 1;
    }
    std::cout << "AST bundle round trips and malformed-input checks passed\n";
    return 0;
}
