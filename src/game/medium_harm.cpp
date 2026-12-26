#include "game/medium_harm.h"

#include <cmath>
#include <vector>

#include "ecs/components.h"
#include "game/body_kind.h"
#include "game/damage.h"
#include "sim/cell_bins.h"
#include "world/material_props.h"
#include "world/medium.h"
#include "world/world.h"

namespace giga::game {

namespace {

void body_cells_harm(const std::uint32_t* harm, const std::uint32_t* level,
                     const vec3& pos, const vec3& half, float& outDose,
                     std::uint8_t& outCh, bool& outGas) {
    outDose = 0.0f;
    outCh = kNoMatDamageChannel;
    outGas = false;
    const int cx0 = cell_coord(pos.x - half.x), cx1 = cell_coord(pos.x + half.x);
    const int cy0 = cell_coord(pos.y - half.y), cy1 = cell_coord(pos.y + half.y);
    const int cz0 = cell_coord(pos.z - half.z), cz1 = cell_coord(pos.z + half.z);
    for (int cz = cz0; cz <= cz1 && cz <= cz0 + 1; ++cz)
        for (int cy = cy0; cy <= cy1 && cy <= cy0 + 1; ++cy)
            for (int cx = cx0; cx <= cx1 && cx <= cx0 + 1; ++cx) {
                const std::size_t ci =
                    macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
                const std::uint32_t h = harm[ci];
                const float dose = medium_harm_dose(h);
                if (dose > outDose) {
                    outDose = dose;
                    outCh = medium_harm_channel(h);
                    outGas = level != nullptr &&
                             (level[ci] >> 16) > (level[ci] & 0xFFFFu);
                }
            }
}

}

void material_damage_step(Registry& reg, NpcPool& pool, const LevelStack& stack, LayerId layer,
                          float dt, ParticleBurstQueue* particles, NoiseField* noise) {
    if (dt <= 0.0f || layer >= stack.size()) return;

    const World& w = stack.layer(layer);
    // Поле рождает подъём этажа и обратный шов ([world/medium.h]); нет поля —
    // нет и материи, ни одна клетка не жжёт.
    const std::uint32_t* harm = medium_harm_data(w);
    const std::uint32_t* level = medium_level_data(w);

    struct BodyHit {
        Entity e;
        float dose;
        std::uint8_t ch;
        bool gas;
    };
    static thread_local std::vector<BodyHit> hits;
    static thread_local std::vector<Entity> clearList;
    hits.clear();
    clearList.clear();

    auto consider = [&](Entity e) {
        if (reg.any_of<Dead, GodMode>(e)) return;
        const Transform& tr = reg.get<const Transform>(e);
        if (tr.layer != layer) return;
        const AABB* box = reg.try_get<const AABB>(e);
        const vec3 half = box ? box->half : vec3{0.4f, 0.4f, 0.9f};
        float dose = 0.0f;
        std::uint8_t ch = kNoMatDamageChannel;
        bool gas = false;
        if (harm != nullptr) body_cells_harm(harm, level, tr.pos, half, dose, ch, gas);
        if (dose > 0.0f && ch < kDamageChannels)
            hits.push_back(BodyHit{e, dose, ch, gas});
        else if (reg.all_of<MatterExposure>(e))
            clearList.push_back(e);
    };
    for (auto e : reg.view<const BodyKind, const Transform>()) consider(e);

    for (Entity e : clearList) reg.remove<MatterExposure>(e);

    // броня — в дробном долге до округления: целый mitigate на импульсе 2 HP резист < 50% не режет вовсе
    constexpr float kPulseDt = 0.25f;
    for (const BodyHit& h : hits) {
        if (!reg.valid(h.e) || reg.all_of<Dead>(h.e)) continue;
        MatterExposure& exp = reg.get_or_emplace<MatterExposure>(h.e);
        exp.channel = h.ch;
        exp.gas = h.gas;
        const DamageChannel ch = static_cast<DamageChannel>(h.ch);
        exp.debt += h.dose * dt *
                    armour_keep(reg, h.e, ch, pool, h.gas ? FormRole::Sense : FormRole::Count);
        exp.elapsed += dt;
        if (exp.debt < 1.0f || (exp.elapsed < kPulseDt && dt < kPulseDt))
            continue;

        float whole = std::floor(exp.debt);
        exp.debt -= whole;
        exp.elapsed = 0.0f;
        if (whole > 32767.0f) whole = 32767.0f;
        const std::int16_t dmg = static_cast<std::int16_t>(whole);
        if (dmg <= 0) continue;

        apply_damage(reg, pool, h.e, dmg, ch, kWorldActor, particles, &w.gravity(),
                     kDmgPremitigated, noise);
    }
}

}
