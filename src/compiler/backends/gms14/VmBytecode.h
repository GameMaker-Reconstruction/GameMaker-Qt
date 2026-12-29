#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

namespace gmide::compiler {

// Exact GMS 1.4.1763 Bytecode v16 instruction opcodes (verified against GMAssetCompiler14 Enum13 & GML2VM).
enum class VmOp : uint8_t {
    PushV         = 128, // 0x80
    Push          = 192, // 0xC0
    PushLocal     = 193, // 0xC1
    PushGlobal    = 194, // 0xC2
    PushBuiltin   = 195, // 0xC3
    PushImmediate = 132, // 0x84 (16-bit signed immediate in low 16 bits, type=Error(15))
    Pop           = 69,  // 0x45
    PopV          = 5,   // 0x05
    Dup           = 134, // 0x86
    Conv          = 7,   // 0x07
    Mul           = 8,   // 0x08
    Div           = 9,   // 0x09
    Rem           = 10,  // 0x0A (integer `div`)
    Mod           = 11,  // 0x0B (`mod` / `%`)
    Add           = 12,  // 0x0C
    Sub           = 13,  // 0x0D
    And           = 14,  // 0x0E
    Or            = 15,  // 0x0F
    Xor           = 16,  // 0x10
    Neg           = 17,  // 0x11
    Not           = 18,  // 0x12 (logical `!` on Bool, bitwise `~` on Int/Long)
    Shl           = 19,  // 0x13
    Shr           = 20,  // 0x14
    Set           = 21,  // 0x15 (comparison with VmCond in bits 8..15)
    Branch        = 182, // 0xB6
    BTrue         = 183, // 0xB7
    BFalse        = 184, // 0xB8
    Call          = 217, // 0xD9
    CallV         = 153, // 0x99
    PushEnv       = 186, // 0xBA
    PopEnv        = 187, // 0xBB
    Ret           = 156, // 0x9C
    Exit          = 157, // 0x9D
    PopNull       = 158, // 0x9E (`popz`)
    Break         = 255, // 0xFF (0xFFFF = chkindex)
};

// Exact GMS 1.4.1763 VM stack data types (eVM_Type).
enum class VmType : uint8_t {
    Double      = 0,
    Float       = 1,
    Int         = 2,
    Long        = 3,
    Bool        = 4,
    Variable    = 5,
    String      = 6,
    Instance    = 7,
    Delete      = 8,
    Undefined   = 9,
    UnsignedInt = 10,
    Colour      = 11,
    Error       = 15, // Used for immediate int16, break, popenv drop, pop-swap
};

// Exact GMS 1.4.1763 comparison condition codes (eVM_ConditionCode).
enum class VmCond : uint8_t {
    None = 0,
    Lt   = 1,
    Le   = 2,
    Eq   = 3,
    Ne   = 4,
    Ge   = 5,
    Gt   = 6,
};

// Variable reference top-4-bit flags (GMS 1.4.1763 uses 28-bit offset / 4-bit flags!).
namespace VmVarFlags {
constexpr uint32_t kNotArray       = 0x80000000u; // int.MinValue
constexpr uint32_t kObjIndOver     = 0x40000000u; // instanceId >= 100000
constexpr uint32_t kObjIndEmbed    = 0x20000000u; // who embedded in low 16 bits of instruction
constexpr uint32_t kNotConfig      = 0x10000000u; // 268435456
constexpr uint32_t kSimpleVar      = kNotArray | kObjIndEmbed; // 0xA0000000u (-1610612736)
constexpr uint32_t kOffsetMask14   = 0x0FFFFFFFu; // GMS 1.4 28-bit delta mask
constexpr uint32_t kFlagsMask14    = 0xF0000000u;
} // namespace VmVarFlags

// Special GMS instance/target IDs
namespace VmObjectId {
constexpr int32_t kSelf         = -1;
constexpr int32_t kOther        = -2;
constexpr int32_t kAll          = -3;
constexpr int32_t kNoone        = -4;
constexpr int32_t kGlobal       = -5;
constexpr int32_t kNotSpecified = -6;
constexpr int32_t kLocal        = -7;
} // namespace VmObjectId

enum class VmVarScope : uint8_t {
    Global   = 0, // -5
    Instance = 1, // -1 (also built-in global/instance variables with varId = -6)
    Local    = 2, // -7
};

inline uint32_t encodeArgDouble(VmType a, VmType b) noexcept {
    return (static_cast<uint32_t>(a) & 0xFu) | ((static_cast<uint32_t>(b) & 0xFu) << 4);
}

inline uint32_t encodeInst(VmOp op, uint32_t arg, uint32_t low16 = 0) noexcept {
    return (static_cast<uint32_t>(op) << 24) | ((arg & 0xFFu) << 16) | (low16 & 0xFFFFu);
}

inline uint32_t encodeInst1(VmOp op, VmType t1, uint32_t low16 = 0) noexcept {
    return encodeInst(op, static_cast<uint32_t>(t1), low16);
}

inline uint32_t encodeInst2(VmOp op, VmType t1, VmType t2, uint32_t low16 = 0) noexcept {
    return encodeInst(op, encodeArgDouble(t1, t2), low16);
}

inline uint32_t encodeCmp(VmType rightType, VmType leftType, VmCond cond) noexcept {
    return (static_cast<uint32_t>(VmOp::Set) << 24) |
           (encodeArgDouble(rightType, leftType) << 16) |
           (static_cast<uint32_t>(cond) << 8);
}

inline uint32_t encodeBranch(VmOp op, int32_t byteOffset) noexcept {
    return (static_cast<uint32_t>(op) << 24) | (static_cast<uint32_t>(byteOffset >> 2) & 0x007FFFFFu);
}

inline int vmTypeStackSize(VmType t) noexcept {
    switch (t) {
    case VmType::Double:
    case VmType::Long:
        return 8;
    case VmType::Variable:
        return 12;
    case VmType::Float:
    case VmType::Int:
    case VmType::Bool:
    case VmType::String:
        return 4;
    default:
        return 0;
    }
}

// Fast contiguous bytecode stream with forward/backward branch label patching.
class VmStream {
public:
    VmStream() { m_bytes.reserve(512); }

    uint32_t pos() const noexcept { return static_cast<uint32_t>(m_bytes.size()); }
    const std::vector<uint8_t>& bytes() const noexcept { return m_bytes; }
    std::vector<uint8_t>& bytes() noexcept { return m_bytes; }

    void emitU32(uint32_t v) {
        const size_t o = m_bytes.size();
        m_bytes.resize(o + 4);
        std::memcpy(m_bytes.data() + o, &v, 4);
    }

    void emitI32(int32_t v) {
        emitU32(static_cast<uint32_t>(v));
    }

    void emitI64(int64_t v) {
        const size_t o = m_bytes.size();
        m_bytes.resize(o + 8);
        std::memcpy(m_bytes.data() + o, &v, 8);
    }

    void emitF64(double v) {
        const size_t o = m_bytes.size();
        m_bytes.resize(o + 8);
        std::memcpy(m_bytes.data() + o, &v, 8);
    }

    void patchU32(uint32_t offset, uint32_t v) noexcept {
        std::memcpy(m_bytes.data() + offset, &v, 4);
    }

    uint32_t readU32(uint32_t offset) const noexcept {
        uint32_t v = 0;
        std::memcpy(&v, m_bytes.data() + offset, 4);
        return v;
    }

private:
    std::vector<uint8_t> m_bytes;
};

struct VmLabel {
    uint32_t address = 0;
    bool marked = false;
    int breakCount = 0;
    std::vector<uint32_t> patchSites;

    void emitJump(VmStream& s, VmOp op) {
        if (marked) {
            const int32_t delta = static_cast<int32_t>(address) - static_cast<int32_t>(s.pos());
            s.emitU32(encodeBranch(op, delta));
        } else {
            patchSites.push_back(s.pos());
            s.emitU32(encodeBranch(op, 0));
        }
    }

    void mark(VmStream& s) {
        address = s.pos();
        marked = true;
        for (uint32_t site : patchSites) {
            const uint32_t existing = s.readU32(site);
            const VmOp op = static_cast<VmOp>((existing >> 24) & 0xFFu);
            const int32_t delta = static_cast<int32_t>(address) - static_cast<int32_t>(site);
            s.patchU32(site, encodeBranch(op, delta));
        }
        patchSites.clear();
    }
};

} // namespace gmide::compiler
