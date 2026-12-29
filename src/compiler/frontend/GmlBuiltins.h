#pragma once

#include <cstdint>
#include <string_view>

namespace gmide::compiler {

enum class BuiltinVarKind : uint8_t {
    None = 0,
    Global,        // GMS 1.4 global built-in (e.g. room, score, view_enabled, argument0) -> pushbltn + VARI varId=-6
    GlobalArray,   // GMS 1.4 global built-in array (e.g. view_xview, background_index) -> VARI varId=-6
    Instance,      // GMS 1.4 instance built-in (e.g. x, y, image_blend, sprite_index) -> push + VARI varId=-6
    InstanceArray, // GMS 1.4 instance built-in array (e.g. alarm, phy_collision_x) -> VARI varId=-6
};

// Zero-allocation sorted lookup tables for all GMS 1.4.1763 built-in constants and variables.
class GmlBuiltins {
public:
    static bool findConstant(std::string_view name, double& outValue) noexcept;
    static BuiltinVarKind lookupVariable(std::string_view name) noexcept;
    static bool isAnyBuiltinVariable(std::string_view name) noexcept {
        return lookupVariable(name) != BuiltinVarKind::None;
    }
    static bool isGlobalBuiltinVariable(std::string_view name) noexcept {
        const auto k = lookupVariable(name);
        return k == BuiltinVarKind::Global || k == BuiltinVarKind::GlobalArray;
    }
};

} // namespace gmide::compiler
