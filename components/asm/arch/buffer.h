/**
 * @file buffer.h
 * @brief Counts native bytes on the layout pass and writes them on the emission pass.
 */

#ifndef XOS_ASM_ARCH_BUFFER_H
#define XOS_ASM_ARCH_BUFFER_H

#include "../instruction.h"

#include <bit>
#include <cstring>
#include <initializer_list>
#include <span>

namespace XOS::ASM::Detail {

/**
 * @brief Sequential emitter over optional caller-owned storage. Null storage measures size.
 */
struct Buffer {
    /**
     * @brief Output base, writable capacity, and total bytes requested so far.
     */
    std::uint8_t* data_     = nullptr;
    std::size_t   capacity_ = 0;
    std::size_t   size_     = 0;

    /**
     * @brief Register homes that can be read and whether local storage is observable.
     */
    Word used_   = ~Word{0};
    bool locals_ = true;

    /**
     * @brief False when a branch is outside its encoded range.
     */
    bool valid_ = true;

    /**
     * @brief Records addressable slots once at compile time.
     * @param program Validated instruction stream.
     */
    void Analyze(std::span<const Instruction> program) noexcept {
        used_   = 0;
        locals_ = false;
        for (const auto& ins : program) {
            /*
             * Carry, vector groups and indirect calls can read implicit registers.
             */
            used_ |=
                (Word{1} << ins.left_) | (Word{1} << ins.right_) | (Word{1} << ins.destination_);
            if (ins.opcode_ == Opcode::CALL || ins.opcode_ == Opcode::TAIL_CALL) {
                used_ |= Word{15} << ins.left_;
            }
            if (ins.opcode_ == Opcode::ADC || ins.opcode_ == Opcode::SBB ||
                ins.opcode_ == Opcode::ADC32 || ins.opcode_ == Opcode::SBB32) {
                used_ |= Word{1} << 63;
            }
            if (ins.opcode_ >= Opcode::V_COPY) {
                used_ = ~Word{0};
            }
            if (ins.opcode_ == Opcode::LOCAL) {
                locals_ = true;
            }
        }
    }

    /**
     * @brief Checks whether a frame slot is observable.
     * @param slot Word index within the frame.
     * @return True for used registers and addressable local bytes.
     */
    [[nodiscard]] bool Used(unsigned slot) const noexcept {
        return slot >= 64 ? locals_ : (used_ & (Word{1} << slot)) != 0;
    }

    /**
     * @brief Writes a fixed width instruction or literal in target byte order.
     * @param value Native value. The second pass checks total length before publishing.
     */
    template <typename T>
    void Put(T value) noexcept {
        if (data_ && size_ <= capacity_ && sizeof(T) <= capacity_ - size_) {
            std::memcpy(data_ + size_, &value, sizeof(T));
        }
        size_ += sizeof(T);
    }

    /**
     * @brief Appends variable length instruction bytes.
     * @param bytes Sequence in instruction order.
     */
    void Bytes(std::initializer_list<std::uint8_t> bytes) noexcept {
        for (auto byte : bytes) {
            Put(byte);
        }
    }
};

}

#endif
