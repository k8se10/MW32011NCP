#pragma once

#include <cstdint>
#include <vector>

namespace IW5::gsc_bytecode
{
    // MW3 x64 fork.
    // The MW3 x64 script bytecode differs from MW3 x86 only in OP_GetAnimation (0x40): its operand is 8 bytes
    // instead of 4. The function sizes stored in the script stack differ accordingly. These functions convert a
    // whole .gscbin (gsc-tool format: name, compressedLen, len, bytecodeLen, compressed stack, bytecode) between
    // the two layouts, recalculating jumps, switches, local calls and function sizes.
    // Opcode sizes come from gsc-tool 1.4.10's own assembler (-m asm); validated on 308 x86 and 402 x64 scripts.
    // Throws std::runtime_error on invalid input.
    std::vector<uint8_t> GscBinX64ToX86(const std::vector<uint8_t>& gscbin);
    std::vector<uint8_t> GscBinX86ToX64(const std::vector<uint8_t>& gscbin);

    // Same conversion, only for the two buffers of a ScriptFile asset.
    // stack is the uncompressed buffer. Both are converted in place.
    void ScriptBuffersX86ToX64(std::vector<uint8_t>& stack, std::vector<uint8_t>& bytecode);
} // namespace IW5::gsc_bytecode
