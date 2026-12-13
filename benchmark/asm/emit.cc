/**
 * @file emit.cc
 * @brief Exports instructions for a single encoder selected by the QEMU test driver.
 */

#include "asm/asm.h"

#include <cstdio>

/**
 * @brief Writes all five binary operations and one composed expression.
 * @return Zero after all length-prefixed instruction sequences have been written.
 */
int main() {
    /*
     * The driver includes one target header at compile time. No foreign instructions
     * are mapped into executable memory on the machine running the encoder.
     */
    constexpr XOS::ASM::Op kExpression[] = {XOS::ASM::Op::ADD, XOS::ASM::Op::XOR};
    std::uint8_t           storage[24];
    for (int index = 0; index < 6; ++index) {
        /*
         * The final case checks that the first result remains live.
         */
        const auto operation = static_cast<XOS::ASM::Op>(index);
        const auto program   = index == 5 ? std::span<const XOS::ASM::Op>(kExpression)
                                          : std::span<const XOS::ASM::Op>(&operation, 1);
        const auto bytes     = XOS::ASM::Detail::Encode(program, storage);
        if (bytes.empty() || std::putchar(static_cast<int>(bytes.size())) == EOF ||
            std::fwrite(bytes.data(), 1, bytes.size(), stdout) != bytes.size()) {
            return 1;
        }
    }
    return 0;
}
