// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: what the lamps of photo mode need to know of a surface, from the game's own shading.
// The scene's pixel shaders write only the lit colour. The variant for photo mode also writes to
// PhotoMaterial::Output:
//   xy  the normal in world space, folded onto a square (octahedral)
//   z   shine
//   w   0: no normal, not a ship; 1/3: a normal, not a ship; 2/3: a ship without a normal; 1: a ship
//       with one. The target is cleared to 0, so an unknown surface is matt and has no normal.
// Four bytes a sample: the target has four samples a pixel, and on the Steam Deck the CPU waits
// for the same memory.
//
// The shaders are one family, so their arithmetic tells the parts:
//   shine   the sun's highlight ends in "/ max(0.0698, 0.174532935 * r)". What it is multiplied
//           with, apart from the sun's colour, is the texture's shine mask. No highlight: matt.
//   normal  "clamp(dot(constant, v))" is the sun on the surface. Its mirror direction
//           "v * s - view" is used the same way and is left out.
//   ship    only the ships have the nine-term ambient light, which ends in "max(0.0100021362, x)".

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <boost/container/small_vector.hpp>

#include "shader_recompiler/ir/basic_block.h"
#include "shader_recompiler/ir/ir_emitter.h"
#include "shader_recompiler/ir/passes/ir_passes.h"
#include "shader_recompiler/ir/program.h"
#include "shader_recompiler/runtime_info.h"

namespace Shader::Optimization {

namespace {

constexpr float HighlightScale = 0.174532935f;
constexpr float AmbientFloor = 0.0100021362f;

bool IsNear(const IR::Value& value, float wanted) {
    return value.IsImmediate() && value.Type() == IR::Type::F32 &&
           std::abs(value.F32() - wanted) < wanted * 1e-5f;
}

IR::Inst* Is(const IR::Value& value, IR::Opcode opcode) {
    IR::Inst* inst = value.TryInst();
    return inst && inst->GetOpcode() == opcode ? inst : nullptr;
}

/// A float of the shader's constant buffers: the buffer and the index in it.
struct Constant {
    IR::Value buffer;
    u32 index;
};

IR::Inst* ConstantRead(IR::Value value) {
    if (const auto* cast = Is(value, IR::Opcode::BitCastF32U32)) {
        value = cast->Arg(0);
    }
    return Is(value, IR::Opcode::ReadConstBuffer);
}

std::optional<Constant> AsConstant(const IR::Value& value) {
    const auto* read = ConstantRead(value);
    if (!read || !read->Arg(1).IsImmediate()) {
        return std::nullopt;
    }
    return Constant{read->Arg(0), read->Arg(1).U32()};
}

bool IsConstant(const IR::Value& value) {
    return value.IsImmediate() || ConstantRead(value);
}

/// The mask that the highlight is multiplied with, from the anchor "0.174532935 * r".
std::optional<IR::F32> ShineMask(IR::Inst& anchor) {
    boost::container::small_vector<IR::Inst*, 16> front, seen;
    for (const auto& max : anchor.Uses()) {
        if (max.user->GetOpcode() != IR::Opcode::FPMax32) {
            continue;
        }
        for (const auto& use : max.user->Uses()) {
            const auto opcode = use.user->GetOpcode();
            if (opcode == IR::Opcode::FPRecip32 ||
                (opcode == IR::Opcode::FPDiv32 && use.operand == 1)) {
                front.push_back(use.user);
                seen.push_back(use.user);
            }
        }
    }
    struct Candidate {
        IR::Value value;
        u32 count;
    };
    boost::container::small_vector<Candidate, 4> candidates;
    while (!front.empty()) {
        IR::Inst* const inst = front.back();
        front.pop_back();
        for (const auto& use : inst->Uses()) {
            if (use.user->GetOpcode() != IR::Opcode::FPMul32 ||
                std::ranges::find(seen, use.user) != seen.end()) {
                continue;
            }
            front.push_back(use.user);
            seen.push_back(use.user);
            // The sun's colour times the mask: take the constants off.
            IR::Value factor = use.user->Arg(1 - use.operand);
            bool scaled = false;
            while (const auto* mul = Is(factor, IR::Opcode::FPMul32)) {
                const bool first = IsConstant(mul->Arg(0));
                if (first == IsConstant(mul->Arg(1))) {
                    break;
                }
                factor = mul->Arg(first ? 1 : 0);
                scaled = true;
            }
            if (!scaled) {
                continue;
            }
            const auto known = std::ranges::find(candidates, factor, &Candidate::value);
            if (known != candidates.end()) {
                ++known->count;
            } else {
                candidates.push_back({factor, 1});
            }
        }
    }
    if (candidates.empty()) {
        return std::nullopt;
    }
    return IR::F32{std::ranges::max_element(candidates, {}, &Candidate::count)->value};
}

/// The products of a sum, at most four of them.
void Terms(const IR::Value& value, boost::container::small_vector<IR::Value, 4>& out, u32 depth) {
    const auto* add = Is(value, IR::Opcode::FPAdd32);
    if (add && depth < 3) {
        Terms(add->Arg(0), out, depth + 1);
        Terms(add->Arg(1), out, depth + 1);
    } else if (out.size() < 4) {
        out.push_back(value);
    }
}

bool EndsInClamp(IR::Inst& inst, u32 depth = 0) {
    return std::ranges::any_of(inst.Uses(), [depth](const IR::Use& use) {
        const auto opcode = use.user->GetOpcode();
        return opcode == IR::Opcode::FPSaturate32 || opcode == IR::Opcode::FPClamp32 ||
               (depth == 0 && opcode == IR::Opcode::FPMul32 && EndsInClamp(*use.user, 1));
    });
}

/// v of "clamp(dot(three constants in a row, v))".
std::optional<std::array<IR::F32, 3>> LitVector(IR::Inst& sum) {
    boost::container::small_vector<IR::Value, 4> terms;
    Terms(IR::Value{&sum}, terms, 0);
    if (terms.size() != 3) {
        return std::nullopt;
    }
    struct Part {
        Constant constant;
        IR::Value value;
    };
    std::array<Part, 3> parts;
    for (u32 i = 0; i < 3; ++i) {
        const auto* mul = Is(terms[i], IR::Opcode::FPMul32);
        if (!mul) {
            return std::nullopt;
        }
        auto constant = AsConstant(mul->Arg(0));
        IR::Value value = mul->Arg(1);
        if (!constant) {
            constant = AsConstant(mul->Arg(1));
            value = mul->Arg(0);
        }
        if (!constant || IsConstant(value)) {
            return std::nullopt;
        }
        parts[i] = {*constant, value};
    }
    std::ranges::sort(parts, {}, [](const Part& part) { return part.constant.index; });
    const auto& [x, y, z] = parts;
    if (y.constant.index != x.constant.index + 1 || z.constant.index != x.constant.index + 2 ||
        x.constant.buffer != y.constant.buffer || x.constant.buffer != z.constant.buffer ||
        x.value == y.value || x.value == z.value || y.value == z.value || !EndsInClamp(sum)) {
        return std::nullopt;
    }
    const bool mirrored = std::ranges::all_of(parts, [](const Part& part) {
        const auto* add = Is(part.value, IR::Opcode::FPAdd32);
        return Is(part.value, IR::Opcode::FPSub32) ||
               (add && (Is(add->Arg(0), IR::Opcode::FPNeg32) || Is(add->Arg(1), IR::Opcode::FPNeg32)));
    });
    if (mirrored) {
        return std::nullopt;
    }
    return std::array{IR::F32{x.value}, IR::F32{y.value}, IR::F32{z.value}};
}

} // namespace

void PhotoMaterialPass(IR::Program& program, const RuntimeInfo& runtime_info) {
    if (program.info.hw_stage != HwStage::Fragment || !runtime_info.hw.fs.photo_material) {
        return;
    }
    std::optional<IR::F32> shine;
    std::optional<std::array<IR::F32, 3>> normal;
    bool highlight = false, ship = false;
    boost::container::small_vector<IR::Inst*, 2> outputs;
    for (IR::Block* const block : program.blocks) {
        for (IR::Inst& inst : block->Instructions()) {
            switch (inst.GetOpcode()) {
            case IR::Opcode::FPMul32:
                if (!highlight && (IsNear(inst.Arg(0), HighlightScale) ||
                                   IsNear(inst.Arg(1), HighlightScale))) {
                    highlight = true;
                    shine = ShineMask(inst);
                }
                break;
            case IR::Opcode::FPMax32:
                ship |= IsNear(inst.Arg(0), AmbientFloor) || IsNear(inst.Arg(1), AmbientFloor);
                break;
            case IR::Opcode::FPAdd32:
                if (!normal) {
                    normal = LitVector(inst);
                }
                break;
            case IR::Opcode::SetAttribute:
                if (inst.Arg(0).Attribute() == IR::Attribute::RenderTarget0 &&
                    inst.Arg(2).U32() == 0) {
                    outputs.push_back(&inst);
                }
                break;
            default:
                break;
            }
        }
    }
    constexpr auto Target = IR::Attribute{u64(IR::Attribute::RenderTarget0) + PhotoMaterial::Output};
    for (IR::Inst* const output : outputs) {
        IR::IREmitter ir{*output->GetParent(), IR::Block::InstructionList::s_iterator_to(*output)};
        const IR::F32 zero = ir.Imm32(0.0f), one = ir.Imm32(1.0f), half = ir.Imm32(0.5f);
        const IR::F32 with_normal = ir.Imm32(ship ? 1.0f : 1.0f / 3.0f);
        IR::F32 kind = ir.Imm32(ship ? 2.0f / 3.0f : 0.0f);
        std::array<IR::F32, 2> folded{zero, zero};
        if (normal) {
            const auto& [x, y, z] = *normal;
            const IR::F32 length{ir.FPAdd(ir.FPAdd(ir.FPAbs(x), ir.FPAbs(y)), ir.FPAbs(z))};
            const IR::F32 scale{ir.FPRecip(ir.FPMax(length, ir.Imm32(1e-6f)))};
            const std::array<IR::F32, 2> flat{IR::F32{ir.FPMul(x, scale)},
                                              IR::F32{ir.FPMul(y, scale)}};
            const IR::U1 below = ir.FPLessThan(z, zero);
            for (u32 i = 0; i < 2; ++i) {
                // The lower half of the ball goes to the corners.
                const IR::F32 rest{ir.FPSub(one, ir.FPAbs(flat[1 - i]))};
                const IR::F32 corner{ir.Select(ir.FPGreaterThanEqual(flat[i], zero), rest,
                                               IR::F32{ir.FPNeg(rest)})};
                const IR::F32 side{ir.Select(below, corner, flat[i])};
                folded[i] = IR::F32{ir.FPAdd(ir.FPMul(side, half), half)};
            }
            // A NaN counts as no normal.
            kind = IR::F32{ir.Select(ir.FPGreaterThan(length, ir.Imm32(0.01f)), with_normal, kind)};
        }
        ir.SetAttribute(Target, folded[0], 0);
        ir.SetAttribute(Target, folded[1], 1);
        // A highlight without a mask of its own shines everywhere.
        const IR::F32 amount =
            shine ? IR::F32{ir.FPSaturate(*shine)} : ir.Imm32(highlight ? 1.0f : 0.0f);
        ir.SetAttribute(Target, amount, 2);
        ir.SetAttribute(Target, kind, 3);
    }
}

} // namespace Shader::Optimization
