/**
 * @file sp-state.cc
 * @brief Coordinates token input, source spans and lexical scopes for the grammar.
 */

#include "sp-state.h"
#include <algorithm>
#include <cassert>
#include <charconv>
#include <functional>
#include <limits>

namespace GLSL {

namespace {

/**
 * @brief Internal nonlocal exit used only for failed parses.
 */
enum class ParserStop {
    SYNTAX
};

/**
 * @brief Bounds a logical coordinate to the public IR's signed representation.
 * @param value Computed logical line or byte column.
 * @return Value representable by the public coordinate field.
 */
int Coordinate(std::int64_t value) noexcept {
    return static_cast<int>(std::clamp<std::int64_t>(
        value, std::numeric_limits<int>::min(), std::numeric_limits<int>::max()));
}

/**
 * @brief Computes a scope bucket at no allocation cost.
 * @param name Borrowed identifier.
 * @param count Power-of-two bucket count.
 * @return Index of the candidate bucket.
 */
std::size_t Bucket(std::string_view name, std::size_t count) noexcept {
    return std::hash<std::string_view>{}(name) & (count - 1);
}

}

/**
 * @brief Rewinds the arena and dispatches the translation unit production.
 * @param source_lexing Stream reader, or null to use input_tokens.
 * @param source Preprocessed shader bytes.
 * @param input_tokens Optional array of preexisting tokens.
 * @param count Number of preexisting tokens.
 * @param stage Actual shader stage.
 * @return Complete syntax root or null on failure.
 */
IrAggregate* ParserState::Run(
    LexicalAnalyzer* source_lexing,
    std::string_view source,
    const LexToken*  input_tokens,
    std::size_t      count,
    IrShaderStage    stage) {
    arena_.Reset();
    error_        = {};
    source_       = source;
    directives_   = nullptr;
    spirv_module_ = nullptr;
    lexer_        = source_lexing;
    tokens_       = input_tokens;
    remaining_    = count;
    current_ = next_ = previous_              = {};
    line_delta_                               = 0;
    source_index_                             = 0;
    source_name_                              = nullptr;
    line_sets_next_                           = false;
    essl_                                     = false;
    used_angle_shift_fallback_                = false;
    used_negative_float_to_unsigned_fallback_ = false;
    language_version_                         = 110;
    legacy_desktop_                           = true;
    extensions_                               = 0;
    stage_                                    = stage;
    workgroup_size_.fill(1);
    workgroup_values_        = nullptr;
    workgroup_declared_      = false;
    workgroup_specialized_   = false;
    specialization_declared_ = false;
    stage_array_sizes_.fill(0);
    mesh_primitive_width_ = 0;
    stage_arrays_.fill(nullptr);
    builtin_arrays_.fill(nullptr);
    ray_input_arrays_.fill(nullptr);
    legacy_uniform_arrays_.fill(nullptr);
    builtin_interfaces_.fill(nullptr);
    atomic_offsets_ = nullptr;
    block_matrix_.fill(IrLayoutMatrix::ElmColumnMajor);
    block_packing_ = {
        IrLayoutPacking::ElpShared, IrLayoutPacking::ElpShared, IrLayoutPacking::ElpStd430};
    if (target_ != GLSL_TARGET_SOURCE) {
        block_packing_[0] = IrLayoutPacking::ElpStd140;
        block_packing_[1] = IrLayoutPacking::ElpStd430;
    }
    function_scope_ = false;
    has_precise_    = false;
    return_type_    = nullptr;
    next_symbol_    = 1;
    builtin_structs_.fill(nullptr);
    light_array_ = nullptr;
    depth_ = loops_ = switches_ = 0;
    raw_end_                    = 0;
    bindings_.fill(nullptr);
    scalar_precisions_.fill(IrPrecisionQualifier::EpqNone);
    binding_top_           = nullptr;
    precise_builtins_      = nullptr;
    scalar_precision_top_  = nullptr;
    sampler_precision_top_ = nullptr;
    scope_level_           = 0;

    if (lexer_ != nullptr) {
        const auto options = lexer_->GetOptions();
        essl_              = options.profile_ == LexProfile::ESSL;
        language_version_  = options.version_ != 0 ? options.version_ : essl_ ? 100 : 110;
        line_sets_next_    = essl_ || language_version_ >= 330;
        legacy_desktop_    = !essl_ && language_version_ <= 140;
        lexer_->Reset(source);
    }

    try {
        current_ = Read();
        next_    = current_.Kind() == LexTokenKind::END_OF_INPUT ? current_ : Read();
        return ParseTranslationUnit();
    } catch (ParserStop) {
        language_version_ = 0;
        essl_             = false;
        return nullptr;
    }
}

/**
 * @brief Reads source spelling without allocating.
 * @param token Token to read.
 */
std::string_view ParserState::Text(const ParserToken& token) const noexcept {
    return source_.substr(token.lex_.offset_, token.lex_.length_);
}

/**
 * @brief Advances one token without returning its source record.
 */
void ParserState::Advance() {
    if (LexIsError(Kind())) {
        Fail("Invalid token from lexical analysis");
    }

    previous_ = current_;
    current_  = next_;

    if (next_.Kind() != LexTokenKind::END_OF_INPUT) {
        next_ = Read();
    }
}

/**
 * @brief Advances one token and returns its source record.
 */
ParserToken ParserState::Take() {
    Advance();
    return previous_;
}

/**
 * @brief Consumes a token if present.
 * @param kind Optional token kind.
 */
bool ParserState::Match(LexTokenKind kind) {
    if (Kind() != kind) {
        return false;
    }

    Advance();
    return true;
}

/**
 * @brief Consumes a required token or fails.
 * @param kind Expected token.
 */
ParserToken ParserState::Require(LexTokenKind kind) {
    if (Kind() != kind) {
        Fail("Expected token", kind);
    }

    return Take();
}

/**
 * @brief Reports a structured failure at the active lookahead token.
 * @param message Static expectation or error description.
 * @param expected Required exact token, if applicable.
 */
[[noreturn]] void ParserState::Fail(std::string_view message, LexTokenKind expected) {
    if (LexIsError(Kind())) {
        message = "Invalid token from lexical analysis";
    }

    error_ = {current_.lex_, expected, message};
    throw ParserStop::SYNTAX;
}

/**
 * @brief Checks and enters a structural nesting level.
 */
ParserDepth ParserState::Enter() {
    if (depth_ == 384) {
        Fail("Syntax nesting limit exceeded");
    }

    return ParserDepth(depth_);
}

/**
 * @brief Reads the next significant token and retains directive metadata.
 */
ParserToken ParserState::Read() {
    for (;;) {
        LexToken token;
        if (lexer_ != nullptr) {
            token = lexer_->Next();
        } else {
            if (tokens_ == nullptr || remaining_ == 0) {
                Fail("Token stream is missing END_OF_INPUT");
            }

            token = *tokens_++;
            --remaining_;

            // The streaming lexer generates bounded and ordered ranges. Validate caller arrays.
            const auto kind = token.kind_;
            if (token.offset_ < raw_end_ || token.offset_ > source_.size() ||
                token.length_ > source_.size() - token.offset_ ||
                (token.length_ == 0 && kind != LexTokenKind::END_OF_INPUT && !LexIsError(kind)) ||
                (kind == LexTokenKind::END_OF_INPUT && (token.length_ != 0 || remaining_ != 0))) {
                error_ = {
                    token, LexTokenKind::END_OF_INPUT, "Invalid token stream byte range or EOF"};
                throw ParserStop::SYNTAX;
            }
            raw_end_ = static_cast<std::size_t>(token.offset_) + token.length_;
        }

        const ParserToken located{
            extensions_,
            source_name_,
            token,
            source_index_,
            Coordinate(token.line_ + line_delta_),
            Coordinate(static_cast<std::int64_t>(token.line_offset_) + 1)};
        switch (token.kind_) {
        case LexTokenKind::WHITESPACE:
        case LexTokenKind::LINE_COMMENT:
        case LexTokenKind::BLOCK_COMMENT:
        case LexTokenKind::LINE_CONTINUATION:      continue;
        case LexTokenKind::PREPROCESSOR_DIRECTIVE: ReadDirective(located); continue;
        default:                                   return located;
        }
    }
}

/**
 * @brief Retains preprocessing controls and applies their effects on the following tokens.
 * @param token Directive token.
 */
void ParserState::ReadDirective(const ParserToken& token) {
    if (directives_ == nullptr) {
        directives_ = Aggregate(token, IrSyntaxKind::NONE);
    }

    Attach(*directives_, Aggregate(token, IrSyntaxKind::DIRECTIVE));
    auto text = Text(token);
    text.remove_prefix(1);

    const auto trim = [](std::string_view& value) {
        const auto count = value.find_first_not_of(" \t");
        value.remove_prefix(count == std::string_view::npos ? value.size() : count);
    };

    trim(text);
    const auto end     = text.find_first_of(" \t");
    const auto command = text.substr(0, end);
    if (end == std::string_view::npos) {
        return;
    }

    text.remove_prefix(end);
    trim(text);
    if (command == "pragma" && target_ != GLSL_TARGET_SOURCE) {
        const auto pragma = text.substr(0, text.find_first_of(" \t\r\n"));
        if (pragma == "use_vulkan_memory_model") {
            SpirvModule().vulkan_memory_model_ = true;
        } else if (pragma == "use_replicated_composites") {
            SpirvModule().replicated_composites_ = true;
        } else if (pragma == "STDGL") {
            text.remove_prefix(pragma.size());
            for (const std::string_view part : {"invariant", "(", "all", ")"}) {
                trim(text);
                if (text.substr(0, part.size()) != part) {
                    return;
                }
                text.remove_prefix(part.size());
            }
            SpirvModule().invariant_outputs_ = true;
        }
        return;
    }
    if (command == "extension") {
        const auto colon = text.find(':');
        if (colon == std::string_view::npos) {
            return;
        }
        const auto name = text.substr(0, text.find_first_of(" \t:"));
        text.remove_prefix(colon + 1);
        trim(text);
        const auto       behavior = text.substr(0, text.find_first_of(" \t\r\n"));
        ParserExtensions feature  = 0;
        if (name == "GL_EXT_shader_implicit_conversions") {
            feature = ESSL_IMPLICIT_CONVERSIONS;
        } else if (name == "GL_ARB_gpu_shader_fp64") {
            feature = ARB_GPU_SHADER_FP64;
        } else if (name == "GL_ARB_gpu_shader5") {
            feature = ARB_GPU_SHADER5;
        } else if (name == "GL_NV_gpu_shader5") {
            feature = NV_GPU_SHADER5;
        } else if (name == "GL_AMD_gpu_shader_half_float") {
            feature = AMD_GPU_SHADER_HALF_FLOAT;
        } else if (name == "GL_AMD_gpu_shader_int16") {
            feature = AMD_GPU_SHADER_INT16;
        } else if (name == "GL_EXT_spec_constant_composites") {
            feature = EXT_SPEC_CONSTANT_COMPOSITES;
        } else if (name == "GL_EXT_integer_dot_product") {
            feature = EXT_INTEGER_DOT_PRODUCT;
        } else if (name == "GL_EXT_expect_assume") {
            feature = EXT_EXPECT_ASSUME;
        } else if (name == "GL_ARB_fragment_shader_interlock") {
            feature = ARB_FRAGMENT_SHADER_INTERLOCK;
        } else if (name == "GL_ARB_shader_group_vote") {
            feature = ARB_SHADER_GROUP_VOTE;
        } else if (name == "GL_ARB_sparse_texture2") {
            feature = ARB_SPARSE_TEXTURE2;
        } else if (name == "GL_ARB_sparse_texture_clamp") {
            feature = ARB_SPARSE_TEXTURE_CLAMP;
        } else if (name == "GL_AMD_texture_gather_bias_lod") {
            feature = AMD_TEXTURE_GATHER_BIAS_LOD;
        } else if (name == "GL_AMD_gpu_shader_half_float_fetch") {
            feature = AMD_GPU_SHADER_HALF_FLOAT_FETCH;
        } else if (name == "GL_AMD_shader_image_load_store_lod") {
            feature = AMD_SHADER_IMAGE_LOAD_STORE_LOD;
        } else if (name == "GL_NV_shader_atomic_fp16_vector") {
            feature = NV_SHADER_ATOMIC_FP16_VECTOR;
        } else if (name == "GL_QCOM_image_processing") {
            feature = QCOM_IMAGE_PROCESSING;
        } else if (name == "GL_QCOM_image_processing2") {
            feature = QCOM_IMAGE_PROCESSING2;
        } else if (name == "GL_ARM_tensors") {
            feature = ARM_TENSORS;
        } else if (name == "GL_EXT_buffer_reference2") {
            feature = EXT_BUFFER_REFERENCE2;
        } else if (name == "GL_EXT_buffer_reference_uvec2") {
            feature = EXT_BUFFER_REFERENCE_UVEC2;
        } else if (name == "GL_EXT_demote_to_helper_invocation") {
            feature = EXT_DEMOTE_TO_HELPER_INVOCATION;
        } else if (name == "GL_EXT_debug_printf") {
            feature = EXT_DEBUG_PRINTF;
        } else if (name == "GL_ARB_separate_shader_objects") {
            feature = ARB_SEPARATE_SHADER_OBJECTS;
        } else if (name == "GL_EXT_shader_non_constant_global_initializers") {
            feature = EXT_NON_CONSTANT_INITIALIZERS;
        } else if (
            name == "GL_EXT_shader_io_blocks" || name == "GL_OES_shader_io_blocks" ||
            name == "GL_EXT_geometry_shader" || name == "GL_OES_geometry_shader" ||
            name == "GL_EXT_tessellation_shader" || name == "GL_OES_tessellation_shader") {
            feature = EXT_IO_BLOCKS;
        } else if (
            name == "GL_NV_compute_shader_derivatives" ||
            name == "GL_KHR_compute_shader_derivatives") {
            feature = COMPUTE_DERIVATIVES;
        } else if (name == "GL_ARB_derivative_control") {
            feature = ARB_DERIVATIVE_CONTROL;
        } else if (name == "GL_ARB_enhanced_layouts") {
            feature = ARB_ENHANCED_LAYOUTS;
        } else if (name == "GL_ARB_bindless_texture") {
            feature = ARB_BINDLESS_TEXTURE;
        } else if (name == "GL_ARB_shading_language_420pack") {
            feature = ARB_SHADING_LANGUAGE_420PACK;
        } else if (name == "GL_EXT_null_initializer") {
            feature = EXT_NULL_INITIALIZER;
        } else if (name == "GL_EXT_shader_tile_image") {
            feature = EXT_SHADER_TILE_IMAGE;
        } else if (name == "GL_EXT_texture_array") {
            feature = EXT_TEXTURE_ARRAY;
        } else if (name == "GL_NV_displacement_micromap") {
            feature = NV_DISPLACEMENT_MICROMAP;
        } else if (name == "GL_NV_linear_swept_spheres") {
            feature = NV_LINEAR_SWEPT_SPHERES;
        } else if (name == "GL_NV_cluster_acceleration_structure") {
            feature = NV_CLUSTER_ACCELERATION_STRUCTURE;
        } else if (name == "GL_NV_shader_invocation_reorder") {
            feature = NV_SHADER_INVOCATION_REORDER;
        } else if (name == "GL_ARB_shader_ballot") {
            feature = ARB_SHADER_BALLOT;
        } else if (name == "GL_AMD_shader_ballot") {
            feature = AMD_SHADER_BALLOT;
        } else if (name == "GL_QCOM_cooperative_matrix_conversion") {
            feature = QCOM_COOPERATIVE_MATRIX_CONVERSION;
        } else if (name == "GL_NV_shader_texture_footprint") {
            feature = NV_SHADER_TEXTURE_FOOTPRINT;
        } else if (name == "GL_AMD_shader_fragment_mask") {
            feature = AMD_SHADER_FRAGMENT_MASK;
        } else if (name == "GL_EXT_mesh_shader") {
            feature = EXT_MESH_SHADER;
        } else {
            constexpr std::string_view prefix   = "GL_EXT_shader_explicit_arithmetic_types";
            constexpr std::string_view subgroup = "GL_EXT_shader_subgroup_extended_types";
            std::string_view           suffix;
            const bool                 direct = name.substr(0, prefix.size()) == prefix;
            if (direct) {
                suffix = name.substr(prefix.size());
            } else if (name.substr(0, subgroup.size()) == subgroup) {
                suffix = name.substr(subgroup.size());
            }

            if (direct && suffix.empty()) {
                feature = EXPLICIT_TYPE_FIRST;
            } else if (!suffix.empty()) {
                constexpr std::string_view types[] = {
                    "_int8", "_int16", "_int32", "_int64", "_float16", "_float32", "_float64"};
                for (unsigned index = 0; index < std::size(types); ++index) {
                    if (suffix == types[index]) {
                        feature = EXPLICIT_TYPE_FIRST << (index + 1);
                        break;
                    }
                }
            }
        }

        if (behavior == "require" || behavior == "enable" || behavior == "warn") {
            extensions_ |= feature;
        } else if (behavior == "disable" && feature != ARB_GPU_SHADER5) {
            // The reference records ARB_gpu_shader5 as a requested extension for promotion.
            extensions_ &= ~feature;
        }
        return;
    }

    int line = 0;
    const auto [end_number, conversion] =
        std::from_chars(text.data(), text.data() + text.size(), line);
    if (conversion != std::errc{}) {
        return;
    }

    text.remove_prefix(static_cast<std::size_t>(end_number - text.data()));
    trim(text);
    if (command == "version") {
        language_version_ = line;
        essl_             = line == 100 || text == "es";
        line_sets_next_   = essl_ || line >= 330;
        legacy_desktop_   = !essl_ && (line <= 140 || text == "compatibility");
    } else if (command == "line") {
        line_delta_ =
            static_cast<std::int64_t>(line) - token.lex_.line_ - static_cast<int>(line_sets_next_);
        if (!text.empty() && text.front() == '"') {
            text.remove_prefix(1);
            source_name_ = arena_.Make<std::string>(text.substr(0, text.find('"')));
        } else if (!text.empty()) {
            int index = 0;
            if (std::from_chars(text.data(), text.data() + text.size(), index).ec == std::errc{}) {
                source_index_ = index;
                source_name_  = nullptr;
            }
        }
    }
}

/**
 * @brief Initializes a node from a token.
 * @param node Target node.
 * @param start Location.
 */
void ParserState::Locate(IrNode& node, const ParserToken& start) const noexcept {
    node.location_ = start.Location();
    node.span_     = {start.lex_.offset_, start.lex_.length_};
}

/**
 * @brief Extends an anchored node through the last consumed token.
 * @param node Target node.
 */
void ParserState::Finish(IrNode& node) const noexcept {
    const auto end = previous_.lex_.offset_ + previous_.lex_.length_;
    if (end >= node.span_.offset_) {
        node.span_.length_ = end - node.span_.offset_;
    }
}

/**
 * @brief Creates one aggregate using the same syntax and semantic storage as other IR nodes.
 * @param start Location anchoring the span.
 * @param syntax Source production.
 * @param op Initial semantic operator.
 * @return Stable arena-owned aggregate.
 */
IrAggregate*
ParserState::Aggregate(const ParserToken& start, IrSyntaxKind syntax, IrOperatorKind op) {
    auto* result = arena_.Make<IrAggregate>(op);
    Locate(*result, start);
    result->syntax_ = syntax;
    return result;
}

/**
 * @brief Creates a source symbol and resolves any visible lexical value binding.
 * @param token Identifier or retained spelled keyword.
 * @param binding Optional visible declaration supplying symbol identity and type.
 * @return Stable arena-owned symbol.
 */
IrSymbol* ParserState::Symbol(const ParserToken& token, const ParserBinding* binding) {
    auto* result = arena_.Make<IrSymbol>();
    Locate(*result, token);
    const auto text = Text(token);
    result->name_   = text;
    result->stage_  = stage_;
    if (binding != nullptr && !binding->type_name_) {
        const auto* declaration = binding->declaration_->As<IrSymbol>();
        result->type_           = binding->declaration_->type_;
        result->id_             = declaration == nullptr ? 0 : declaration->id_;
        result->type_.qualifier_.no_contraction_ |= binding->precise_;
        if (declaration != nullptr && result->type_.qualifier_.spec_constant_) {
            result->const_array_   = declaration->const_array_;
            result->const_subtree_ = declaration->const_subtree_;
        }
    } else if (binding == nullptr && text.substr(0, 3) == "gl_") {
        ResolveBuiltinVariable(*result);
        result->type_.qualifier_.no_contraction_ |= PreciseBuiltin(text);
        if (!essl_ && target_ < GLSL_TARGET_VULKAN_1_0) {
            result->type_.qualifier_.precision_ = IrPrecisionQualifier::EpqNone;
        }
        const auto storage = result->type_.qualifier_.storage_;
        if (storage != IrStorageQualifier::EvqVaryingIn &&
            result->type_.qualifier_.built_in_ != IrBuiltInVariable::EbvNone) {
            result->type_.qualifier_.invariant_ |= InvariantBuiltin(text);
        }
    }

    return result;
}

/**
 * @brief Attaches a completed child by role.
 * @param parent Owner.
 * @param child Optional child.
 * @param role Incoming edge role.
 */
void ParserState::Attach(IrNode& parent, IrNode* child, IrChildRole role) {
    if (child != nullptr) {
        const bool attached = parent.AppendChild(*child, role);
        assert(attached);
        if (!attached) {
            Fail("AST cannot represent this syntax edge");
        }
    }
}

/**
 * @brief Returns whether the lookahead names a type.
 * @param token Candidate token.
 * @param binding Optional destination for the identifier's visible binding.
 */
bool ParserState::NamesType(const ParserToken& token, const ParserBinding** binding)
    const noexcept {
    using Kind = LexTokenKind;
    if (token.Kind() == Kind::IDENTIFIER) {
        const auto  name    = Text(token);
        const auto* visible = Find(name);
        if (binding != nullptr) {
            *binding = visible;
        }
        return visible != nullptr ? visible->type_name_ : IsBuiltinStruct(name);
    }

    return token.Kind() == Kind::KW_STRUCT || token.Kind() == Kind::KW_SPIRV_TYPE ||
           BuiltinType(token.Kind());
}

/**
 * @brief Returns whether the active tokens can start a declaration.
 */
bool ParserState::StartsDeclaration() const noexcept {
    using K = LexTokenKind;
    if (Kind() == K::KW_PRECISION || IsQualifier(Kind())) {
        return Kind() != K::KW_NONUNIFORM_EXT || NextKind() != K::LEFT_PAREN;
    }

    return Kind() == K::KW_SPIRV_TYPE ||
           (NextKind() != K::LEFT_PAREN && NextKind() != K::DOT && NamesType(current_));
}

/**
 * @brief Finds the most recent visible type or value of a spelling.
 * @param name Borrowed identifier.
 * @return Visible binding, or null for an unresolved name.
 */
ParserBinding* ParserState::Find(std::string_view name) const noexcept {
    auto* entry = bindings_[Bucket(name, bindings_.size())];
    while (entry != nullptr && entry->name_ != name) {
        entry = entry->bucket_previous_;
    }

    return entry;
}

/**
 * @brief Adds a declaration to the current lexical scope.
 * @param name Declaration spelling.
 * @param declaration Type or symbol to bind.
 * @param is_type True for a user-defined type.
 */
void ParserState::Bind(std::string_view name, IrTyped& declaration, bool is_type) {
    const auto bucket = Bucket(name, bindings_.size());
    /*
     * Complete array redeclarations reuse their original binding. A second
     * value at the same lexical depth is otherwise illegal. Functions share
     * one overload set and are checked by signature during linking.
     */
    const auto isFunction = [](const IrTyped& value) {
        const auto* group = value.As<IrAggregate>();
        return group && group->op_ == IrOperatorKind::EOpFunction;
    };
    const bool function = isFunction(declaration);
    if (name.starts_with("gl_") && function) {
        Fail("Reserved built-in identifier");
    }
    for (auto* previous = bindings_[bucket]; previous && previous->scope_level_ == scope_level_;
         previous       = previous->bucket_previous_) {
        if (previous->name_ != name) {
            continue;
        }
        if (!essl_ && language_version_ == 110 && function != isFunction(*previous->declaration_)) {
            continue;
        }
        if (name == "gl_FragCoord" && !scope_level_) {
            const auto& before = previous->declaration_->type_;
            const auto& after  = declaration.type_;
            if (before.qualifier_.origin_upper_left_ == after.qualifier_.origin_upper_left_ &&
                before.qualifier_.pixel_center_integer_ == after.qualifier_.pixel_center_integer_ &&
                before.qualifier_.storage_ == after.qualifier_.storage_ &&
                before.basic_type_ == after.basic_type_ &&
                before.vector_size_ == after.vector_size_) {
                break;
            }
        }
        if (function && isFunction(*previous->declaration_)) {
            break;
        }
        if (is_type && previous->type_name_ &&
            declaration.type_.basic_type_ == IrBasicType::EbtReference) {
            break;
        }
        Fail("Identifier already declared in this scope");
    }
    auto* entry       = arena_.Make<ParserBinding>(ParserBinding{
        name, &declaration, bindings_[bucket], binding_top_, bucket, is_type, false, scope_level_});
    bindings_[bucket] = binding_top_ = entry;
}

/**
 * @brief Removes all bindings above a saved scope marker.
 * @param marker Previous top.
 */
void ParserState::RestoreScope(ParserBinding* marker) noexcept {
    while (binding_top_ != marker) {
        bindings_[binding_top_->bucket_] = binding_top_->bucket_previous_;
        binding_top_                     = binding_top_->scope_previous_;
    }
    if (scalar_precision_top_ != nullptr) {
        RestorePrecisionScope();
    }
    --scope_level_;
}

/**
 * @brief Constructs one typed binary operation using left/right roles.
 * @param token Source operator.
 * @param operation Upstream operator identity.
 * @param left Left expression.
 * @param right Right expression.
 * @return Completed operation with both operands and the entire expression span.
 */
IrBinary* ParserState::Binary(
    const ParserToken& token,
    IrOperatorKind     operation,
    IrTyped&           left,
    IrTyped&           right) {
    auto* result = arena_.Make<IrBinary>(operation);
    Locate(*result, token);
    result->span_.offset_ = left.span_.offset_;
    Finish(*result);
    Attach(*result, &left, IrChildRole::LEFT);
    Attach(*result, &right, IrChildRole::RIGHT);
    return result;
}

/**
 * @brief Forms a typed unary node.
 * @param token Operator.
 * @param operation IR operator.
 * @param operand Expression.
 * @param prefix Whether the operator precedes the operand.
 */
IrUnary* ParserState::Unary(
    const ParserToken& token,
    IrOperatorKind     operation,
    IrTyped&           operand,
    bool               prefix) {
    auto* result = arena_.Make<IrUnary>(operation);
    Locate(*result, token);
    if (!prefix) {
        result->span_.offset_ = operand.span_.offset_;
    }

    Finish(*result);
    Attach(*result, &operand, IrChildRole::OPERAND);
    return result;
}

}
