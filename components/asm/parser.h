/**
 * @file parser.h
 * @brief Lowers structured numeric programs directly into register instructions.
 */

#ifndef XOS_ASM_PARSER_H
#define XOS_ASM_PARSER_H

#include "translation.h"
#include "opt/host.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <utility>

namespace XOS::ASM::Detail {

/**
 * @brief Single-use translator. Locals and expression temporaries share a stack of registers.
 */
class Parser {
public:

    /**
     * @brief Validates host bindings and lowers one complete function.
     * @param source Borrowed program text.
     * @param bindings Live external symbols.
     * @param parameters Input register types.
     * @param result Requested return type or VOID_VALUE for inference.
     * @param typed Whether the caller supports the packed entry convention.
     * @param records Optional identities for typed input values.
     * @param output Expected record result identity.
     * @param level Optimization policy for typed input forwarding.
     * @return Owned instructions or the first diagnostic.
     */
    Translation Run(
        std::string_view               source,
        std::span<const Binding>       bindings,
        std::span<const Type>          parameters,
        Type                           result,
        bool                           typed   = false,
        std::span<const Record* const> records = {},
        const Record*                  output  = nullptr,
        Optimization                   level   = Optimization::NONE) noexcept {
        forward_inputs_ = typed && level >= Optimization::BALANCED;
        source_         = source;
        bindings_       = bindings;
        expected_       = result;
        output_         = output;
        void_return_    = typed && result == Type::VOID_VALUE;
        if (result > Type::RECORD || (!typed && (parameters.size() > 4 || result > Type::F64)) ||
            (!records.empty() && records.size() != parameters.size()) ||
            (result == Type::RECORD) != (output != nullptr)) {
            Fail("Invalid signature");
            return std::move(out_);
        }
        /*
         * The extended entry uses r0 for argument words and r1 for workspace. Direct
         * entries keep the original register convention and never allocate a packet.
         */
        out_.packed_ = parameters.size() > 4 || output;
        for (const auto& symbol : bindings) {
            if ((typed && symbol.packed_) || symbol.record_ || symbol.count_ > 32) {
                out_.packed_ = true;
            }
        }
        if (out_.packed_ && !typed) {
            Fail("Use a typed Function for this signature");
            return std::move(out_);
        }
        if (out_.packed_) {
            parameters_ = parameters;
            inputs_     = records;
        }
        for (unsigned i = 0; i < 4; ++i) {
            if (out_.packed_ || i >= parameters.size()) {
                names_[i] = {};
            } else {
                types_[i]   = parameters[i];
                records_[i] = records.empty() ? nullptr : records[i];
            }
        }
        for (std::size_t i = 0; i < parameters.size(); ++i) {
            if (parameters[i] == Type::VOID_VALUE || parameters[i] > Type::RECORD ||
                (parameters[i] == Type::RECORD) != (!records.empty() && records[i] != nullptr)) {
                Fail("Invalid argument type");
                return std::move(out_);
            }
        }
        for (const auto& symbol : bindings) {
            if (!symbol.IsValid() || symbol.name_.empty() || Find(symbol.name_) != &symbol ||
                Local(symbol.name_) != 64 || ArgumentIndex(symbol.name_) != parameters_.size()) {
                Fail("Invalid or duplicate binding");
                return std::move(out_);
            }
        }
        const bool returns = Block(false);
        if (!returns && !void_return_) {
            Fail("A return value is required on every path");
        }
        if (!out_.size_ || out_.data_[out_.size_ - 1].opcode_ != Opcode::RETURN) {
            Emit(Opcode::RETURN);
        }
        return std::move(out_);
    }

private:

    /**
     * @brief Source, bindings, output and current byte offset, all scoped to one translation.
     */
    std::string_view         source_;
    std::span<const Binding> bindings_;
    Translation              out_;
    std::size_t              pos_ = 0;

    /**
     * @brief Local symbol slots, types, lexical scope size and temporary stack top.
     * Slots 56 through 59 hold call arguments. Slots 60 through 63 are reserved.
     */
    std::string_view names_[56] = {"arg0", "arg1", "arg2", "arg3"};
    Type             types_[56] = {Type::U64, Type::U64, Type::U64, Type::U64};
    Type             expected_  = Type::VOID_VALUE;
    unsigned         locals_    = 4;
    unsigned         top_       = 4;

    /**
     * @brief Type identities of locals and expressions. The parameter spans are used
     * only by packed entries, whose arguments live in the private input array.
     */
    const Record*                  records_[56]{};
    const Record*                  output_ = nullptr;
    std::span<const Type>          parameters_;
    std::span<const Record* const> inputs_;
    bool                           void_return_ = false;

    /**
     * @brief Word offset of the next free scratch slot during nested callback lowering.
     */
    std::size_t scratch_ = 0;

    /**
     * @brief Allows reusing a private typed argument array for exact forwarding.
     */
    bool forward_inputs_ = false;

    /**
     * @brief Nested syntax depth, next label and innermost loop destinations.
     */
    unsigned depth_ = 0;
    Word     next_  = 1;
    Word     start_ = 0;
    Word     exit_  = 0;

    /**
     * @brief Records the first failure without replacing its source location.
     * @param message Static error description.
     */
    void Fail(const char* message) noexcept {
        if (!out_.error_) {
            out_.error_  = message;
            out_.offset_ = pos_;
        }
    }

    /**
     * @brief Appends an instruction with amortized linear storage growth.
     * @param op Opcode.
     * @param d Destination.
     * @param a Left register.
     * @param b Right register.
     * @param value Literal or label.
     */
    void Emit(Opcode op, unsigned d = 0, unsigned a = 0, unsigned b = 0, Word value = 0) noexcept {
        if (out_.error_) {
            return;
        }
        if (out_.size_ == out_.capacity_) {
            if (out_.capacity_ >= (1u << 20)) {
                Fail("Program too large");
                return;
            }
            /*
             * No allocation occurs during native invocation.
             */
            const auto                     count = out_.capacity_ ? out_.capacity_ * 2 : 32;
            std::unique_ptr<Instruction[]> data(new (std::nothrow) Instruction[count]);
            if (!data) {
                Fail("Out of memory");
                return;
            }
            if (out_.size_) {
                std::copy_n(out_.data_.get(), out_.size_, data.get());
            }
            out_.data_     = std::move(data);
            out_.capacity_ = count;
        }
        out_.data_[out_.size_++] = {
            op,
            static_cast<std::uint8_t>(d),
            static_cast<std::uint8_t>(a),
            static_cast<std::uint8_t>(b),
            value};
    }

    /**
     * @brief Skips ASCII whitespace without allocating tokens.
     */
    void Skip() noexcept {
        while (pos_ < source_.size() && (source_[pos_] == ' ' || source_[pos_] == '\t' ||
                                         source_[pos_] == '\r' || source_[pos_] == '\n')) {
            ++pos_;
        }
    }

    /**
     * @brief Consumes a matching token after optional whitespace.
     * @param token Punctuation or operator.
     * @return True when consumed.
     */
    bool Take(std::string_view token) noexcept {
        Skip();
        if (!source_.substr(pos_).starts_with(token)) {
            return false;
        }
        pos_ += token.size();
        return true;
    }

    /**
     * @brief Requires punctuation at the current position.
     * @param token Required token.
     */
    void Need(std::string_view token) noexcept {
        if (!Take(token)) {
            Fail("Expected punctuation");
        }
    }

    /**
     * @brief Recognizes one identifier character.
     * @param c Current byte.
     * @return True for a letter or underscore.
     */
    static bool Letter(char c) noexcept {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    }

    /**
     * @brief Consumes a source identifier.
     * @return Borrowed spelling or an empty view.
     */
    std::string_view Name() noexcept {
        Skip();
        if (pos_ == source_.size() || !Letter(source_[pos_])) {
            return {};
        }
        const auto first = pos_++;
        while (pos_ < source_.size()) {
            const char c = source_[pos_];
            if (!Letter(c) && (c < '0' || c > '9')) {
                break;
            }
            ++pos_;
        }
        return source_.substr(first, pos_ - first);
    }

    /**
     * @brief Looks up a bound symbol at compile time.
     * @param name Source name.
     * @return Matching descriptor or null.
     */
    const Binding* Find(std::string_view name) const noexcept {
        for (const auto& symbol : bindings_) {
            if (symbol.name_ == name) {
                return &symbol;
            }
        }
        return nullptr;
    }

    /**
     * @brief Looks up a local or argument.
     * @param name Identifier spelling.
     * @return Register number or sentinel 64.
     */
    unsigned Local(std::string_view name) const noexcept {
        for (unsigned i = 0; i < locals_; ++i) {
            if (names_[i] == name) {
                return i;
            }
        }
        return 64;
    }

    /**
     * @brief Resolves a packed argN without occupying a permanent virtual register.
     * @param name Source identifier.
     * @return Index or the parameter count when not found.
     */
    [[nodiscard]] std::size_t ArgumentIndex(std::string_view name) const noexcept {
        if (!name.starts_with("arg") || name.size() < 4 || (name.size() > 4 && name[3] == '0')) {
            return parameters_.size();
        }
        std::size_t index  = 0;
        const auto* end    = name.data() + name.size();
        const auto  parsed = std::from_chars(name.data() + 3, end, index);
        return parsed.ec == std::errc{} && parsed.ptr == end && index < parameters_.size()
                   ? index
                   : parameters_.size();
    }

    /**
     * @brief Reserves a temporary slot distinct from call scratch registers.
     * @return Slot number, or zero after recording failure.
     */
    unsigned Push() noexcept {
        if (top_ >= 56) {
            Fail("Register limit exceeded");
            return 0;
        }
        records_[top_] = nullptr;
        return top_++;
    }

    /**
     * @brief Determines whether signed arithmetic is required.
     * @param type Numeric type.
     * @return True for signed integer types.
     */
    static bool Signed(Type type) noexcept {
        return type == Type::I8 || type == Type::I16 || type == Type::I32 || type == Type::I64;
    }

    /**
     * @brief Normalizes a register after a conversion or narrow operation.
     * @param reg Value register.
     * @param from Current encoding.
     * @param to Required type.
     * @param record Expected opaque type or null for numeric conversions.
     */
    void Convert(unsigned reg, Type from, Type to, const Record* record = nullptr) noexcept {
        using enum Opcode;
        if (out_.error_) {
            return;
        }
        if (from == Type::RECORD || to == Type::RECORD) {
            if (from != to || !record || records_[reg] != record) {
                Fail("Record type mismatch");
            }
            return;
        }
        if (from == Type::VOID_VALUE || to == Type::VOID_VALUE) {
            Fail("A numeric value is required");
            return;
        }
        if (from == to) {
            return;
        }
        if (to >= Type::F32) {
            if (from >= Type::F32) {
                Emit(from == Type::F32 ? F32_TO_F64 : F64_TO_F32, reg, reg);
            } else if (to == Type::F32) {
                Emit(Signed(from) ? F32_FROM_S64 : F32_FROM_U64, reg, reg);
            } else {
                Emit(Signed(from) ? F64_FROM_S64 : F64_FROM_U64, reg, reg);
            }
            return;
        }
        if (from >= Type::F32) {
            if (from == Type::F32) {
                Emit(Signed(to) ? F32_TO_S64 : F32_TO_U64, reg, reg);
            } else {
                Emit(Signed(to) ? F64_TO_S64 : F64_TO_U64, reg, reg);
            }
        }
        switch (to) {
        case Type::I8:  Emit(SEXT8, reg, reg); break;
        case Type::U8:  Emit(ZEXT8, reg, reg); break;
        case Type::I16: Emit(SEXT16, reg, reg); break;
        case Type::U16: Emit(ZEXT16, reg, reg); break;
        case Type::I32: Emit(SEXT32, reg, reg); break;
        case Type::U32: Emit(ZEXT32, reg, reg); break;
        default:        break;
        }
    }

    /**
     * @brief Converts a condition to zero or one with floating negative zero support.
     * @param reg Input and output register.
     * @param type Current scalar type.
     * @param invert Select equality to zero.
     */
    void Truth(unsigned reg, Type type, bool invert = false) noexcept {
        using enum Opcode;
        if (type == Type::VOID_VALUE || type == Type::RECORD) {
            Fail("Expected scalar condition");
        }
        const auto op = type == Type::F32   ? (invert ? F32_EQ : F32_NE)
                        : type == Type::F64 ? (invert ? F64_EQ : F64_NE)
                                            : (invert ? EQ : NE);
        Emit(op, reg, reg, 62);
    }

    /**
     * @brief Translates a cast, a typed memory read or an external call.
     * @param name Callee spelling.
     * @return Result type. One temporary holds the return bits.
     */
    Type Call(std::string_view name) noexcept {
        /*
         * Casts and explicit loads are resolved without runtime name lookup.
         */
        constexpr std::string_view kTypes[] = {
            "u8", "i8", "u16", "i16", "u32", "i32", "u64", "i64", "f32", "f64"};
        for (unsigned i = 0; i < 10; ++i) {
            const auto type = static_cast<Type>(i + 1);
            const bool load = name.starts_with("load_") && name.substr(5) == kTypes[i];
            if (name != kTypes[i] && !load) {
                continue;
            }
            const auto reg = top_;
            const auto arg = Expression();
            Need(")");
            if (load) {
                if (arg == Type::VOID_VALUE || arg >= Type::F32) {
                    Fail("Expected an integer address");
                }
                Emit(Binding::Access(type, false), reg, reg);
            } else {
                Convert(reg, arg, type);
            }
            return type;
        }
        const auto* fn = Find(name);
        if (!fn || fn->count_ < 0) {
            Fail("Unknown function");
            return Type::VOID_VALUE;
        }
        const auto base        = top_;
        const auto saved       = scratch_;
        const auto resultWords = fn->record_ ? (fn->record_->size_ + 7) / 8 : 0;
        const auto array       = saved + resultWords;
        const auto start       = out_.size_;
        const auto previous    = out_.workspace_;
        if (fn->packed_) {
            scratch_ = array + fn->parameters_.size();
            if (scratch_ > (out_.packed_ ? kWorkspaceLimit : 32)) {
                Fail("Call workspace exhausted");
                return Type::VOID_VALUE;
            }
            out_.workspace_ = std::max(out_.workspace_, scratch_);
        }
        for (int i = 0; i < fn->count_ && !out_.error_; ++i) {
            if (i) {
                Need(",");
            }
            const auto reg = top_;
            const auto arg = Expression();
            Convert(reg, arg, fn->parameters_[i], fn->records_[i]);
            if (fn->packed_) {
                /*
                 * Nested calls borrow disjoint words. Store one argument at a time to
                 * avoid imposing the expression register limit on function arity.
                 */
                if (!out_.packed_) {
                    Emit(Opcode::LOCAL, 61);
                }
                Emit(Opcode::STORE64, 0, out_.packed_ ? 1 : 61, reg, (array + i) * 8);
                top_ = base;
            }
        }
        Need(")");
        if (fn->packed_) {
            /*
             * A successful match has no nested calls or other effects. Borrowing
             * the entry input words also releases the redundant scratch allocation.
             */
            if (forward_inputs_ && out_.packed_ && !out_.error_ && fn->count_ &&
                CanForwardInputs(
                    out_.Instructions().subspan(start), fn->parameters_.size(), array)) {
                out_.size_      = start;
                out_.workspace_ = std::max(previous, array);
                Emit(Opcode::MOVE, 56, 0);
            } else {
                Address(56, array);
            }
            if (fn->record_) {
                Address(57, saved);
            }
            if (fn->context_) {
                Emit(Opcode::CONSTANT, 58, 0, 0, fn->context_);
            }
        } else {
            const unsigned first = fn->context_ ? 57 : 56;
            if (fn->context_) {
                Emit(Opcode::CONSTANT, 56, 0, 0, fn->context_);
            }
            for (int i = 0; i < fn->count_; ++i) {
                Emit(Opcode::MOVE, first + i, base + i);
            }
        }
        Emit(Opcode::CONSTANT, 60, 0, 0, fn->address_);
        top_            = base;
        const auto dest = Push();
        Emit(Opcode::CALL, dest, 56, 60);
        if (!out_.error_) {
            records_[dest] = fn->record_;
        }
        scratch_ = saved + resultWords;
        return fn->type_;
    }

    /**
     * @brief Materializes an address within the active call workspace.
     * @param reg Output register.
     * @param offset Word displacement.
     */
    void Address(unsigned reg, std::size_t offset) noexcept {
        if (!out_.packed_) {
            Emit(Opcode::LOCAL, reg, 0, 0, offset * 8);
        } else if (!offset) {
            Emit(Opcode::MOVE, reg, 1);
        } else {
            Emit(Opcode::CONSTANT, reg, 0, 0, offset * 8);
            Emit(Opcode::ADD, reg, 1, reg);
        }
    }

    /**
     * @brief Parses an integer or decimal floating literal.
     * @return Literal type, with raw bits held in the new temporary.
     */
    Type Number() noexcept {
        /*
         * Decimal parsing consumes a bounded source view. Hexadecimal integers are explicit.
         */
        const bool  hex    = Take("0x") || Take("0X");
        const auto* first  = source_.data() + pos_;
        const auto* end    = source_.data() + source_.size();
        Word        bits   = 0;
        const auto  number = std::from_chars(first, end, bits, hex ? 16 : 10);
        if (!hex && number.ptr != end &&
            (*number.ptr == '.' || *number.ptr == 'e' || *number.ptr == 'E')) {
            /*
             * Express 12.34 as 1234e-2. This keeps strtod independent of the current
             * decimal separator and works on libraries without floating from_chars.
             */
            char     literal[800]{};
            unsigned digits   = 0;
            int      fraction = 0;
            bool     point    = false;
            auto     cursor   = first;
            while (cursor != end) {
                if (*cursor == '.' && !point) {
                    point = true;
                } else if (*cursor >= '0' && *cursor <= '9') {
                    if (digits == 768) {
                        Fail("Floating literal too long");
                        return Type::VOID_VALUE;
                    }
                    literal[digits++] = *cursor;
                    if (point) {
                        ++fraction;
                    }
                } else {
                    break;
                }
                ++cursor;
            }
            if (!digits) {
                Fail("Missing digits");
                return Type::VOID_VALUE;
            }

            /*
             * Leave room for the decimal offset when combining the two exponents.
             */
            int exponent = 0;
            if (cursor != end && (*cursor == 'e' || *cursor == 'E')) {
                ++cursor;
                if (cursor != end && *cursor == '+') {
                    ++cursor;
                    if (cursor == end || *cursor == '-') {
                        Fail("Invalid exponent");
                        return Type::VOID_VALUE;
                    }
                }
                const auto parsed = std::from_chars(cursor, end, exponent);
                if (parsed.ec != std::errc{} || exponent < -100000 || exponent > 100000) {
                    Fail("Invalid exponent");
                    return Type::VOID_VALUE;
                }
                cursor = parsed.ptr;
            }
            literal[digits++] = 'e';
            std::to_chars(literal + digits, literal + sizeof(literal) - 1, exponent - fraction);
            const auto value = std::strtod(literal, nullptr);
            if (!std::isfinite(value)) {
                Fail("Floating literal out of range");
            }
            pos_ += cursor - first;
            Emit(Opcode::CONSTANT, Push(), 0, 0, ToWord(value));
            return Type::F64;
        }
        if (number.ec != std::errc{}) {
            Fail("Invalid integer literal");
        }
        pos_ += number.ptr - first;
        Emit(Opcode::CONSTANT, Push(), 0, 0, bits);
        return Type::U64;
    }

    /**
     * @brief Parses a prefix expression or variable read.
     * @return Type of the new topmost register.
     */
    Type Primary() noexcept {
        using enum Opcode;
        if (Take("(")) {
            const auto type = Expression();
            Need(")");
            return type;
        }
        for (auto op : {"!", "~", "-", "+"}) {
            if (!Take(op)) {
                continue;
            }
            const auto reg  = top_;
            const auto type = Expression(11);
            if (type == Type::VOID_VALUE || type == Type::RECORD) {
                Fail("Expected scalar operand");
            }
            if (*op == '!') {
                Truth(reg, type, true);
                return Type::U64;
            }
            if (*op == '~') {
                if (type >= Type::F32) {
                    Fail("Expected integer");
                }
                Emit(NOT, reg, reg);
                Convert(reg, Type::U64, type);
            }
            if (*op == '-') {
                Emit(type == Type::F32 ? F32_NEG : type == Type::F64 ? F64_NEG : NEG, reg, reg);
                if (type < Type::F32) {
                    return Type::I64;
                }
            }
            return type;
        }
        const auto name = Name();
        if (name.empty()) {
            return Number();
        }
        if (Take("(")) {
            return Call(name);
        }
        const auto local = Local(name);
        const auto reg   = Push();
        const auto index = ArgumentIndex(name);
        if (index < parameters_.size()) {
            Emit(LOAD64, reg, 0, 0, index * 8);
            records_[reg] = inputs_.empty() ? nullptr : inputs_[index];
            return parameters_[index];
        }
        if (local != 64) {
            records_[reg] = records_[local];
            Emit(MOVE, reg, local);
            return types_[local];
        }
        const auto* symbol = Find(name);
        if (!symbol || symbol->count_ >= 0) {
            Fail("Unknown variable");
            return Type::VOID_VALUE;
        }
        Emit(CONSTANT, reg, 0, 0, symbol->address_);
        Emit(Binding::Access(symbol->type_, false), reg, reg);
        return symbol->type_;
    }

    /**
     * @brief Lowers a binary expression after promoting its operands.
     * @param token Infix spelling.
     * @param reg First of two consecutive temporary registers.
     * @param lhs Left type.
     * @param rhs Right type.
     * @return Result type.
     */
    Type BinaryOp(std::string_view token, unsigned reg, Type lhs, Type rhs) noexcept {
        using enum Opcode;
        /*
         * Narrow integers promote to words. Floating precision follows the wider float.
         */
        if (lhs == Type::RECORD || rhs == Type::RECORD) {
            Fail("Record arithmetic is unsupported");
            return Type::VOID_VALUE;
        }
        const auto type = std::max(lhs, rhs) >= Type::F32 ? std::max(lhs, rhs)
                          : Signed(lhs) || Signed(rhs)    ? Type::I64
                                                          : Type::U64;
        Convert(reg, lhs, type);
        Convert(reg + 1, rhs, type);
        const bool single = type == Type::F32;
        const bool real   = type >= Type::F32;
        const bool sign   = Signed(type);
        const bool swap   = token == ">" || token == ">=";
        Opcode     op     = NOP;
        if (token == "+") {
            op = real ? (single ? F32_ADD : F64_ADD) : ADD;
        } else if (token == "-") {
            op = real ? (single ? F32_SUB : F64_SUB) : SUB;
        } else if (token == "*") {
            op = real ? (single ? F32_MUL : F64_MUL) : MUL;
        } else if (token == "/") {
            op = real ? (single ? F32_DIV : F64_DIV) : (sign ? SDIV : UDIV);
        } else if (token == "==") {
            op = real ? (single ? F32_EQ : F64_EQ) : EQ;
        } else if (token == "!=") {
            op = real ? (single ? F32_NE : F64_NE) : NE;
        } else if (token == "<" || token == ">") {
            op = real ? (single ? F32_LT : F64_LT) : (sign ? SLT : ULT);
        } else if (token == "<=" || token == ">=") {
            op = real ? (single ? F32_LE : F64_LE) : (sign ? SLE : ULE);
        } else if (real) {
            Fail("Integer operator on floating operand");
        } else if (token == "%") {
            op = sign ? SREM : UREM;
        } else if (token == "&") {
            op = AND;
        } else if (token == "|") {
            op = OR;
        } else if (token == "^") {
            op = XOR;
        } else if (token == "<<") {
            op = SHL;
        } else if (token == ">>") {
            op = sign ? ASHR : LSHR;
        }
        Emit(op, reg, reg + swap, reg + !swap);
        return swap || token == "==" || token == "!=" || token == "<" || token == "<=" ? Type::U64
                                                                                       : type;
    }

    /**
     * @brief Uses precedence climbing with explicit branches for short-circuit operators.
     * @param minimum Lowest precedence accepted by the current recursion level.
     * @return Type of the expression at its original temporary stack position.
     */
    Type Expression(unsigned minimum = 1) noexcept {
        if (out_.error_ || depth_ >= 96) {
            Fail("Expression nesting limit");
            return Type::VOID_VALUE;
        }
        ++depth_;
        const auto reg  = top_;
        auto       type = Primary();
        while (!out_.error_) {
            /*
             * Longer spellings must win over prefixes such as less-than and bitwise AND.
             */
            constexpr std::string_view kOperators[] = {
                "||",
                "&&",
                "==",
                "!=",
                "<=",
                ">=",
                "<<",
                ">>",
                "|",
                "^",
                "&",
                "<",
                ">",
                "+",
                "-",
                "*",
                "/",
                "%"};
            constexpr unsigned kLevel[] = {1, 2, 6, 6, 7, 7, 8, 8, 3, 4, 5, 7, 7, 9, 9, 10, 10, 10};
            Skip();
            unsigned i = 0;
            while (i < std::size(kOperators) && !source_.substr(pos_).starts_with(kOperators[i])) {
                ++i;
            }
            if (i == std::size(kOperators) || kLevel[i] < minimum) {
                break;
            }
            const auto token = kOperators[i];
            pos_ += token.size();
            if (i < 2) {
                const auto end = next_++;
                Truth(reg, type);
                Emit(i == 0 ? Opcode::JUMP_NONZERO : Opcode::JUMP_ZERO, 0, reg, 0, end);
                top_           = reg;
                const auto rhs = Expression(kLevel[i] + 1);
                Truth(reg, rhs);
                Emit(Opcode::LABEL, 0, 0, 0, end);
                type = Type::U64;
            } else {
                const auto rhs = Expression(kLevel[i] + 1);
                type           = BinaryOp(token, reg, type, rhs);
            }
            top_ = reg + 1;
        }
        --depth_;
        return type;
    }

    /**
     * @brief Lowers a lexical block and reclaims its local register slots.
     * @param nested True when braces are required.
     * @return True when all paths return a value.
     */
    bool Block(bool nested) noexcept {
        if (out_.error_ || depth_ >= 96) {
            Fail("Block nesting limit");
            return false;
        }
        ++depth_;
        if (nested) {
            Need("{");
        }
        const auto saved   = locals_;
        const auto scratch = scratch_;
        bool       returns = false;
        while (!out_.error_) {
            Skip();
            if (nested && Take("}")) {
                break;
            }
            if (pos_ == source_.size()) {
                if (nested) {
                    Fail("Unclosed block");
                }
                break;
            }
            if (returns) {
                Fail("Unreachable statement");
                break;
            }
            top_              = locals_;
            const auto before = scratch_;
            const auto count  = locals_;
            returns           = Statement();
            if (locals_ == count || types_[count] != Type::RECORD) {
                scratch_ = before;
            }
        }
        locals_  = saved;
        scratch_ = scratch;
        --depth_;
        return returns;
    }

    /**
     * @brief Emits conditionals, loops, assignments, calls and explicit returns.
     * @return True if this statement always returns.
     */
    bool Statement() noexcept {
        using enum Opcode;
        const auto word = Name();
        if (word.empty()) {
            Fail("Expected a statement");
            return false;
        }
        if (word == "if" || word == "while") {
            /*
             * A loop header precedes the condition so continue always recomputes it.
             */
            const bool loop  = word == "while";
            const auto begin = next_++;
            const auto end   = next_++;
            if (loop) {
                Emit(LABEL, 0, 0, 0, begin);
            }
            Need("(");
            const auto condition = Expression();
            Need(")");
            if (condition >= Type::F32 || condition == Type::VOID_VALUE) {
                Truth(locals_, condition);
            }
            Emit(JUMP_ZERO, 0, locals_, 0, end);
            if (loop) {
                const auto outerStart = std::exchange(start_, begin);
                const auto outerExit  = std::exchange(exit_, end);
                Block(true);
                start_ = outerStart;
                exit_  = outerExit;
                Emit(JUMP, 0, 0, 0, begin);
                Emit(LABEL, 0, 0, 0, end);
                return false;
            }
            const bool first  = Block(true);
            const auto resume = pos_;
            if (Name() == "else") {
                if (!first) {
                    Emit(JUMP, 0, 0, 0, begin);
                }
                Emit(LABEL, 0, 0, 0, end);
                const bool second = Block(true);
                if (!first) {
                    Emit(LABEL, 0, 0, 0, begin);
                }
                return first && second;
            }
            pos_ = resume;
            Emit(LABEL, 0, 0, 0, end);
            return false;
        }
        if (word == "return") {
            if (void_return_) {
                Need(";");
                Emit(RETURN);
                return true;
            }
            auto type = Expression();
            if (expected_ != Type::VOID_VALUE) {
                Convert(locals_, type, expected_, output_);
                type = expected_;
            }
            if (type == Type::VOID_VALUE ||
                (out_.result_ != Type::VOID_VALUE && type != out_.result_)) {
                Fail("Inconsistent return type");
            }
            out_.result_ = type;
            Emit(RETURN, 0, locals_);
            Need(";");
            return true;
        }
        if (word == "continue" || word == "break") {
            if (!start_) {
                Fail("Missing enclosing loop");
            }
            Emit(JUMP, 0, 0, 0, word == "continue" ? start_ : exit_);
        } else if (word == "let") {
            const auto name = Name();
            if (name.empty() || Find(name) || Local(name) != 64 ||
                ArgumentIndex(name) < parameters_.size() || locals_ >= 56) {
                Fail("Invalid or duplicate local");
                return false;
            }
            Need("=");
            const auto type = Expression();
            if (type == Type::VOID_VALUE) {
                Fail("Void variable");
            }
            names_[locals_]   = name;
            types_[locals_++] = type;
        } else if (Take("(")) {
            Call(word);
        } else {
            Need("=");
            const auto type  = Expression();
            const auto local = Local(word);
            const auto index = ArgumentIndex(word);
            if (index < parameters_.size()) {
                Convert(locals_, type, parameters_[index]);
                Emit(STORE64, 0, 0, locals_, index * 8);
            } else if (local != 64) {
                Convert(locals_, type, types_[local]);
                Emit(MOVE, local, locals_);
            } else {
                const auto* symbol = Find(word);
                if (!symbol || symbol->count_ >= 0 || !symbol->writable_) {
                    Fail("Variable is not writable");
                    return false;
                }
                Convert(locals_, type, symbol->type_);
                Emit(CONSTANT, 61, 0, 0, symbol->address_);
                Emit(Binding::Access(symbol->type_, true), 0, 61, locals_);
            }
        }
        Need(";");
        return false;
    }
};

}

#endif
