#include "GscBytecodeIW5.h"

#include <algorithm>
#include <cstring>
#include <format>
#include <stdexcept>
#include <unordered_map>
#include <zlib.h>

namespace
{
    constexpr uint8_t OP_GETANIMATION = 0x40;
    constexpr uint8_t OP_SWITCH = 0x54;
    constexpr uint8_t OP_ENDSWITCH = 0x55;
    constexpr uint8_t OP_JUMPBACK = 0x4E;
    constexpr uint8_t OP_JUMP = 0x5C;
    constexpr size_t GETANIMATION_SIZE_X86 = 5u;
    constexpr size_t GETANIMATION_SIZE_X64 = 9u;

    int InstructionSizeX86(const uint8_t op)
    {
        static const std::unordered_map<uint8_t, int> SIZES{
            {0x00, 1}, {0x01, 1}, {0x02, 2}, {0x03, 2}, {0x04, 3}, {0x05, 3}, {0x06, 5}, {0x07, 3}, {0x08, 3}, {0x09, 5}, {0x0A, 3},
            {0x0B, 1}, {0x0C, 1}, {0x0D, 1}, {0x0E, 2}, {0x0F, 2}, {0x10, 1}, {0x11, 1}, {0x12, 1}, {0x13, 1}, {0x14, 1}, {0x15, 1},
            {0x16, 2}, {0x17, 2}, {0x18, 1}, {0x19, 1}, {0x1A, 2}, {0x1B, 2}, {0x1C, 1}, {0x1D, 1}, {0x1E, 1}, {0x1F, 1}, {0x20, 1},
            {0x21, 4}, {0x22, 4}, {0x23, 4}, {0x24, 5}, {0x25, 5}, {0x26, 5}, {0x27, 5}, {0x28, 4}, {0x29, 4}, {0x2A, 4}, {0x2B, 5},
            {0x2C, 5}, {0x2D, 5}, {0x2E, 5}, {0x2F, 1}, {0x30, 1}, {0x31, 2}, {0x33, 2}, {0x35, 2}, {0x36, 2}, {0x37, 3}, {0x38, 13},
            {0x39, 1}, {0x3A, 1}, {0x3B, 1}, {0x3D, 1}, {0x3E, 1}, {0x3F, 1}, {0x40, 5}, {0x41, 1}, {0x42, 1}, {0x43, 1}, {0x45, 3},
            {0x47, 1}, {0x48, 1}, {0x49, 1}, {0x4A, 1}, {0x4B, 1}, {0x4C, 3}, {0x4D, 1}, {0x4E, 3}, {0x4F, 1}, {0x50, 1}, {0x51, 1},
            {0x52, 1}, {0x53, 1}, {0x54, 5}, {0x56, 1}, {0x57, 3}, {0x58, 1}, {0x5B, 1}, {0x5C, 5}, {0x5D, 1}, {0x5E, 1}, {0x5F, 1},
            {0x60, 1}, {0x61, 3}, {0x62, 1}, {0x63, 2}, {0x64, 4}, {0x65, 4}, {0x66, 1}, {0x67, 3}, {0x68, 3}, {0x69, 3}, {0x6A, 3},
            {0x6B, 3}, {0x6C, 3}, {0x6D, 3}, {0x6E, 3}, {0x6F, 3}, {0x70, 2}, {0x71, 1}, {0x72, 2}, {0x73, 2}, {0x74, 2}, {0x75, 1},
            {0x76, 1}, {0x77, 1}, {0x79, 2}, {0x7A, 3}, {0x7B, 1}, {0x7D, 3}, {0x7E, 3}, {0x7F, 1}, {0x80, 2}, {0x81, 2}, {0x82, 2},
            {0x83, 1}, {0x84, 3}, {0x85, 3}, {0x86, 3}, {0x87, 3}, {0x88, 3}, {0x89, 3}, {0x8A, 4}, {0x8B, 3}, {0x8C, 3}, {0x8D, 3},
            {0x8E, 3}, {0x8F, 3}, {0x90, 3}, {0x91, 4}, {0x92, 1}, {0x93, 1}, {0x94, 1}, {0x95, 2}, {0x96, 1}, {0x97, 1},
        };
        const auto it = SIZES.find(op);
        return it == SIZES.end() ? -1 : it->second;
    }

    bool IsJumpI16(const uint8_t op)
    {
        return op == 0x45 || op == 0x4C || op == 0x57 || op == 0x61;
    }

    bool IsLocalCall(const uint8_t op)
    {
        return (op >= 0x21 && op <= 0x27) || op == 0x64;
    }

    bool IsStackStr1(const uint8_t op)
    {
        return op == 0x0A || op == 0x37 || op == 0x74;
    }

    bool IsStackFar(const uint8_t op)
    {
        return (op >= 0x28 && op <= 0x2E) || op == 0x65;
    }

    bool IsStackField(const uint8_t op)
    {
        return (op >= 0x67 && op <= 0x6F) || op == 0x7A || op == 0x7D || op == 0x7E;
    }

    template<typename T> T Read(const std::vector<uint8_t>& b, const size_t o)
    {
        if (o + sizeof(T) > b.size())
            throw std::runtime_error("read out of bounds");
        T v;
        std::memcpy(&v, &b[o], sizeof(T));
        return v;
    }

    template<typename T> void Write(std::vector<uint8_t>& b, const size_t o, const T v)
    {
        std::memcpy(&b[o], &v, sizeof(T));
    }

    int32_t ReadS24(const std::vector<uint8_t>& b, const size_t o)
    {
        if (o + 3 > b.size())
            throw std::runtime_error("read out of bounds");
        int32_t v = b[o] | (b[o + 1] << 8) | (b[o + 2] << 16);
        if (v & 0x800000)
            v |= static_cast<int32_t>(0xFF000000);
        return v;
    }

    void WriteS24(std::vector<uint8_t>& b, const size_t o, const int32_t v)
    {
        b[o] = static_cast<uint8_t>(v & 0xFF);
        b[o + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        b[o + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    }

    struct Instruction
    {
        size_t pos;
        uint8_t op;
        size_t size;
    };

    std::vector<Instruction> Walk(const std::vector<uint8_t>& bc, const bool x64)
    {
        std::vector<Instruction> out;
        if (bc.empty())
            return out;
        size_t p = 1; // the first byte is a 0 prefix
        while (p < bc.size())
        {
            const auto op = bc[p];
            size_t size;
            if (op == OP_ENDSWITCH)
                size = 3u + 7u * Read<uint16_t>(bc, p + 1);
            else if (op == OP_GETANIMATION)
                size = x64 ? GETANIMATION_SIZE_X64 : GETANIMATION_SIZE_X86;
            else
            {
                const auto s = InstructionSizeX86(op);
                if (s < 0)
                    throw std::runtime_error(std::format("unknown opcode 0x{:02X} at {}", op, p));
                size = static_cast<size_t>(s);
            }
            out.push_back({p, op, size});
            p += size;
        }
        if (p != bc.size())
            throw std::runtime_error("bytecode does not end on an instruction");
        return out;
    }

    // delta: size change of every OP_GetAnimation (-4 for x64 -> x86, +4 for x86 -> x64)
    std::vector<uint8_t> ConvertBytecode(const std::vector<uint8_t>& bc, const std::vector<Instruction>& insts, const int64_t delta)
    {
        if (bc.empty())
            return bc;

        std::unordered_map<size_t, int64_t> newPos;
        int64_t shift = 0;
        for (const auto& i : insts)
        {
            newPos[i.pos] = static_cast<int64_t>(i.pos) + shift;
            if (i.op == OP_GETANIMATION)
                shift += delta;
        }
        newPos[bc.size()] = static_cast<int64_t>(bc.size()) + shift;

        const auto map = [&newPos](const int64_t old) -> int64_t
        {
            if (old < 0)
                throw std::runtime_error("branch target out of bounds");
            const auto it = newPos.find(static_cast<size_t>(old));
            if (it == newPos.end())
                throw std::runtime_error("branch target is not an instruction start");
            return it->second;
        };

        std::vector<uint8_t> out(bc.begin(), bc.begin() + 1);
        for (const auto& i : insts)
        {
            std::vector<uint8_t> ins(bc.begin() + static_cast<ptrdiff_t>(i.pos), bc.begin() + static_cast<ptrdiff_t>(i.pos + i.size));
            const auto p = static_cast<int64_t>(i.pos);
            const auto np = newPos[i.pos];
            const auto size = static_cast<int64_t>(i.size);

            if (i.op == OP_GETANIMATION)
            {
                // The operand is a placeholder that the game fills when linking the script (gsc-tool writes zeros)
                ins.assign(static_cast<size_t>(size + delta), 0u);
                ins[0] = OP_GETANIMATION;
                out.insert(out.end(), ins.begin(), ins.end());
                continue;
            }

            if (IsJumpI16(i.op))
            {
                const auto tgt = p + size + Read<int16_t>(ins, 1);
                Write<int16_t>(ins, 1, static_cast<int16_t>(map(tgt) - (np + size)));
            }
            else if (i.op == OP_JUMP)
            {
                const auto tgt = p + size + Read<int32_t>(ins, 1);
                Write<int32_t>(ins, 1, static_cast<int32_t>(map(tgt) - (np + size)));
            }
            else if (i.op == OP_JUMPBACK)
            {
                const auto tgt = p + size - Read<uint16_t>(ins, 1);
                Write<uint16_t>(ins, 1, static_cast<uint16_t>((np + size) - map(tgt)));
            }
            else if (i.op == OP_SWITCH)
            {
                const auto tgt = p + size + Read<int32_t>(ins, 1) - 1;
                Write<int32_t>(ins, 1, static_cast<int32_t>(map(tgt) - (np + size) + 1));
            }
            else if (i.op == OP_ENDSWITCH)
            {
                const auto count = Read<uint16_t>(ins, 1);
                for (auto c = 0u; c < count; c++)
                {
                    const auto e = 3 + 7 * static_cast<int64_t>(c);
                    const auto v = ReadS24(ins, static_cast<size_t>(e + 4));
                    if (v % 4)
                        throw std::runtime_error("case offset is not a multiple of 4");
                    const auto tgt = p + e + 4 + v / 4;
                    WriteS24(ins, static_cast<size_t>(e + 4), static_cast<int32_t>((map(tgt) - (np + e + 4)) * 4));
                }
            }
            else if (IsLocalCall(i.op))
            {
                const auto v = ReadS24(ins, 1);
                if (v % 4)
                    throw std::runtime_error("local call offset is not a multiple of 4");
                const auto tgt = p + 1 + v / 4;
                WriteS24(ins, 1, static_cast<int32_t>((map(tgt) - (np + 1)) * 4));
            }
            out.insert(out.end(), ins.begin(), ins.end());
        }
        return out;
    }

    size_t SkipCStr(const std::vector<uint8_t>& s, const size_t o)
    {
        for (auto i = o; i < s.size(); i++)
        {
            if (s[i] == 0)
                return i + 1;
        }
        throw std::runtime_error("unterminated string in stack");
    }

    // Stack: per function u32 size + u16 id (+ name when id is 0), followed by what the instructions consume.
    std::vector<uint8_t> FixStack(const std::vector<uint8_t>& stack, const std::vector<uint8_t>& bc, const std::vector<Instruction>& insts, const int64_t delta)
    {
        auto out = stack;
        size_t sp = 0;
        size_t k = 0;
        size_t pos = 1;
        while (sp < stack.size())
        {
            const auto hdr = sp;
            const auto size = Read<uint32_t>(stack, sp);
            const auto id = Read<uint16_t>(stack, sp + 4);
            sp += 6;
            if (id == 0)
                sp = SkipCStr(stack, sp);
            const auto end = pos + size;
            int64_t getAnimationCount = 0;
            while (k < insts.size() && insts[k].pos < end)
            {
                const auto& i = insts[k];
                if (IsStackStr1(i.op))
                    sp = SkipCStr(stack, sp);
                else if (i.op == OP_GETANIMATION)
                {
                    sp = SkipCStr(stack, SkipCStr(stack, sp));
                    getAnimationCount++;
                }
                else if (IsStackFar(i.op))
                {
                    for (auto n = 0; n < 2; n++)
                    {
                        const auto v = Read<uint16_t>(stack, sp);
                        sp += 2;
                        if (v == 0)
                            sp = SkipCStr(stack, sp);
                    }
                }
                else if (IsStackField(i.op) && Read<uint16_t>(bc, i.pos + 1) == 0xFFFF)
                {
                    const auto v = Read<uint16_t>(stack, sp);
                    sp += 2;
                    if (v == 0)
                        sp = SkipCStr(stack, sp);
                }
                else if (i.op == OP_ENDSWITCH)
                {
                    const auto count = Read<uint16_t>(bc, i.pos + 1);
                    for (auto c = 0u; c < count; c++)
                    {
                        if (Read<uint32_t>(bc, i.pos + 3 + 7 * c) < 0x40000)
                            sp = SkipCStr(stack, sp);
                    }
                }
                k++;
            }
            if (k < insts.size() && insts[k].pos != end)
                throw std::runtime_error("function size does not match the bytecode");
            Write<uint32_t>(out, hdr, static_cast<uint32_t>(static_cast<int64_t>(size) + delta * getAnimationCount));
            pos = end;
        }
        if (k != insts.size() || sp != stack.size())
            throw std::runtime_error("stack does not match the bytecode");
        return out;
    }

    void ConvertBuffers(std::vector<uint8_t>& stack, std::vector<uint8_t>& bytecode, const bool fromX64)
    {
        const auto delta = fromX64 ? int64_t(-4) : int64_t(4);
        const auto insts = Walk(bytecode, fromX64);
        auto newBc = ConvertBytecode(bytecode, insts, delta);
        if (!stack.empty())
            stack = FixStack(stack, bytecode, insts, delta);
        bytecode = std::move(newBc);
    }

    std::vector<uint8_t> ConvertGscBin(const std::vector<uint8_t>& d, const bool fromX64)
    {
        const auto nameEnd = std::find(d.begin(), d.end(), static_cast<uint8_t>(0));
        if (nameEnd == d.end())
            throw std::runtime_error("invalid gscbin");
        const auto o = static_cast<size_t>(nameEnd - d.begin()) + 1;
        auto compressedLen = Read<uint32_t>(d, o);
        const auto len = Read<uint32_t>(d, o + 4);
        const auto bytecodeLen = Read<uint32_t>(d, o + 8);
        const auto bufStart = o + 12;
        if (bufStart + compressedLen + bytecodeLen > d.size())
            throw std::runtime_error("truncated gscbin");

        std::vector<uint8_t> buf(d.begin() + static_cast<ptrdiff_t>(bufStart), d.begin() + static_cast<ptrdiff_t>(bufStart + compressedLen));
        std::vector<uint8_t> bc(d.begin() + static_cast<ptrdiff_t>(bufStart + compressedLen),
                                d.begin() + static_cast<ptrdiff_t>(bufStart + compressedLen + bytecodeLen));

        std::vector<uint8_t> stack;
        if (compressedLen > 0)
        {
            stack.resize(len);
            auto destLen = static_cast<uLongf>(len);
            if (uncompress(stack.data(), &destLen, buf.data(), static_cast<uLong>(buf.size())) != Z_OK)
                throw std::runtime_error("could not inflate script stack");
            stack.resize(destLen);
        }
        const auto oldStack = stack;

        ConvertBuffers(stack, bc, fromX64);

        if (compressedLen > 0 && stack != oldStack)
        {
            auto outLen = compressBound(static_cast<uLong>(stack.size()));
            std::vector<uint8_t> nbuf(outLen);
            if (compress2(nbuf.data(), &outLen, stack.data(), static_cast<uLong>(stack.size()), 9) != Z_OK)
                throw std::runtime_error("could not deflate script stack");
            nbuf.resize(outLen);
            buf = std::move(nbuf);
            compressedLen = static_cast<uint32_t>(buf.size());
        }

        std::vector<uint8_t> out(d.begin(), d.begin() + static_cast<ptrdiff_t>(o));
        const uint32_t header[3]{compressedLen, len, static_cast<uint32_t>(bc.size())};
        const auto* h = reinterpret_cast<const uint8_t*>(header);
        out.insert(out.end(), h, h + sizeof(header));
        out.insert(out.end(), buf.begin(), buf.end());
        out.insert(out.end(), bc.begin(), bc.end());
        return out;
    }
} // namespace

namespace IW5::gsc_bytecode
{
    std::vector<uint8_t> GscBinX64ToX86(const std::vector<uint8_t>& gscbin)
    {
        return ConvertGscBin(gscbin, true);
    }

    std::vector<uint8_t> GscBinX86ToX64(const std::vector<uint8_t>& gscbin)
    {
        return ConvertGscBin(gscbin, false);
    }

    void ScriptBuffersX86ToX64(std::vector<uint8_t>& stack, std::vector<uint8_t>& bytecode)
    {
        ConvertBuffers(stack, bytecode, false);
    }
} // namespace IW5::gsc_bytecode
