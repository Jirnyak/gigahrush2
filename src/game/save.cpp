#include "game/save.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <utility>

#include "core/tick.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/anomaly_table.h"
#include "game/body_kind.h"
#include "game/body_mesh_table.h"
#include "game/body_pose.h"
#include "game/brain_table.h"
#include "game/container.h"
#include "game/container_kind.h"
#include "game/embody.h"
#include "game/event_bus.h"
#include "game/floor_gen.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/item_table.h"
#include "game/mob_table.h"
#include "game/npc_ref.h"
#include "game/room.h"
#include "game/craft.h"
#include "game/combat.h"
#include "game/door.h"
#include "game/loot.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "game/program_table.h"
#include "game/verb_table.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "world/floor_awaken.h"
#include "world/material_props.h"
#include "world/materials.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

static_assert(std::endian::native == std::endian::little,
              "строки таблиц идут в файл байтами памяти, а провод — little-endian");

// Структуру с дырами — полями, не через block: паддинг хоста попал бы в файл
class Writer {
public:
    explicit Writer(std::vector<std::uint8_t>& out) : out_(&out) {}

    void u8(const std::uint8_t& v) { out_->push_back(v); }
    void b8(const bool& v) { out_->push_back(v ? 1u : 0u); }
    void u16(const std::uint16_t& v) {
        out_->push_back(static_cast<std::uint8_t>(v & 0xFFu));
        out_->push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    }
    void u32(const std::uint32_t& v) {
        for (int i = 0; i < 4; ++i)
            out_->push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu));
    }
    void u64(const std::uint64_t& v) {
        for (int i = 0; i < 8; ++i)
            out_->push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFu));
    }
    void item(const ItemId& v) { u32(item_bits(v)); }
    void i16(const std::int16_t& v) {
        const std::uint16_t u = static_cast<std::uint16_t>(v);
        u16(u);
    }
    void i32(const std::int32_t& v) {
        const std::uint32_t u = static_cast<std::uint32_t>(v);
        u32(u);
    }
    void i64(const std::int64_t& v) {
        const std::uint64_t u = static_cast<std::uint64_t>(v);
        u64(u);
    }
    // memcpy rather than a cast or a union: the only aliasing-safe way to see a float's
    // bits, and the only one that stays legal without RTTI or any language extension.
    void f32(const float& v) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &v, sizeof(bits));
        u32(bits);
    }
    void block(const void* p, std::size_t k) {
        const std::uint8_t* b = static_cast<const std::uint8_t*>(p);
        out_->insert(out_->end(), b, b + k);
    }

private:
    std::vector<std::uint8_t>* out_;
};

// Bounds-checked in one place — `u8` — so no visitor has to know how long the buffer is.
// Once `ok_` is false every later field reads as zero and the parse is discarded whole.
class Reader {
public:
    Reader(const std::uint8_t* p, std::size_t n) : p_(p), n_(n) {}

    void u8(std::uint8_t& v) {
        if (at_ >= n_) {
            ok_ = false;
            v = 0;
            return;
        }
        v = p_[at_++];
    }
    void b8(bool& v) {
        std::uint8_t b = 0;
        u8(b);
        v = (b != 0);
    }
    void u16(std::uint16_t& v) {
        std::uint8_t a = 0, b = 0;
        u8(a);
        u8(b);
        v = static_cast<std::uint16_t>(static_cast<std::uint32_t>(a) |
                                       (static_cast<std::uint32_t>(b) << 8));
    }
    void u32(std::uint32_t& v) {
        std::uint8_t b[4] = {};
        for (int i = 0; i < 4; ++i) u8(b[i]);
        v = static_cast<std::uint32_t>(b[0]) |
            (static_cast<std::uint32_t>(b[1]) << 8) |
            (static_cast<std::uint32_t>(b[2]) << 16) |
            (static_cast<std::uint32_t>(b[3]) << 24);
    }
    void item(ItemId& v) {
        std::uint32_t b = 0;
        u32(b);
        v = static_cast<ItemId>(b);
    }
    void u64(std::uint64_t& v) {
        std::uint8_t b[8] = {};
        for (int i = 0; i < 8; ++i) u8(b[i]);
        v = 0;
        for (int i = 7; i >= 0; --i)
            v = (v << 8) | static_cast<std::uint64_t>(b[i]);
    }
    void i16(std::int16_t& v) {
        std::uint16_t u = 0;
        u16(u);
        v = static_cast<std::int16_t>(u);
    }
    void i32(std::int32_t& v) {
        std::uint32_t u = 0;
        u32(u);
        v = static_cast<std::int32_t>(u);
    }
    void i64(std::int64_t& v) {
        std::uint64_t u = 0;
        u64(u);
        v = static_cast<std::int64_t>(u);
    }
    void f32(float& v) {
        std::uint32_t bits = 0;
        u32(bits);
        std::memcpy(&v, &bits, sizeof(v));
    }
    void block(void* p, std::size_t k) {
        if (n_ - at_ < k) {
            ok_ = false;
            at_ = n_;
            return;
        }
        std::copy_n(p_ + at_, k, static_cast<std::uint8_t*>(p));
        at_ += k;
    }

    void skip(std::size_t k) {
        if (n_ - at_ < k) {
            ok_ = false;
            at_ = n_;
            return;
        }
        at_ += k;
    }

    bool ok() const { return ok_; }
    std::size_t at() const { return at_; }
    std::uint8_t peek(std::size_t k) const {
        return at_ + k < n_ ? p_[at_ + k] : 0;
    }

private:
    const std::uint8_t* p_;
    std::size_t n_;
    std::size_t at_ = 0;
    bool ok_ = true;
};

template <class Ar, class H>
void visit_header(Ar& ar, H& h) {
    ar.u32(h.magic);
    ar.u32(h.version);
    ar.u32(h.tickHz);
    ar.u32(h.itemCount);
    ar.u32(h.mobKindCount);
    ar.u32(h.itemFingerprint);
    ar.u32(h.mobFingerprint);
    ar.u32(h.containerCount);
    ar.u16(h.ledgerBytes);
    ar.u16(h.runMeta);
    ar.u16(h.needsBytes);
    ar.u16(h.invBytes);
    ar.u32(h.payloadBytes);
    ar.u32(h.payloadCrc);
    ar.u32(h.factCount);
    ar.u32(h.rowFingerprint);
    ar.u32(h.macroBytes);
    ar.u32(h.instanceCount);
    ar.u32(h.desireCount);
    ar.u32(h.journalCount);
}

template <class Ar, class L>
void visit_ledger(Ar& ar, L& led) {
    ar.i32(led.deepestFloor);
}

template <class Ar, class I>
void visit_inventory(Ar& ar, I& inv) {
    for (int i = 0; i < kInvSlots; ++i) {
        ar.item(inv.slots[i].item);
        ar.u16(inv.slots[i].count);
        ar.u16(inv.slots[i].charge);
    }
}

template <class Ar, class O>
void visit_ref(Ar& ar, O& o) {
    std::uint8_t kind = static_cast<std::uint8_t>(o.kind);
    std::uint8_t table = static_cast<std::uint8_t>(o.table);
    ar.u8(kind);
    ar.u8(table);
    if constexpr (!std::is_const_v<O>) {
        o.kind = static_cast<ObjectKind>(kind);
        o.table = static_cast<RowTable>(table);
    }
    ar.i16(o.floor);
    ar.u32(o.id);
}

bool ref_valid(const ObjectRef& o) {
    return o.kind < ObjectKind::Count &&
           (o.kind == ObjectKind::Row ? o.table < RowTable::Count : o.table == RowTable{});
}

bool fact_deed_valid(const Deed& d) {
    return d.verb < kVerbCount && (d.said < kVerbCount || d.said == kVerbNone) &&
           ref_valid(d.object);
}

template <class Ar, class F>
void visit_fact(Ar& ar, F& f) {
    ar.u64(f.tick);
    ar.u32(f.seq);
    ar.u32(f.subject);
    visit_ref(ar, f.what.object);
    ar.u32(f.what.amount);
    ar.u32(f.value);
    ar.u32(f.duration);
    ar.u32(f.cell);
    ar.i16(f.floor);
    ar.u8(f.what.verb);
    ar.u8(f.what.said);
    ar.u8(f.flags);
    ar.u8(f.side);
}

template <class Ar>
void visit_vec3(Ar& ar, vec3& v) {
    ar.f32(v.x);
    ar.f32(v.y);
    ar.f32(v.z);
}

template <class Ar, class R>
void visit_prop_rec(Ar& ar, R& rec) {
    ar.u8(rec.flags);
    if (rec.flags & kPropRecDetached) {
        ar.u32(rec.solid);
    } else {
        ar.u16(rec.propId);
        visit_vec3(ar, rec.pos);
        ar.f32(rec.q.x);
        ar.f32(rec.q.y);
        ar.f32(rec.q.z);
        ar.f32(rec.q.w);
        // SubVoxelAnchor.cx/cy/cz — int в записи движка; провод — байты (макро-
        // координаты 0..127). Reader/Writer обеим сторонам нужен u8-посредник.
        std::uint8_t acx = static_cast<std::uint8_t>(rec.anchor.cx);
        std::uint8_t acy = static_cast<std::uint8_t>(rec.anchor.cy);
        std::uint8_t acz = static_cast<std::uint8_t>(rec.anchor.cz);
        ar.u8(acx);
        ar.u8(acy);
        ar.u8(acz);
        rec.anchor.cx = acx;
        rec.anchor.cy = acy;
        rec.anchor.cz = acz;
        ar.u8(rec.anchor.subX);
        ar.u8(rec.anchor.subY);
        ar.u8(rec.anchor.subZ);
        ar.u8(rec.anchor.face);
    }
    ar.u8(rec.meshFlags);
    ar.u32(rec.doorGroup);
    ar.u16(rec.lightId);
    ar.u16(rec.interactId);
    ar.item(rec.needItem);
    if (rec.flags & kPropRecHasContainer) {
        ar.u8(rec.box.kind);
        visit_inventory(ar, rec.box.inv);
    }
    if (rec.flags & kPropRecLootPending) ar.u32(rec.lootSeed);
    if (rec.flags & kPropRecTerm) {
        ar.u8(rec.channel);
        ar.u16(rec.term);
    }
}

template <class Row>
void put_table(Writer& bw, const std::vector<Row>& rows) {
    bw.u32(static_cast<std::uint32_t>(sizeof(Row)));
    bw.u32(static_cast<std::uint32_t>(rows.size()));
    bw.block(rows.data(), rows.size() * sizeof(Row));
}

template <class Row>
bool get_table(Reader& br, std::size_t& left, std::vector<Row>& rows,
               std::uint32_t cap = kMaxFloorRecords) {
    if (left < 8) return false;
    left -= 8;
    std::uint32_t rowBytes = 0, count = 0;
    br.u32(rowBytes);
    br.u32(count);
    const std::size_t bytes = static_cast<std::size_t>(count) * sizeof(Row);
    if (rowBytes != sizeof(Row) || count > cap || bytes > left) return false;
    left -= bytes;
    rows.resize(count);
    br.block(rows.data(), bytes);
    return br.ok();
}

bool body_state_finite(const BodyState& s) {
    for (const float v : {s.pos.x, s.pos.y, s.pos.z, s.q.x, s.q.y, s.q.z, s.q.w,
                          s.v.x, s.v.y, s.v.z, s.w.x, s.w.y, s.w.z})
        if (!std::isfinite(v)) return false;
    return true;
}

bool form_body_valid(const FormBodyRow& b) {
    for (const float v : {b.scale.W, b.scale.H, b.kg})
        if (!std::isfinite(v) || !(v > 0.0f)) return false;
    for (const float v : {b.colour.x, b.colour.y, b.colour.z})
        if (!std::isfinite(v)) return false;
    return b.form < FormId::Count && b.top < form_def(b.form).count &&
           (b.silhouette < kSilhouetteCount || b.silhouette == kNoSilhouette) &&
           b.hair <= kBodyAtlasLayers;
}

bool solids_valid(const FloorEntityState& ents) {
    for (const FormBodyRow& b : ents.formBodies)
        if (!form_body_valid(b)) return false;
    std::vector<std::uint32_t> segs(ents.formBodies.size(), 0u);
    const auto link_known = [&ents, &segs](const SolidRow& r) {
        if (r.who >= segs.size() || r.charge != 0 || r.term != 0 ||
            r.count >= form_def(ents.formBodies[r.who].form).count)
            return false;
        const std::uint32_t bit = 1u << r.count;
        const bool fresh = (segs[r.who] & bit) == 0u;
        segs[r.who] |= bit;
        return fresh;
    };
    std::size_t propRows = 0;
    for (const SolidRow& r : ents.solids) {
        // who сверяется целиком: PropId шестнадцатибитный, и приведение спрятало бы старшие биты
        const bool known = r.kind == SolidKind::Prop   ? r.who < kPropCount
                           : r.kind == SolidKind::Item ? item_valid(static_cast<ItemId>(r.who))
                           : r.kind == SolidKind::Link ? link_known(r)
                                                       : false;
        if (!known || r.channel >= kDamageChannels || !body_state_finite(r.at) ||
            !ref_valid(r.owner))
            return false;
        if (r.kind == SolidKind::Prop) ++propRows;
    }
    for (std::size_t i = 0; i < segs.size(); ++i)
        if (((segs[i] >> ents.formBodies[i].top) & 1u) == 0u) return false;
    std::vector<bool> worn(ents.formBodies.size(), false);
    for (const CorpseRow& c : ents.corpses) {
        if (c.body >= worn.size() || worn[c.body]) return false;
        worn[c.body] = true;
    }
    std::vector<bool> named(ents.solids.size(), false);
    for (const PropRecord& p : ents.props) {
        const bool term = (p.flags & kPropRecTerm) != 0;
        if (term && (p.term == 0 || p.channel >= kDamageChannels)) return false;
        if (!(p.flags & kPropRecDetached)) continue;
        if (term || p.solid >= ents.solids.size() || named[p.solid] ||
            ents.solids[p.solid].kind != SolidKind::Prop)
            return false;
        named[p.solid] = true;
        --propRows;
    }
    return propRows == 0;
}

std::uint32_t crc32(const std::uint8_t* p, std::size_t n) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= static_cast<std::uint32_t>(p[i]);
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

std::uint32_t fnv1a_cstr(std::uint32_t h, const char* s) {
    if (!s) return h;
    for (const char* p = s;; ++p) {
        h ^= static_cast<std::uint32_t>(static_cast<std::uint8_t>(*p));
        h *= 0x01000193u;
        if (*p == '\0') break;
    }
    return h;
}

std::uint8_t safe_macro_coord(float v) {
    if (!std::isfinite(v)) return 0u;
    if (v < -1048576.0f || v > 1048576.0f) {
        v = std::fmod(v, kWorldExtent);
        if (!std::isfinite(v)) return 0u;
    }
    return static_cast<std::uint8_t>(wrap_macro(static_cast<int>(v / kCellSize)));
}

}

static std::uint32_t item_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kItemCount; ++i) h = fnv1a_cstr(h, kItemIdStrs[i]);
    return h;
}

static std::uint32_t mob_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kMobKindCount; ++i) h = fnv1a_cstr(h, kMobTokens[i]);
    return h;
}

static std::uint32_t look_rows_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (const LookRowDef& r : kLookRows) h = fnv1a_cstr(fnv1a_cstr(h, r.layout), r.name);
    return h;
}

static std::uint32_t row_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kEffectCount; ++i) h = fnv1a_cstr(h, kEffectIds[i]);
    for (std::size_t i = 0; i < kPerkCount; ++i) h = fnv1a_cstr(h, kPerkIds[i]);
    for (std::size_t i = 0; i < kQuestCount; ++i) h = fnv1a_cstr(h, kQuestIds[i]);
    for (std::size_t i = 0; i < kActionCount; ++i) h = fnv1a_cstr(h, kActionIds[i]);
    for (std::size_t i = 0; i < kVerbCount; ++i) h = fnv1a_cstr(h, kVerbIds[i]);
    for (std::size_t i = 0; i < kPersonSlots; ++i) h = fnv1a_cstr(h, slot_name(slot_of_row(i)));
    for (std::size_t i = 0; i < kAnomalyCount; ++i) h = fnv1a_cstr(h, kAnomalies[i].id);
    for (std::size_t i = 0; i < kProgramCount; ++i) h = fnv1a_cstr(h, kProgramIds[i]);
    for (std::size_t i = 0; i < kBrainCount; ++i) h = fnv1a_cstr(h, kBrainIds[i]);
    for (std::uint16_t i = 0; i < kFactionCount; ++i) h = fnv1a_cstr(h, faction_token(i));
    return h ^ look_rows_fingerprint();
}

static std::uint32_t floor_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kMatCount; ++i) h = fnv1a_cstr(h, kMatNames[i]);
    for (std::size_t i = 0; i < kPropCount; ++i) h = fnv1a_cstr(h, kPropIds[i]);
    for (std::size_t i = 0; i < kInteractCount; ++i) h = fnv1a_cstr(h, kInteractIds[i]);
    for (std::size_t i = 0; i < kLightCount; ++i) h = fnv1a_cstr(h, kLightIds[i]);
    for (std::size_t i = 0; i < kContainerKindCount; ++i) h = fnv1a_cstr(h, kContainerDefs[i].id);
    for (std::size_t i = 0; i < kFloorKindCount; ++i) h = fnv1a_cstr(h, kFloorKindNames[i]);
    for (const FormDef& f : kFormTable) {
        h = fnv1a_cstr(h, f.id);
        for (std::uint16_t s = 0; s < f.count; ++s) h = fnv1a_cstr(h, kFormSegs[f.first + s].seg);
    }
    for (const SilhouetteDef& s : kSilhouettes) h = fnv1a_cstr(h, s.id);
    for (const EffectId id : kTimedEffects) h = fnv1a_cstr(h, kEffectIds[id]);
    for (std::size_t i = 0; i < kPerkCount; ++i) h = fnv1a_cstr(h, kPerkIds[i]);
    // набранное тварью считается от тира строки: сменился тир — слепок читался бы ложным ростом
    for (const MobDef& m : kMobTable) h = (h ^ m.tier) * 0x01000193u;
    return h ^ item_table_fingerprint() ^ (mob_table_fingerprint() * 0x01000193u) ^
           look_rows_fingerprint();
}

const char* save_error_text(SaveError e) {
    switch (e) {
        case SaveError::None:              return "ok";
        case SaveError::TooShort:          return "save file is truncated";
        case SaveError::BadMagic:          return "not a gigahrush2 save";
        case SaveError::BadVersion:        return "save is from a different build";
        case SaveError::ItemCountMismatch: return "data/items.csv gained or lost rows";
        case SaveError::MobCountMismatch:  return "data/mobs.csv gained or lost rows";
        case SaveError::ItemTableChanged:  return "data/items.csv row identities moved";
        case SaveError::MobTableChanged:   return "data/mobs.csv row identities moved";
        case SaveError::LayoutMismatch:    return "a saved struct changed size";
        case SaveError::SizeMismatch:      return "save header contradicts its payload";
        case SaveError::BadChecksum:       return "save file is corrupt";
        case SaveError::ModuleChanged:     return "floor module changed since this snapshot";
        case SaveError::RowTableChanged:   return "data/{effects,perks,quests,actions,verbs,anomalies,programs,brains,factions}.csv or assets/models/looks.csv rows changed";
        case SaveError::FloorTableChanged: return "data/{materials,props,interactables,lights,containers,floors,prop_forms,silhouettes,items,mobs,effects,perks}.csv or assets/models/looks.csv rows changed";
        default:                           return "unknown save error";
    }
}

static_assert(sizeof(SaveHeader) == kSaveHeaderWire,
              "SaveHeader happens to have no padding; if that changes, the wire size "
              "stays kSaveHeaderWire and only this assert needs relaxing");
static_assert(kBodyAtlasLayers <= 0xFFu, "номер строки вида едет в записи жителя и трупа одним байтом");
static_assert(kLedgerWire == 4);
static_assert(kInventoryWire == 64 * 8);
static_assert(kFastTravelWire == 32);
// The wire size and the runtime footprint of the unlock set must not drift apart:
// widening kFloorSlots changes the struct and would silently change the format.
static_assert(FastTravelState::wire_bytes() == kFastTravelWire);
static_assert(kFactionWire == 81);
static_assert(kSaveHeaderWire + kSaveFixedWire + kFactionWire ==
              // 72 + 60 + 81
              213 + kCraftingWire);

static_assert(sizeof(Inventory) == 512, "the 8x8 grid is 64 x 8 B ([inventory.h])");

void save_write(const SaveState& st, std::vector<std::uint8_t>& out) {
    std::vector<std::uint8_t> body;
    body.reserve(save_bytes_for(st.macroBlob.size(),
                                st.facts.size(), st.instances.size(),
                                st.desires.size(), st.triggerJournal.size()) -
                 kSaveHeaderWire);
    Writer bw(body);
    bw.u32(st.passport.seed);
    bw.u64(st.passport.tick);
    bw.i32(st.passport.floor);
    bw.u32(st.passport.seat);
    visit_ledger(bw, st.passport.ledger);
    {
        const std::size_t at = body.size();
        body.resize(at + kCraftingWire);
        craft_write(st.craft, body.data() + at);
    }
    bw.u32(st.kills);
    for (std::size_t i = 0; i < kFastTravelWire; ++i) bw.u8(st.fastTravel.raw()[i]);
    body.insert(body.end(), st.macroBlob.begin(), st.macroBlob.end());
    for (std::size_t i = 0; i < kFactionWire; ++i)
        bw.u8(static_cast<std::uint8_t>(st.factions.v[i]));
    for (const Fact& f : st.facts) visit_fact(bw, f);
    for (const ItemInstance& r : st.instances) {
        bw.u16(r.row);
        visit_ref(bw, r.bound);
    }
    for (const Desire& d : st.desires) {
        bw.u64(d.since);
        visit_ref(bw, d.customer);
        bw.u32(d.executor);
        visit_ref(bw, d.what.object);
        bw.u32(d.what.amount);
        bw.u8(d.what.verb);
        bw.u8(d.quest);
        bw.u32(d.debt);
    }
    // Журнал повторов триггеров — последняя секция payload: читается с конца,
    // ничто в середине layout не съезжает (В1: вторая правда в сейве).
    for (const TriggerJournalEntry& e : st.triggerJournal) {
        bw.u32(e.rowId);
        bw.u64(e.lastTick);
    }

    SaveHeader h{};
    h.magic = kSaveMagic;
    h.version = kSaveVersion;
    h.tickHz = static_cast<std::uint32_t>(kSimHz);
    h.itemCount = static_cast<std::uint32_t>(kItemCount);
    h.mobKindCount = static_cast<std::uint32_t>(kMobKindCount);
    h.itemFingerprint = item_table_fingerprint();
    h.mobFingerprint = mob_table_fingerprint();
    h.rowFingerprint = row_table_fingerprint();
    h.containerCount = 0;
    h.factCount = static_cast<std::uint32_t>(st.facts.size());
    h.macroBytes = static_cast<std::uint32_t>(st.macroBlob.size());
    h.instanceCount = static_cast<std::uint32_t>(st.instances.size());
    h.desireCount = static_cast<std::uint32_t>(st.desires.size());
    h.journalCount = static_cast<std::uint32_t>(st.triggerJournal.size());
    h.ledgerBytes = static_cast<std::uint16_t>(sizeof(RunLedger));
    h.runMeta = pack_run_meta_u16(st.passport.ledger);
    h.needsBytes = static_cast<std::uint16_t>(sizeof(Needs));
    h.invBytes = static_cast<std::uint16_t>(sizeof(Inventory));
    h.payloadBytes = static_cast<std::uint32_t>(body.size());
    h.payloadCrc = crc32(body.data(), body.size());

    out.clear();
    out.reserve(kSaveHeaderWire + body.size());
    Writer hw(out);
    visit_header(hw, h);
    out.insert(out.end(), body.begin(), body.end());
}

bool save_read(const std::uint8_t* bytes, std::size_t n, SaveState& st, SaveError* err,
               SaveHeader* hdrOut) {
    if (err) *err = SaveError::None;
    auto fail = [err](SaveError e) {
        if (err) *err = e;
        return false;
    };

    if (!bytes || n < kSaveHeaderWire) return fail(SaveError::TooShort);

    SaveHeader h{};
    Reader hr(bytes, kSaveHeaderWire);
    visit_header(hr, h);
    if (!hr.ok()) return fail(SaveError::TooShort);
    if (hdrOut) *hdrOut = h;

    if (h.magic != kSaveMagic) return fail(SaveError::BadMagic);
    if (h.version != kSaveVersion) return fail(SaveError::BadVersion);
    if (h.itemCount != static_cast<std::uint32_t>(kItemCount))
        return fail(SaveError::ItemCountMismatch);
    if (h.mobKindCount != static_cast<std::uint32_t>(kMobKindCount))
        return fail(SaveError::MobCountMismatch);
    if (h.itemFingerprint != item_table_fingerprint())
        return fail(SaveError::ItemTableChanged);
    if (h.mobFingerprint != mob_table_fingerprint())
        return fail(SaveError::MobTableChanged);
    if (h.rowFingerprint != row_table_fingerprint())
        return fail(SaveError::RowTableChanged);

    if (static_cast<std::size_t>(h.ledgerBytes) != sizeof(RunLedger) ||
        static_cast<std::size_t>(h.needsBytes) != sizeof(Needs) ||
        static_cast<std::size_t>(h.invBytes) != sizeof(Inventory))
        return fail(SaveError::LayoutMismatch);

    if (h.containerCount != 0) return fail(SaveError::SizeMismatch);
    if (h.macroBytes > kMaxMacroBytes) return fail(SaveError::SizeMismatch);
    if (h.factCount > Chronicle::kCapacity + Chronicle::kPlanCapacity)
        return fail(SaveError::SizeMismatch);
    if (h.instanceCount > kItemInstanceCap) return fail(SaveError::SizeMismatch);
    if (h.desireCount > kDesireCap) return fail(SaveError::SizeMismatch);
    if (h.journalCount > kTriggerJournalMax) return fail(SaveError::SizeMismatch);

    const std::size_t journalWire =
        static_cast<std::size_t>(h.journalCount) * (4 + 8);
    const std::size_t baseFixed =
        kSaveFixedWire + kFactionWire +
        static_cast<std::size_t>(h.macroBytes) +
        static_cast<std::size_t>(h.factCount) * kFactWire +
        static_cast<std::size_t>(h.instanceCount) * kItemInstanceWire +
        static_cast<std::size_t>(h.desireCount) * kDesireWire;
    if (static_cast<std::size_t>(h.payloadBytes) !=
        baseFixed + journalWire)
        return fail(SaveError::SizeMismatch);
    if (n - kSaveHeaderWire < static_cast<std::size_t>(h.payloadBytes))
        return fail(SaveError::TooShort);
    if (n - kSaveHeaderWire != static_cast<std::size_t>(h.payloadBytes))
        return fail(SaveError::SizeMismatch);
    if (crc32(bytes + kSaveHeaderWire, h.payloadBytes) != h.payloadCrc)
        return fail(SaveError::BadChecksum);

    SaveState tmp;
    // Журнал — с конца payload (последняя секция при записи)
    tmp.triggerJournal.resize(h.journalCount);
    {
        const std::uint8_t* jp = bytes + kSaveHeaderWire +
                                 static_cast<std::size_t>(h.payloadBytes) -
                                 journalWire;
        for (std::uint32_t j = 0; j < h.journalCount; ++j) {
            tmp.triggerJournal[j].rowId = static_cast<std::uint32_t>(
                jp[0] | (jp[1] << 8) | (jp[2] << 16) | (static_cast<std::uint32_t>(jp[3]) << 24));
            std::uint64_t tick = 0;
            for (int k = 7; k >= 0; --k)
                tick = (tick << 8) | jp[4 + k];
            tmp.triggerJournal[j].lastTick = tick;
            tmp.triggerJournal[j].pad_ = 0;
            jp += 4 + 8;
        }
    }
    Reader r(bytes + kSaveHeaderWire, baseFixed);
    r.u32(tmp.passport.seed);
    r.u64(tmp.passport.tick);
    r.i32(tmp.passport.floor);
    r.u32(tmp.passport.seat);
    visit_ledger(r, tmp.passport.ledger);
    if (!unpack_run_meta_u16(tmp.passport.ledger, h.runMeta))
        return fail(SaveError::LayoutMismatch);
    {
        const std::size_t pos = r.at();
        if (baseFixed < pos + kCraftingWire) return fail(SaveError::TooShort);
        if (!craft_read(bytes + kSaveHeaderWire + pos, kCraftingWire, tmp.craft))
            return fail(SaveError::TooShort);
        r.skip(kCraftingWire);
    }
    r.u32(tmp.kills);
    for (std::size_t i = 0; i < kFastTravelWire; ++i) r.u8(tmp.fastTravel.raw()[i]);
    {
        const std::uint8_t* macro = bytes + kSaveHeaderWire + r.at();
        r.skip(static_cast<std::size_t>(h.macroBytes));
        if (!r.ok()) return fail(SaveError::TooShort);
        tmp.macroBlob.assign(macro, macro + h.macroBytes);
        for (std::size_t i = 0; i < kFactionWire; ++i) {
            std::uint8_t b = 0;
            r.u8(b);
            tmp.factions.v[i] = static_cast<std::int8_t>(b);
        }
    }
    tmp.facts.resize(h.factCount);
    for (std::uint32_t i = 0; i < h.factCount; ++i) {
        visit_fact(r, tmp.facts[i]);
        if (!fact_deed_valid(tmp.facts[i].what)) {
            std::fprintf(stderr,
                         "[save] fact %u has invalid verb %u (max %zu) or object (kind=%u table=%u)\n",
                         i, static_cast<unsigned>(tmp.facts[i].what.verb), kVerbCount,
                         static_cast<unsigned>(tmp.facts[i].what.object.kind),
                         static_cast<unsigned>(tmp.facts[i].what.object.table));
            return fail(SaveError::SizeMismatch);
        }
    }
    tmp.instances.resize(h.instanceCount);
    for (ItemInstance& row : tmp.instances) {
        r.u16(row.row);
        visit_ref(r, row.bound);
        if (!ref_valid(row.bound) || row.row == 0 || row.row > h.itemCount) {
            std::fprintf(stderr,
                         "[save] invalid item instance (kind=%u table=%u row=%u)\n",
                         static_cast<unsigned>(row.bound.kind),
                         static_cast<unsigned>(row.bound.table),
                         static_cast<unsigned>(row.row));
            return fail(SaveError::SizeMismatch);
        }
    }
    tmp.desires.reserve(h.desireCount);
    for (std::uint32_t di = 0; di < h.desireCount; ++di) {
        Desire d{};
        r.u64(d.since);
        visit_ref(r, d.customer);
        r.u32(d.executor);
        visit_ref(r, d.what.object);
        r.u32(d.what.amount);
        r.u8(d.what.verb);
        r.u8(d.quest);
        r.u32(d.debt);
        if (d.customer.kind != ObjectKind::Record || !ref_valid(d.customer) ||
            d.what.verb >= kVerbCount || !ref_valid(d.what.object) ||
            !item_valid(item_of(d.what.object)) || d.quest >= kQuestCount) {
            std::fprintf(stderr,
                         "[save] invalid desire (customer kind=%u; object kind=%u table=%u "
                         "row=%u; verb=%u quest=%u)\n",
                         static_cast<unsigned>(d.customer.kind),
                         static_cast<unsigned>(d.what.object.kind),
                         static_cast<unsigned>(d.what.object.table),
                         static_cast<unsigned>(d.what.object.id),
                         static_cast<unsigned>(d.what.verb),
                         static_cast<unsigned>(d.quest));
            return fail(SaveError::SizeMismatch);
        }
        tmp.desires.push_back(d);
    }
    if (!r.ok()) return fail(SaveError::TooShort);
    if (r.at() != baseFixed)
        return fail(SaveError::SizeMismatch);

    st = std::move(tmp);
    return true;
}

static void spawn_body_rows(Registry& reg, LayerId layer, const FloorEntityState& ents) {
    std::vector<std::array<const BodyState*, kMaxFormSegs>> at(ents.formBodies.size());
    for (const SolidRow& row : ents.solids)
        if (row.kind == SolidKind::Link) at[row.who][row.count] = &row.at;
    std::vector<Entity> tops;
    tops.reserve(at.size());
    for (std::size_t i = 0; i < at.size(); ++i)
        tops.push_back(spawn_form_segments(reg, layer, ents.formBodies[i], at[i]));
    for (const CorpseRow& row : ents.corpses) {
        const Entity e = tops[row.body];
        if (e == entt::null) continue;
        reg.emplace<Corpse>(e);
        reg.emplace<Container>(e, Container{row.inv});
        reg.emplace<Interactable>(e, Interactable{Interactable::Kind::Corpse});
    }
}

static void term_fold(const Registry& reg, Entity e, std::uint64_t tick,
                      std::uint16_t& term, std::uint8_t& channel) {
    const ChargeArmed* arm = reg.try_get<const ChargeArmed>(e);
    if (arm == nullptr) return;
    const std::uint64_t left = arm->atTick > tick ? arm->atTick - tick : 0u;
    term = static_cast<std::uint16_t>(std::min<std::uint64_t>(left, 0xFFFEu) + 1u);
    channel = arm->channel;
}

static void term_raise(Registry& reg, Entity e, std::uint64_t tick, std::uint16_t term,
                       std::uint8_t channel) {
    if (term != 0) reg.emplace<ChargeArmed>(e, ChargeArmed{tick + term - 1u, entt::null, channel});
}

static SolidRow solid_row(const Registry& reg, Entity e, const Transform& t, SolidKind kind,
                          std::uint32_t who, std::uint64_t tick) {
    SolidRow row;
    row.at.pos = t.pos;
    row.at.q = t.q;
    if (const Velocity* v = reg.try_get<const Velocity>(e)) row.at.v = v->v;
    if (const RigidBody* rb = reg.try_get<const RigidBody>(e)) row.at.w = rb->w;
    row.who = who;
    row.kind = kind;
    term_fold(reg, e, tick, row.term, row.channel);
    return row;
}

static void gather_form_bodies(const Registry& reg, LayerId layer, FloorEntityState& out,
                               std::uint64_t tick) {
    struct Piece {
        Entity chain;
        std::uint8_t seg;
        Entity e;
    };
    std::vector<Piece> pieces;
    for (auto [e, bs, rb, t] : reg.view<const BodySegment, const RigidBody, const Transform>().each())
        if (t.layer == layer) pieces.push_back(Piece{chain_top(e, rb), bs.seg, e});
    std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) {
        return a.chain != b.chain ? a.chain < b.chain : a.seg < b.seg;
    });
    for (std::size_t from = 0, to = 0; from < pieces.size(); from = to) {
        while (to < pieces.size() && pieces[to].chain == pieces[from].chain) ++to;
        Entity top = pieces[from].e;
        const std::uint32_t body = static_cast<std::uint32_t>(out.formBodies.size());
        for (std::size_t i = from; i < to; ++i) {
            const Entity e = pieces[i].e;
            if (reg.all_of<Corpse>(e)) top = e;
            SolidRow link = solid_row(reg, e, reg.get<const Transform>(e), SolidKind::Link, body, tick);
            link.count = pieces[i].seg;
            out.solids.push_back(link);
        }
        const BodySegment& bs = reg.get<const BodySegment>(top);
        FormBodyRow row;
        row.scale = bs.scale;
        row.kg = bs.kg;
        row.form = bs.form;
        row.top = bs.seg;
        if (const Renderable* rr = reg.try_get<const Renderable>(top)) row.colour = rr->color;
        if (const Appearance* ap = reg.try_get<const Appearance>(top)) {
            row.lookSeed = ap->seed;
            row.silhouette = ap->silhouette;
            row.sex = ap->sex;
            row.age = ap->age;
            row.faction = ap->faction;
            row.hair = static_cast<std::uint8_t>(ap->hairLayer);
        }
        out.formBodies.push_back(row);
        if (!reg.all_of<Corpse>(top)) continue;
        CorpseRow bag;
        bag.body = body;
        if (const Container* box = reg.try_get<const Container>(top)) bag.inv = box->inv;
        out.corpses.push_back(bag);
    }
}

static void gather_floor_entities(Registry& reg, LayerId layer, FloorEntityState& out,
                                  const FloorRooms* rooms, bool bodies, std::uint64_t tick) {
    out = FloorEntityState{};
    out.bodies = bodies;
    if (bodies) {
        for (auto e : reg.view<const OwnSheet, const BodyKind, const Transform>()) {
            const Transform& t = reg.get<const Transform>(e);
            if (t.layer != layer || reg.any_of<Dead, Corpse>(e)) continue;
            const OwnSheet& m = reg.get<const OwnSheet>(e);
            const EffectSlots* terms = reg.try_get<const EffectSlots>(e);
            out.mobs.push_back(MobBodyRecord{reg.get<const BodyKind>(e).row, m.hp, t.pos, m.rpg,
                                             terms != nullptr ? *terms : EffectSlots{}});
        }
        for (auto e : reg.view<const NpcRef, const Transform>()) {
            const Transform& t = reg.get<const Transform>(e);
            if (t.layer != layer || reg.any_of<Dead, Corpse>(e)) continue;
            const NpcRef& r = reg.get<const NpcRef>(e);
            const Look* look = reg.try_get<const Look>(e);
            out.residents.push_back(ResidentBodyRecord{
                npc_handle(r.id, r.gen), t.pos, look != nullptr ? look->dir : vec3{}});
        }
        const auto byBytes = [](const auto& a, const auto& b) {
            return std::memcmp(&a, &b, sizeof(a)) < 0;
        };
        std::sort(out.mobs.begin(), out.mobs.end(), byBytes);
        std::sort(out.residents.begin(), out.residents.end(), byBytes);
    }
    for (auto e : reg.view<const PropOf, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        // труп — своя секция
        if (reg.all_of<Corpse>(e)) continue;
        if (reg.all_of<Pickup>(e)) continue;
        if (reg.all_of<CabinFixture>(e)) continue;
        PropRecord rec;
        const std::uint16_t pid = static_cast<std::uint16_t>(reg.get<const PropOf>(e).id);
        if (!reg.all_of<StaticPropTag>(e)) {
            rec.flags |= kPropRecDetached;
            rec.solid = static_cast<std::uint32_t>(out.solids.size());
            out.solids.push_back(solid_row(reg, e, t, SolidKind::Prop, pid, tick));
        } else {
            rec.propId = pid;
            rec.pos = t.pos;
            rec.q = t.q;
            if (const SubVoxelAnchor* a = reg.try_get<const SubVoxelAnchor>(e)) rec.anchor = *a;
            term_fold(reg, e, tick, rec.term, rec.channel);
            if (rec.term != 0) rec.flags |= kPropRecTerm;
        }
        if (const PropMesh* pm = reg.try_get<const PropMesh>(e)) rec.meshFlags = pm->flags;
        if (const Interactable* ia = reg.try_get<const Interactable>(e)) {
            if (!ia->active) rec.flags |= kPropRecInactive;
            rec.doorGroup = ia->group;
            const InteractId iid = interact_valid(ia->row)
                                       ? ia->row
                                       : interact_id_by_kind(ia->kind);
            if (interact_valid(iid))
                rec.interactId = static_cast<std::uint16_t>(iid);
        }
        if (const Container* box = reg.try_get<const Container>(e)) {
            rec.flags |= kPropRecHasContainer;
            rec.box = *box;
        }
        if (const LootPending* want = reg.try_get<const LootPending>(e)) {
            rec.flags |= kPropRecLootPending;
            rec.lootSeed = want->seed;
        }
        rec.needItem = need_item_of(reg, e);
        if (const PropLight* pl = reg.try_get<const PropLight>(e))
            rec.lightId = pl->lightId;
        out.props.push_back(rec);
    }
    gather_form_bodies(reg, layer, out, tick);
    for (auto e : reg.view<const Pickup, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        const Pickup& p = reg.get<const Pickup>(e);
        SolidRow row = solid_row(reg, e, t, SolidKind::Item, item_bits(p.item), tick);
        row.count = p.count;
        row.charge = p.charge;
        if (const Owner* named = reg.try_get<const Owner>(e)) row.owner = named->who;
        out.solids.push_back(row);
    }
    if (rooms != nullptr) {
        const std::size_t nRooms = rooms->records.size();
        for (std::size_t i = 0; i < nRooms; ++i) {
            const auto& rec = rooms->records[i];
            const std::uint16_t baseOwner =
                (i < rooms->features.size()) ? rooms->features[i].baseOwner : 0u;
            if (rec.owner != baseOwner) {
                RoomDelta d{};
                d.roomId = static_cast<std::uint16_t>(i + 1);
                d.owner = rec.owner;
                out.roomDeltas.push_back(d);
            }
        }
    }
}

static std::size_t spawn_prop_records(Registry& reg, const World& world, LayerId layer,
                                      const FloorEntityState& ents, EventBus& bus,
                                      std::uint64_t tick) {
    std::size_t made = 0;
    for (std::size_t i = 0; i < ents.props.size(); ++i) {
        const PropRecord& rec = ents.props[i];
        const SolidRow* body =
            (rec.flags & kPropRecDetached) ? &ents.solids[rec.solid] : nullptr;
        const PropId pid = static_cast<PropId>(body != nullptr ? body->who : rec.propId);
        // Судьбу якоря решает проба ниже, потеря вещи молчанием запрещена
        const Entity e = body != nullptr
                             ? spawn_prop_body(reg, layer, body->at, pid, 0.0f)
                             : put_prop(reg, layer, pid, rec.anchor, rec.pos, rec.q);
        if (e == entt::null) {
            std::fprintf(stderr,
                         "[save] spawn_prop_records[%zu]: failed to spawn propId %u\n",
                         i, static_cast<unsigned>(pid));
            continue;
        }
        term_raise(reg, e, tick, body != nullptr ? body->term : rec.term,
                   body != nullptr ? body->channel : rec.channel);
        if (rec.interactId != kNoInteractId)
            attach_prop_interact(reg, e, static_cast<InteractId>(rec.interactId),
                                 rec.doorGroup);
        if (rec.needItem != kInvalidItem)
            reg.emplace_or_replace<NeedItem>(e, NeedItem{rec.needItem});
        if (rec.lightId != kNoLightId)
            attach_prop_light(reg, e, static_cast<LightId>(rec.lightId));
        // attach_prop_light вклеил мерцание из таблицы, но запись хранит точное поле
        if (PropMesh* pm = reg.try_get<PropMesh>(e)) pm->flags = rec.meshFlags;
        if (rec.flags & kPropRecInactive)
            if (Interactable* ia = reg.try_get<Interactable>(e))
                ia->active = false;
        if (rec.flags & kPropRecHasContainer)
            reg.emplace_or_replace<Container>(e, rec.box);
        if (rec.flags & kPropRecLootPending) loot_request(reg, e, rec.lootSeed);
        ++made;
        if (body == nullptr && !anchor_alive(world, rec.anchor)) prop_detach(reg, world, e, bus);
    }
    return made;
}

static std::size_t spawn_item_rows(Registry& reg, LayerId layer,
                                   std::span<const SolidRow> rows, std::uint64_t tick) {
    std::size_t made = 0;
    for (const SolidRow& row : rows) {
        if (row.kind != SolidKind::Item) continue;
        const Entity e = spawn_pickup(reg, layer, row.at, static_cast<ItemId>(row.who),
                                      row.count, row.charge, row.owner);
        if (e == entt::null) continue;
        term_raise(reg, e, tick, row.term, row.channel);
        ++made;
    }
    return made;
}

static void restore_room_deltas(FloorRooms& rooms, std::span<const RoomDelta> deltas) {
    for (const RoomDelta& d : deltas) {
        if (d.roomId == kNoRoom || d.roomId > rooms.records.size()) {
            std::fprintf(stderr,
                         "[save] restore_room_deltas: roomId %u out of range (max %zu) — skipped\n",
                         static_cast<unsigned>(d.roomId), rooms.records.size());
            continue;
        }
        RoomRecord& rec = rooms.records[d.roomId - 1];
        rec.owner = d.owner;
    }
}

void floor_things_raise(Registry& reg, const World& world, LayerId layer,
                        int floorNumber, const FloorEntityState& ents,
                        FloorRooms& rooms, EventBus& bus, std::uint64_t tick) {
    const std::size_t np = spawn_prop_records(reg, world, layer, ents, bus, tick);
    spawn_body_rows(reg, layer, ents);
    const std::size_t ni = spawn_item_rows(reg, layer, ents.solids, tick);
    restore_room_deltas(rooms, ents.roomDeltas);
    std::size_t moving = 0;
    for (const SolidRow& r : ents.solids)
        if (dot(r.at.v, r.at.v) > 0.0f || dot(r.at.w, r.at.w) > 0.0f) ++moving;
    std::fprintf(stderr,
                 "[persist] этаж %d, вещи встали из записи: %zu props, %zu bodies, %zu corpses, "
                 "%zu pickups, %zu room deltas; твёрдых тел %zu, в движении %zu\n",
                 floorNumber, np, ents.formBodies.size(), ents.corpses.size(), ni,
                 ents.roomDeltas.size(), ents.solids.size(), moving);
    if (!ents.bodies) return;
    bus.deeds_load(ents.deeds.data(), static_cast<std::uint32_t>(ents.deeds.size()),
                   ents.deedsUnread);
    std::fprintf(stderr, "[persist] этаж %d, окно деяний из слепка: %zu, не прочитано %u\n",
                 floorNumber, ents.deeds.size(), ents.deedsUnread);
}

void floor_things_by_seed(const World& world, const FloorRooms& rooms, FloorKind kind,
                          LayerId layer, int floorNumber, unsigned seed,
                          FloorEntityState& out) {
    Registry own;
    (void)floor_place_content(
        FloorPlaceCtx{own, world, rooms, kind, layer, floorNumber, seed, 0u});
    gather_floor_entities(own, layer, out, nullptr, false, 0u);
}

static_assert(kMaxLoadHops >= kFloorSlots,
              "kMaxLoadHops is FloorRegistry::kFloorSlots; keep them together");
static_assert(kEmbodyCellSize == kCellSize,
              "embody and placement must agree on the size of a macro cell");

void macro_cell_of(const vec3& pos, std::uint8_t& cx, std::uint8_t& cy,
                   std::uint8_t& cz) {
    cx = safe_macro_coord(pos.x);
    cy = safe_macro_coord(pos.y);
    cz = safe_macro_coord(pos.z);
}

vec3 macro_cell_centre(std::uint8_t cx, std::uint8_t cy, std::uint8_t cz) {
    return vec3{(static_cast<float>(cx) + 0.5f) * kCellSize,
                (static_cast<float>(cy) + 0.5f) * kCellSize,
                (static_cast<float>(cz) + 0.5f) * kCellSize};
}

namespace {

vec3 half_extents_of(Registry& reg, Entity e) {
    if (const AABB* b = reg.try_get<const AABB>(e)) return b->half;
    return vec3{0.4f, 0.4f, 0.4f};
}

// Does a body of `half` fit standing in this cell, and is there a floor under it?
// Coordinates are raw (possibly out of range) cell indices; both axes wrap.
void probe_cell(const World& world, const vec3& half, int cx, int cy, int cz,
                bool& fits, bool& supported) {
    const vec3 c = macro_cell_centre(static_cast<std::uint8_t>(wrap_macro(cx)),
                                     static_cast<std::uint8_t>(wrap_macro(cy)),
                                     static_cast<std::uint8_t>(wrap_macro(cz)));
    const StandProbe p = stand_probe(world, c, half);
    fits = p.fits;
    supported = p.supported;
}

}

static PlacedCell find_standable_cell(const World& world, const vec3& half, std::uint8_t cx,
                               std::uint8_t cy, std::uint8_t cz, int radius) {
    PlacedCell out;
    out.cx = cx;
    out.cy = cy;
    out.cz = cz;

    bool fits = false, supported = false;
    probe_cell(world, half, cx, cy, cz, fits, supported);
    if (fits) {
        out.ok = true;
        out.supported = supported;
        return out;
    }
    if (radius < 1) return out;
    if (radius > kPlaceRadiusMax) radius = kPlaceRadiusMax;

    // Опорная корзина выигрывает, но клетка без пола — не отказ: тело над шахтой упадёт и встанет
    struct Best {
        int ring = 0;
        int adz = 0;
        int planar = 0;
        std::uint8_t cx = 0;
        std::uint8_t cy = 0;
        std::uint8_t cz = 0;
        bool have = false;
    };
    Best best[2];
    // Строго лучше: ничья остаётся первому найденному — две загрузки ставят тело одинаково
    auto improves = [](const Best& b, int ring, int adz, int planar) {
        if (!b.have) return true;
        if (ring != b.ring) return ring < b.ring;
        if (adz != b.adz) return adz < b.adz;
        return planar < b.planar;
    };

    const GravityFrame gf = steer_frame_of(&world.gravity());
    for (int dz = -radius; dz <= radius; ++dz) {
        const int adz = dz < 0 ? -dz : dz;
        for (int dy = -radius; dy <= radius; ++dy) {
            const int ady = dy < 0 ? -dy : dy;
            for (int dx = -radius; dx <= radius; ++dx) {
                const int adx = dx < 0 ? -dx : dx;
                int ring = adx > ady ? adx : ady;
                if (adz > ring) ring = adz;
                if (ring == 0) continue;
                const int absD[3] = {adx, ady, adz};
                const int along = absD[gf.axis];
                const int planar =
                    absD[gf.tanA] * absD[gf.tanA] + absD[gf.tanB] * absD[gf.tanB];
                const bool couldSup = improves(best[0], ring, along, planar);
                const bool couldFree = improves(best[1], ring, along, planar);
                if (!couldSup && !couldFree) continue;
                probe_cell(world, half, cx + dx, cy + dy, cz + dz, fits, supported);
                if (!fits) continue;
                if (!(supported ? couldSup : couldFree)) continue;
                Best& b = best[supported ? 0 : 1];
                b.ring = ring;
                b.adz = along;
                b.planar = planar;
                b.cx = static_cast<std::uint8_t>(wrap_macro(cx + dx));
                b.cy = static_cast<std::uint8_t>(wrap_macro(cy + dy));
                b.cz = static_cast<std::uint8_t>(wrap_macro(cz + dz));
                b.have = true;
            }
        }
    }

    const Best& pick = best[0].have ? best[0] : best[1];
    if (!pick.have) return out;
    out.cx = pick.cx;
    out.cy = pick.cy;
    out.cz = pick.cz;
    out.rings = static_cast<std::uint8_t>(pick.ring);
    out.ok = true;
    out.moved = true;
    out.supported = best[0].have;
    return out;
}

PlacedCell place_body_at_cell(Registry& reg, const World& world, Entity body,
                              std::uint8_t cx, std::uint8_t cy, std::uint8_t cz,
                              int radius) {
    PlacedCell out;
    out.cx = cx;
    out.cy = cy;
    out.cz = cz;
    Transform* tr = reg.try_get<Transform>(body);
    if (!tr) return out;

    out = find_standable_cell(world, half_extents_of(reg, body), cx, cy, cz, radius);
    if (!out.ok) {
        std::fprintf(stderr,
                     "[place] REFUSE body req=(%u,%u,%u) r=%d (no standable cell)\n",
                     static_cast<unsigned>(cx), static_cast<unsigned>(cy),
                     static_cast<unsigned>(cz), radius);
        return out;
    }
    if (out.moved) {
        std::fprintf(stderr,
                     "[place] MOVE body (%u,%u,%u)->(%u,%u,%u) rings=%u supp=%d\n",
                     static_cast<unsigned>(cx), static_cast<unsigned>(cy),
                     static_cast<unsigned>(cz), static_cast<unsigned>(out.cx),
                     static_cast<unsigned>(out.cy), static_cast<unsigned>(out.cz),
                     static_cast<unsigned>(out.rings), out.supported ? 1 : 0);
    }

    tr->pos = macro_cell_centre(out.cx, out.cy, out.cz);
    if (Velocity* v = reg.try_get<Velocity>(body)) v->v = vec3{0.0f, 0.0f, 0.0f};
    return out;
}

PlacedCell place_body_safely(Registry& reg, const World& world, Entity body,
                             int radius) {
    PlacedCell out;
    const Transform* tr = reg.try_get<const Transform>(body);
    if (!tr) return out;
    std::uint8_t cx = 0, cy = 0, cz = 0;
    macro_cell_of(tr->pos, cx, cy, cz);
    return place_body_at_cell(reg, world, body, cx, cy, cz, radius);
}

PlacedCell place_body_at(Registry& reg, const World& world, Entity body, const vec3& pos,
                         int radius) {
    PlacedCell out;
    Transform* tr = reg.try_get<Transform>(body);
    if (!tr) return out;
    tr->pos = wrap_pos(pos, kWorldExtent);
    if (aabb_overlaps_solid(world, tr->pos, half_extents_of(reg, body)))
        return place_body_safely(reg, world, body, radius);
    macro_cell_of(tr->pos, out.cx, out.cy, out.cz);
    out.ok = true;
    if (Velocity* v = reg.try_get<Velocity>(body)) v->v = vec3{0.0f, 0.0f, 0.0f};
    return out;
}

BodiesPlaced place_bodies_safely(Registry& reg, const World& world, LayerId layer) {
    BodiesPlaced out;
    for (auto e : reg.view<Transform, const AABB, const BodyPlan>(
             entt::exclude<RigidBody, NoClip>)) {
        Transform& tr = reg.get<Transform>(e);
        const vec3 half = reg.get<const AABB>(e).half;
        if (tr.layer != layer || !aabb_overlaps_solid(world, tr.pos, half)) continue;
        ++out.inSolid;
        const vec3 g = world.gravity().at(tr.pos);
        const float g2 = dot(g, g);
        const vec3 up = g2 > 1e-8f ? g * (-1.0f / std::sqrt(g2)) : vec3{0.0f, 0.0f, 1.0f};
        vec3 exit;
        if (solid_exit(world, tr.pos, half, up, exit)) {
            tr.pos = wrap_pos(exit, kWorldExtent);
            ++out.slid;
        } else if (place_body_safely(reg, world, e).ok) {
            ++out.placed;
        }
    }
    return out;
}

namespace {

constexpr std::uint8_t kSnapModeFull = 0u;
constexpr std::uint8_t kSnapModeDelta = 1u;

constexpr std::uint8_t kDeltaTypeBit = 1u << 0;
constexpr std::uint8_t kDeltaMaskShift = 1u;
constexpr std::uint8_t kDeltaPageShift = 3u;
constexpr std::uint8_t kDeltaMaskField = 3u << kDeltaMaskShift;
constexpr std::uint8_t kDeltaPageField = 3u << kDeltaPageShift;
constexpr std::uint8_t kDeltaValidBits =
    kDeltaTypeBit | kDeltaMaskField | kDeltaPageField;

constexpr std::uint8_t kDeltaMaskSame = 0u;
constexpr std::uint8_t kDeltaMaskEmpty = 1u;
constexpr std::uint8_t kDeltaMaskFull = 2u;
constexpr std::uint8_t kDeltaMaskMixed = 3u;

constexpr std::uint8_t kDeltaPageSame = 0u;
constexpr std::uint8_t kDeltaPageDrop = 1u;
constexpr std::uint8_t kDeltaPageSet = 2u;

bool mask_eq(const SubMask& a, const SubMask& b) {
    for (std::size_t k = 0; k < kSubMaskWords; ++k)
        if (a.words[k] != b.words[k]) return false;
    return true;
}

std::uint8_t mask_state_of(const SubMask& m) {
    if (m.empty()) return 0u;
    return m.full() ? 1u : 2u;
}

void patch_u32_le(std::vector<std::uint8_t>& buf, std::size_t off,
                  std::uint32_t v) {
    buf[off + 0] = static_cast<std::uint8_t>(v & 0xFFu);
    buf[off + 1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    buf[off + 2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    buf[off + 3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

void write_sub_page_rle(Writer& wr, const CellType* pg) {
    std::uint32_t runs = 0;
    for (int b = 0; b < kSubVoxels;) {
        int e = b + 1;
        while (e < kSubVoxels && pg[e] == pg[b]) ++e;
        ++runs;
        b = e;
    }
    wr.u16(static_cast<std::uint16_t>(runs));
    for (int b = 0; b < kSubVoxels;) {
        int e = b + 1;
        while (e < kSubVoxels && pg[e] == pg[b]) ++e;
        wr.u16(pg[b]);
        wr.u16(static_cast<std::uint16_t>(e - b));
        b = e;
    }
}

inline bool grid_cell_coords(std::size_t ci, int& x, int& y, int& z) {
    if (ci >= kMacroCells) return false;
    x = static_cast<int>(ci & static_cast<std::size_t>(kMacroDim - 1));
    y = static_cast<int>((ci >> 7) & static_cast<std::size_t>(kMacroDim - 1));
    z = static_cast<int>((ci >> 14) & static_cast<std::size_t>(kMacroDim - 1));
    return true;
}

inline bool grid_write_cell(MacroGrid& grid, std::size_t ci, CellType t) {
    int x = 0, y = 0, z = 0;
    if (!grid_cell_coords(ci, x, y, z)) return false;
    grid.set_cell(x, y, z, t);
    return true;
}

inline SubMask* grid_mask_checked(MacroGrid& grid, std::size_t ci) {
    int x = 0, y = 0, z = 0;
    if (!grid_cell_coords(ci, x, y, z)) return nullptr;
    return &grid.mask(x, y, z);
}

bool validate_sub_page_rle(Reader& r) {
    std::uint16_t runs = 0;
    r.u16(runs);
    if (!r.ok() || runs == 0u || runs > static_cast<std::uint16_t>(kSubVoxels))
        return false;
    int at = 0;
    for (std::uint16_t k = 0; k < runs && r.ok(); ++k) {
        std::uint16_t v = 0, len = 0;
        r.u16(v);
        r.u16(len);
        if (v >= kMatCount) {
            std::fprintf(stderr,
                         "[save] floor sub-page: unknown material %u (max %u)\n",
                         static_cast<unsigned>(v),
                         static_cast<unsigned>(kMatCount));
            return false;
        }
        if (len == 0 || len > static_cast<std::uint16_t>(kSubVoxels - at))
            return false;
        at += static_cast<int>(len);
    }
    return r.ok() && at == kSubVoxels;
}

bool read_sub_page_rle(Reader& r, CellType* pg, const SubMask& pm) {
    std::uint16_t runs = 0;
    r.u16(runs);
    if (!r.ok() || runs == 0u || runs > static_cast<std::uint16_t>(kSubVoxels))
        return false;
    int at = 0;
    for (std::uint16_t k = 0; k < runs && r.ok(); ++k) {
        std::uint16_t v = 0, len = 0;
        r.u16(v);
        r.u16(len);
        if (v >= kMatCount || len == 0 ||
            len > static_cast<std::uint16_t>(kSubVoxels - at))
            return false;
        for (std::uint16_t q = 0; q < len; ++q) pg[at++] = v;
    }
    if (!r.ok() || at != kSubVoxels) return false;
    if (!pm.full()) {
        for (int b = 0; b < kSubVoxels; ++b) {
            if (!pm.test(b) && pg[b] != kCellAir && !material_is_medium(pg[b]))
                pg[b] = kCellAir;
        }
    }
    return true;
}

bool validate_snapshot_blob(const std::uint8_t* bytes, std::size_t n,
                            std::int32_t* floorOut, std::uint8_t* modeOut) {
    if (!bytes || n < 5u) return false;
    Reader r(bytes, n);
    std::int32_t floor = 0;
    std::uint8_t mode = 0;
    r.i32(floor);
    r.u8(mode);
    if (!r.ok()) return false;
    if (floorOut) *floorOut = floor;
    if (modeOut) *modeOut = mode;

    if (mode == kSnapModeFull) {
        std::uint32_t typeRuns = 0;
        r.u32(typeRuns);
        if (!r.ok() || typeRuns == 0u || typeRuns > kMacroCells) return false;
        std::size_t at = 0;
        for (std::uint32_t k = 0; k < typeRuns && r.ok(); ++k) {
            std::uint16_t v = 0;
            std::uint32_t len = 0;
            r.u16(v);
            r.u32(len);
            if (v >= kMatCount) {
                std::fprintf(stderr,
                             "[save] floor full snapshot: unknown cell material %u (max %u)\n",
                             static_cast<unsigned>(v),
                             static_cast<unsigned>(kMatCount));
                return false;
            }
            if (len == 0u || len > kMacroCells - at) return false;
            at += len;
        }
        if (!r.ok() || at != kMacroCells) return false;

        std::uint32_t stateRuns = 0;
        r.u32(stateRuns);
        if (!r.ok() || stateRuns == 0u || stateRuns > kMacroCells) return false;
        std::size_t mixedCountExpected = 0;
        at = 0;
        for (std::uint32_t k = 0; k < stateRuns && r.ok(); ++k) {
            std::uint8_t s = 0;
            std::uint32_t len = 0;
            r.u8(s);
            r.u32(len);
            if (s > 2u || len == 0u || len > kMacroCells - at) return false;
            if (s == 2u) mixedCountExpected += len;
            at += len;
        }
        if (!r.ok() || at != kMacroCells) return false;

        std::uint32_t mixedCount = 0;
        r.u32(mixedCount);
        if (!r.ok() || mixedCount != mixedCountExpected) return false;
        for (std::uint32_t m = 0; m < mixedCount && r.ok(); ++m) {
            SubMask mk{};
            for (std::size_t w = 0; w < kSubMaskWords; ++w) r.u64(mk.words[w]);
            if (mk.empty() || mk.full()) return false;
        }
        if (!r.ok()) return false;

        std::uint32_t pageCount = 0;
        r.u32(pageCount);
        if (!r.ok() || pageCount > kMacroCells) return false;
        std::uint32_t prevPageCi = 0;
        for (std::uint32_t p = 0; p < pageCount && r.ok(); ++p) {
            std::uint32_t cell = 0;
            r.u32(cell);
            if (cell >= kMacroCells || (p > 0u && cell <= prevPageCi))
                return false;
            prevPageCi = cell;
            if (!validate_sub_page_rle(r)) return false;
        }
        return r.ok() && r.at() == n;
    }

    if (mode == kSnapModeDelta) {
        std::uint32_t deltaCount = 0;
        r.u32(deltaCount);
        if (!r.ok() || deltaCount > kMacroCells) return false;
        std::uint32_t prevCi = 0;
        for (std::uint32_t d = 0; d < deltaCount && r.ok(); ++d) {
            std::uint32_t cell = 0;
            std::uint8_t flags = 0;
            r.u32(cell);
            r.u8(flags);
            if (!r.ok() || cell >= kMacroCells || (d > 0u && cell <= prevCi))
                return false;
            prevCi = cell;
            if ((flags & ~kDeltaValidBits) != 0u || flags == 0u) return false;
            const std::uint8_t maskMode =
                static_cast<std::uint8_t>((flags & kDeltaMaskField) >>
                                          kDeltaMaskShift);
            const std::uint8_t pageMode =
                static_cast<std::uint8_t>((flags & kDeltaPageField) >>
                                          kDeltaPageShift);
            if (pageMode > kDeltaPageSet) return false;

            if (flags & kDeltaTypeBit) {
                std::uint16_t t = 0;
                r.u16(t);
                if (t >= kMatCount) {
                    std::fprintf(stderr,
                                 "[save] floor delta snapshot: unknown cell material %u (max %u)\n",
                                 static_cast<unsigned>(t),
                                 static_cast<unsigned>(kMatCount));
                    return false;
                }
            }
            if (maskMode == kDeltaMaskMixed) {
                SubMask mk{};
                for (std::size_t w = 0; w < kSubMaskWords; ++w)
                    r.u64(mk.words[w]);
                if (mk.empty() || mk.full()) return false;
            }
            if (pageMode == kDeltaPageSet) {
                if (!validate_sub_page_rle(r)) return false;
            }
        }
        return r.ok() && r.at() == n;
    }

    return false;
}

// порядок обхода реестра зависит от истории сущностей; запись этажа от неё зависеть не должна
template <class Rec, class Visit>
void write_records_sorted(Writer& bw, const std::vector<Rec>& recs, Visit visit) {
    std::vector<std::uint8_t> raw;
    std::vector<std::pair<std::size_t, std::size_t>> spans;
    spans.reserve(recs.size());
    Writer rw(raw);
    for (const Rec& rec : recs) {
        Rec tmp = rec;
        const std::size_t at = raw.size();
        visit(rw, tmp);
        spans.emplace_back(at, raw.size() - at);
    }
    std::sort(spans.begin(), spans.end(),
              [&raw](const std::pair<std::size_t, std::size_t>& a,
                     const std::pair<std::size_t, std::size_t>& b) {
                  const std::size_t n = a.second < b.second ? a.second : b.second;
                  const int c = std::memcmp(raw.data() + a.first, raw.data() + b.first, n);
                  return c != 0 ? c < 0 : a.second < b.second;
              });
    bw.u32(static_cast<std::uint32_t>(recs.size()));
    for (const std::pair<std::size_t, std::size_t>& sp : spans)
        for (std::size_t i = 0; i < sp.second; ++i) bw.u8(raw[sp.first + i]);
}

template <class Row, class Tie>
std::vector<std::uint32_t> sort_rows(std::vector<Row>& rows, Tie tie) {
    std::vector<std::uint32_t> order(rows.size()), place(rows.size());
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&rows, &tie](std::uint32_t a, std::uint32_t b) {
        int c = std::memcmp(&rows[a], &rows[b], sizeof(Row));
        if (c == 0) c = tie(a, b);
        return c != 0 ? c < 0 : a < b;
    });
    std::vector<Row> sorted;
    sorted.reserve(rows.size());
    for (const std::uint32_t from : order) {
        place[from] = static_cast<std::uint32_t>(sorted.size());
        sorted.push_back(rows[from]);
    }
    rows = std::move(sorted);
    return place;
}

bool valid_module_key_for_delta(const FloorModuleKey* key) {
    if (!key) return false;
    if (key->kind >= static_cast<std::uint8_t>(FloorKind::Count)) return false;
    if (key->genVersion == 0u) return false;
    return key->genVersion ==
           module_gen_version(static_cast<FloorKind>(key->kind));
}

}

static std::size_t snapshot_floor(const World& w, int floorNumber,
                           std::vector<std::uint8_t>& out,
                           const World* baseline) {
    out.clear();
    Writer wr(out);
    wr.i32(static_cast<std::int32_t>(floorNumber));

    const std::vector<CellType>& types = w.grid().types();
    const std::vector<SubMask>& masks = w.grid().masks();
    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);

    if (baseline == nullptr) {
        wr.u8(kSnapModeFull);

        auto emit_type_runs = [&](bool countOnly, std::uint32_t& runs) {
            runs = 0;
            std::size_t i = 0;
            while (i < kMacroCells) {
                const CellType v = types[i];
                std::size_t j = i + 1;
                while (j < kMacroCells && types[j] == v) ++j;
                if (!countOnly) {
                    wr.u16(v);
                    wr.u32(static_cast<std::uint32_t>(j - i));
                }
                ++runs;
                i = j;
            }
        };
        std::uint32_t typeRuns = 0;
        emit_type_runs(true, typeRuns);
        wr.u32(typeRuns);
        emit_type_runs(false, typeRuns);

        auto emit_state_runs = [&](bool countOnly, std::uint32_t& runs,
                                   std::uint32_t& mixed) {
            runs = 0;
            mixed = 0;
            std::size_t i = 0;
            while (i < kMacroCells) {
                const std::uint8_t s = mask_state_of(masks[i]);
                std::size_t j = i + 1;
                while (j < kMacroCells && mask_state_of(masks[j]) == s) ++j;
                if (s == 2u) mixed += static_cast<std::uint32_t>(j - i);
                if (!countOnly) {
                    wr.u8(s);
                    wr.u32(static_cast<std::uint32_t>(j - i));
                }
                ++runs;
                i = j;
            }
        };
        std::uint32_t stateRuns = 0, mixedCount = 0;
        emit_state_runs(true, stateRuns, mixedCount);
        wr.u32(stateRuns);
        emit_state_runs(false, stateRuns, mixedCount);

        wr.u32(mixedCount);
        for (std::size_t i = 0; i < kMacroCells; ++i) {
            if (mask_state_of(masks[i]) != 2u) continue;
            for (std::size_t k2 = 0; k2 < kSubMaskWords; ++k2)
                wr.u64(masks[i].words[k2]);
        }

        std::uint32_t pageCount = 0;
        if (mats)
            for (std::size_t i = 0; i < kMacroCells; ++i)
                if (mats->paged(i)) ++pageCount;
        wr.u32(pageCount);
        if (mats) {
            for (std::size_t i = 0; i < kMacroCells; ++i) {
                const CellType* pg = mats->page(i);
                if (!pg) continue;
                wr.u32(static_cast<std::uint32_t>(i));
                write_sub_page_rle(wr, pg);
            }
        }
        return out.size();
    }

    wr.u8(kSnapModeDelta);
    const std::size_t deltaCountOff = out.size();
    wr.u32(0u);

    const std::vector<CellType>& bTypes = baseline->grid().types();
    const std::vector<SubMask>& bMasks = baseline->grid().masks();
    const SubField<CellType>* bMats =
        baseline->subfields().find<CellType>(kSubMaterialName);

    std::uint32_t deltaCount = 0u;
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        const CellType wType = types[ci];
        const CellType bType = bTypes[ci];
        const SubMask& wMask = masks[ci];
        const SubMask& bMask = bMasks[ci];
        const CellType* pgW = mats ? mats->page(ci) : nullptr;
        const CellType* pgB = bMats ? bMats->page(ci) : nullptr;

        if (!pgW && !pgB && wType == bType && mask_eq(wMask, bMask))
            continue;

        const bool typeChanged = (wType != bType);
        std::uint8_t maskMode = kDeltaMaskSame;
        if (!mask_eq(wMask, bMask)) {
            if (wMask.empty()) maskMode = kDeltaMaskEmpty;
            else if (wMask.full()) maskMode = kDeltaMaskFull;
            else maskMode = kDeltaMaskMixed;
        }

        auto page_equals_implicit = [](const CellType* pg, CellType t,
                                       const SubMask& m) -> bool {
            if (!pg) return true;
            if (m.full())
                return SubField<CellType>::is_page_uniform(pg) && pg[0] == t;
            if (m.empty()) {
                const CellType expect = material_is_medium(t) ? t : kCellAir;
                return SubField<CellType>::is_page_uniform(pg) &&
                       pg[0] == expect;
            }
            for (int b = 0; b < kSubVoxels; ++b) {
                const CellType expect = m.test(b) ? t : kCellAir;
                if (pg[b] != expect) return false;
            }
            return true;
        };

        const bool wImplicit = page_equals_implicit(pgW, wType, wMask);

        std::uint8_t pageMode = kDeltaPageSame;
        if (wImplicit) {
            const bool bMatchesW = page_equals_implicit(pgB, wType, wMask);
            if (!bMatchesW) pageMode = kDeltaPageDrop;
        } else {
            if (pgB && std::memcmp(pgW, pgB, sizeof(CellType) * kSubVoxels) == 0)
                pageMode = kDeltaPageSame;
            else
                pageMode = kDeltaPageSet;
        }

        if (!typeChanged && maskMode == kDeltaMaskSame &&
            pageMode == kDeltaPageSame)
            continue;

        const std::uint8_t flags = static_cast<std::uint8_t>(
            (typeChanged ? kDeltaTypeBit : 0u) |
            (maskMode << kDeltaMaskShift) |
            (pageMode << kDeltaPageShift));
        wr.u32(static_cast<std::uint32_t>(ci));
        wr.u8(flags);
        if (typeChanged) wr.u16(wType);
        if (maskMode == kDeltaMaskMixed) {
            for (std::size_t k2 = 0; k2 < kSubMaskWords; ++k2)
                wr.u64(wMask.words[k2]);
        }
        if (pageMode == kDeltaPageSet) write_sub_page_rle(wr, pgW);
        ++deltaCount;
    }
    patch_u32_le(out, deltaCountOff, deltaCount);
    return out.size();
}

static bool apply_floor_snapshot(World& w, const std::uint8_t* bytes, std::size_t n,
                          std::int32_t* floorOut, const World* baseline) {
    std::uint8_t mode = 0;
    if (!validate_snapshot_blob(bytes, n, floorOut, &mode)) return false;
    if (mode == kSnapModeDelta && baseline == nullptr) return false;

    Reader r(bytes, n);
    std::int32_t floor = 0;
    std::uint8_t parsedMode = 0;
    r.i32(floor);
    r.u8(parsedMode);
    (void)floor;
    (void)parsedMode;

    if (mode == kSnapModeDelta) {
        if (baseline != &w) {
            w.grid() = baseline->grid();
            SubField<CellType>& dstMats =
                w.subfields().get_or_create<CellType>(kSubMaterialName);
            if (const SubField<CellType>* srcMats =
                    baseline->subfields().find<CellType>(kSubMaterialName)) {
                dstMats = *srcMats;
            } else {
                dstMats.clear();
            }
        }
        MacroGrid& grid = w.grid();
        SubField<CellType>& mats =
            w.subfields().get_or_create<CellType>(kSubMaterialName);

        std::uint32_t deltaCount = 0;
        r.u32(deltaCount);
        if (!r.ok() || deltaCount > kMacroCells) return false;
        for (std::uint32_t d = 0; d < deltaCount && r.ok(); ++d) {
            std::uint32_t cell = 0;
            std::uint8_t flags = 0;
            r.u32(cell);
            r.u8(flags);
            if (!r.ok() || cell >= kMacroCells) return false;
            const std::uint8_t maskMode =
                static_cast<std::uint8_t>((flags & kDeltaMaskField) >>
                                          kDeltaMaskShift);
            const std::uint8_t pageMode =
                static_cast<std::uint8_t>((flags & kDeltaPageField) >>
                                          kDeltaPageShift);

            if (flags & kDeltaTypeBit) {
                std::uint16_t v = 0;
                r.u16(v);
                if (v >= kMatCount || !grid_write_cell(grid, cell, v))
                    return false;
            }
            SubMask* m = grid_mask_checked(grid, cell);
            if (!m) return false;
            if (maskMode == kDeltaMaskEmpty) {
                m->clear_all();
            } else if (maskMode == kDeltaMaskFull) {
                m->set_all();
            } else if (maskMode == kDeltaMaskMixed) {
                for (std::size_t k2 = 0; k2 < kSubMaskWords; ++k2)
                    r.u64(m->words[k2]);
            }
            if (pageMode == kDeltaPageDrop) {
                mats.drop_page(cell);
            } else if (pageMode == kDeltaPageSet) {
                CellType* pg = mats.ensure_page(cell, grid.types()[cell]);
                if (!read_sub_page_rle(r, pg, *m)) return false;
            }
        }
        return r.ok() && r.at() == n;
    }

    MacroGrid& grid = w.grid();

    std::uint32_t typeRuns = 0;
    r.u32(typeRuns);
    if (!r.ok() || typeRuns == 0u || typeRuns > kMacroCells) return false;
    std::size_t at = 0;
    for (std::uint32_t k2 = 0; k2 < typeRuns && r.ok(); ++k2) {
        std::uint16_t v = 0;
        std::uint32_t len = 0;
        r.u16(v);
        r.u32(len);
        if (v >= kMatCount || len == 0u || len > kMacroCells - at) return false;
        for (std::uint32_t j = 0; j < len; ++j)
            if (!grid_write_cell(grid, at + j, v)) return false;
        at += len;
    }
    if (!r.ok() || at != kMacroCells) return false;

    std::uint32_t stateRuns = 0;
    r.u32(stateRuns);
    if (!r.ok() || stateRuns == 0u || stateRuns > kMacroCells) return false;
    std::vector<std::uint32_t> mixedCells;
    at = 0;
    for (std::uint32_t k2 = 0; k2 < stateRuns && r.ok(); ++k2) {
        std::uint8_t s = 0;
        std::uint32_t len = 0;
        r.u8(s);
        r.u32(len);
        if (s > 2u || len == 0u || len > kMacroCells - at) return false;
        for (std::uint32_t j = 0; j < len; ++j) {
            SubMask* m = grid_mask_checked(grid, at + j);
            if (!m) return false;
            if (s == 0u) m->clear_all();
            else if (s == 1u) m->set_all();
            else mixedCells.push_back(static_cast<std::uint32_t>(at + j));
        }
        at += len;
    }
    if (!r.ok() || at != kMacroCells) return false;

    std::uint32_t mixedCount = 0;
    r.u32(mixedCount);
    if (!r.ok() || mixedCount != mixedCells.size()) return false;
    for (std::uint32_t mc : mixedCells) {
        SubMask* m = grid_mask_checked(grid, mc);
        if (!m) return false;
        for (std::size_t k2 = 0; k2 < kSubMaskWords; ++k2)
            r.u64(m->words[k2]);
        if (m->empty() || m->full()) return false;
    }
    if (!r.ok()) return false;

    std::uint32_t pageCount = 0;
    r.u32(pageCount);
    if (!r.ok() || pageCount > kMacroCells) return false;
    SubField<CellType>& mats =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    mats.clear();
    mats.reserve_pages(pageCount);
    const std::vector<CellType>& types = grid.types();
    const std::vector<SubMask>& masks = grid.masks();
    for (std::uint32_t p = 0; p < pageCount && r.ok(); ++p) {
        std::uint32_t cell = 0;
        r.u32(cell);
        if (cell >= kMacroCells) return false;
        CellType* pg = mats.ensure_page(cell, types[cell]);
        if (!read_sub_page_rle(r, pg, masks[cell])) return false;
    }
    return r.ok() && r.at() == n;
}

static void floor_file_write(const World& w, int floorNumber,
                             std::vector<std::uint8_t>& out,
                             const FloorEntityState* ents,
                             const FloorModuleKey* key,
                             const World* baseline = nullptr) {
    std::vector<std::uint8_t> blob;
    if (ents) {
        const std::pair<std::size_t, std::uint32_t> counts[5] = {
            {ents->props.size(), kMaxFloorRecords},
            {ents->formBodies.size(), kMaxSolidRows},
            {ents->corpses.size(), kMaxSolidRows},
            {ents->solids.size(), kMaxSolidRows},
            {ents->roomDeltas.size(), kMaxFloorRecords}};
        for (const auto& [rows, cap] : counts)
            if (rows > cap) {
                std::fprintf(stderr,
                             "[save] floor %d entity section holds %zu rows, "
                             "past the %u read cap — this file will be "
                             "REFUSED on load\n",
                             floorNumber, rows, cap);
                break;
            }
    }
    {
        Writer bw(blob);
        const FloorModuleKey k = key ? *key : FloorModuleKey{};
        bw.u8(k.kind);
        bw.u32(k.seed);
        bw.u32(k.genVersion);
        static const FloorEntityState kEmpty{};
        const FloorEntityState& e = ents ? *ents : kEmpty;
        // У двух тварей одной строки тела равны до байта: порядок между ними решает наименьшее звено
        std::vector<BodyState> low(e.formBodies.size());
        std::vector<bool> seen(e.formBodies.size(), false);
        for (const SolidRow& r : e.solids)
            if (r.kind == SolidKind::Link &&
                (!seen[r.who] || std::memcmp(&r.at, &low[r.who], sizeof(BodyState)) < 0)) {
                seen[r.who] = true;
                low[r.who] = r.at;
            }
        std::vector<FormBodyRow> formBodies = e.formBodies;
        const std::vector<std::uint32_t> bodyPlace =
            sort_rows(formBodies, [&low](std::uint32_t a, std::uint32_t b) {
                return std::memcmp(&low[a], &low[b], sizeof(BodyState));
            });
        // Номера — места ПОСЛЕ сортировки, иначе они зависели бы от порядка обхода реестра
        std::vector<SolidRow> solids = e.solids;
        for (SolidRow& r : solids)
            if (r.kind == SolidKind::Link) r.who = bodyPlace[r.who];
        std::vector<CorpseRow> corpses = e.corpses;
        for (CorpseRow& r : corpses) r.body = bodyPlace[r.body];
        const auto same = [](std::uint32_t, std::uint32_t) { return 0; };
        const std::vector<std::uint32_t> place = sort_rows(solids, same);
        sort_rows(corpses, same);
        write_records_sorted(bw, e.props, [&place](Writer& w2, PropRecord& r) {
            if (r.flags & kPropRecDetached) r.solid = place[r.solid];
            visit_prop_rec(w2, r);
        });
        put_table(bw, formBodies);
        put_table(bw, corpses);
        put_table(bw, solids);
        put_table(bw, e.roomDeltas);
        bw.b8(e.bodies);
        if (e.bodies) {
            put_table(bw, e.mobs);
            put_table(bw, e.residents);
            bw.u32(static_cast<std::uint32_t>(e.deeds.size()));
            bw.u32(e.deedsUnread);
            for (const Fact& f : e.deeds) visit_fact(bw, f);
        }
    }
    {
        std::vector<std::uint8_t> geo;
        if (baseline != nullptr) {
            snapshot_floor(w, floorNumber, geo, baseline);
        } else if (valid_module_key_for_delta(key)) {
            World base;
            const FloorKind fk = static_cast<FloorKind>(key->kind);
            floor_declare_rules(base, floorNumber, fk, key->seed);
            generate_floor(base, floorNumber, fk, key->seed);
            floor_apply_rules(base, floorNumber, fk, key->seed);
            settle_uniform_pages(base);
            snapshot_floor(w, floorNumber, geo, &base);
        } else {
            snapshot_floor(w, floorNumber, geo, nullptr);
        }
        blob.insert(blob.end(), geo.begin(), geo.end());
    }

    if (blob.size() > static_cast<std::size_t>(kMaxSnapBytes)) {
        std::fprintf(stderr,
                     "[save] floor %d snapshot is %zu B, past the %u B read cap "
                     "— this file will be REFUSED on load\n",
                     floorNumber, blob.size(), kMaxSnapBytes);
    }

    out.clear();
    out.reserve(kFloorHeaderWire + blob.size());
    Writer wr(out);
    wr.u32(kFloorMagic);
    wr.u32(kFloorFileVersion);
    wr.u32(static_cast<std::uint32_t>(blob.size()));
    wr.u32(crc32(blob.data(), blob.size()));
    wr.u32(floor_table_fingerprint());
    out.insert(out.end(), blob.begin(), blob.end());
}

std::shared_future<void> floor_fold(Registry& reg, World& w, LayerId layer,
                                    int floorNumber, const FloorRooms& rooms,
                                    const EventBus& bus, const FloorModuleKey& key,
                                    FloorDeltas& deltas, bool leaving, std::uint64_t tick) {
    auto ents = std::make_shared<FloorEntityState>();
    gather_floor_entities(reg, layer, *ents, &rooms, !leaving, tick);
    if (!leaving) {
        const std::uint32_t next = bus.deeds_end();
        const std::uint32_t kept =
            next < EventBus::kDeedWindowCap ? next : EventBus::kDeedWindowCap;
        ents->deeds.reserve(kept);
        for (std::uint32_t s = next - kept; s != next; ++s) ents->deeds.push_back(bus.deed(s));
        ents->deedsUnread = next - bus.deeds_begin();
        std::vector<std::uint8_t> bytes;
        floor_file_write(w, floorNumber, bytes, ents.get(), &key);
        deltas.put(floorNumber, std::move(bytes));
        return {};
    }
    auto types = std::make_shared<std::vector<CellType>>(w.grid().types());
    auto masks = std::make_shared<std::vector<SubMask>>(w.grid().masks());
    std::shared_ptr<SubField<CellType>> mats;
    if (SubField<CellType>* f = w.subfields().find<CellType>(kSubMaterialName))
        mats = std::make_shared<SubField<CellType>>(std::move(*f));
    FloorDeltas* out = &deltas;
    return std::async(std::launch::async,
                      [types, masks, mats, ents, key, floorNumber, out]() {
                          World tmp;
                          tmp.grid().types_mut() = std::move(*types);
                          tmp.grid().masks_mut() = std::move(*masks);
                          if (mats)
                              tmp.subfields().get_or_create<CellType>(kSubMaterialName) =
                                  std::move(*mats);
                          (void)settle_uniform_pages(tmp);
                          std::vector<std::uint8_t> bytes;
                          floor_file_write(tmp, floorNumber, bytes, ents.get(), &key);
                          out->put(floorNumber, std::move(bytes));
                      })
        .share();
}

bool floor_file_read(const std::uint8_t* bytes, std::size_t n, World& w,
                     std::int32_t* floorOut, SaveError* err,
                     const FloorModuleKey* expect, FloorEntityState* entsOut) {
    if (err) *err = SaveError::None;
    auto fail = [err](SaveError e) {
        if (err) *err = e;
        return false;
    };
    if (!bytes || n < kFloorHeaderWire) return fail(SaveError::TooShort);
    Reader r(bytes, kFloorHeaderWire);
    std::uint32_t magic = 0, version = 0, blobBytes = 0, crc = 0, tables = 0;
    r.u32(magic);
    r.u32(version);
    r.u32(blobBytes);
    r.u32(crc);
    r.u32(tables);
    if (magic != kFloorMagic) return fail(SaveError::BadMagic);
    if (version != kFloorFileVersion) return fail(SaveError::BadVersion);
    if (tables != floor_table_fingerprint()) return fail(SaveError::FloorTableChanged);
    if (blobBytes > kMaxSnapBytes) return fail(SaveError::SizeMismatch);
    if (n - kFloorHeaderWire != static_cast<std::size_t>(blobBytes))
        return fail(SaveError::SizeMismatch);
    if (crc32(bytes + kFloorHeaderWire, blobBytes) != crc)
        return fail(SaveError::BadChecksum);

    const std::uint8_t* p = bytes + kFloorHeaderWire;
    std::size_t left = blobBytes;
    Reader br(p, left);
    std::uint8_t kind = 0;
    std::uint32_t seed = 0, genVersion = 0;
    if (left < 9) return fail(SaveError::SizeMismatch);
    br.u8(kind);
    br.u32(seed);
    br.u32(genVersion);
    left -= 9;
    if (expect && (kind != expect->kind || seed != expect->seed ||
                   genVersion != expect->genVersion))
        return fail(SaveError::ModuleChanged);
    if (kind >= static_cast<std::uint8_t>(FloorKind::Count)) {
        std::fprintf(stderr,
                     "[save] floor_file_read: invalid floor kind %u\n",
                     static_cast<unsigned>(kind));
        return fail(SaveError::ModuleChanged);
    }

    FloorEntityState ents;
    auto take = [&left](std::size_t bytesNeeded) {
        if (left < bytesNeeded) return false;
        left -= bytesNeeded;
        return true;
    };
    std::uint32_t cnt = 0;
    if (!take(4)) return fail(SaveError::SizeMismatch);
    br.u32(cnt);
    if (cnt > kMaxFloorRecords ||
        static_cast<std::size_t>(cnt) * (kPropRecCommonWire + kPropRecDetachedWire) > left)
        return fail(SaveError::SizeMismatch);
    ents.props.reserve(cnt);
    for (std::uint32_t i = 0; i < cnt; ++i) {
        const std::uint8_t fl = br.peek(0);
        if (!take(kPropRecCommonWire +
                  ((fl & kPropRecDetached) ? kPropRecDetachedWire : kPropRecAnchoredWire)))
            return fail(SaveError::SizeMismatch);
        if ((fl & kPropRecTerm) && !take(kPropRecTermWire))
            return fail(SaveError::SizeMismatch);
        if ((fl & kPropRecHasContainer) &&
            !take(kPropRecContainerWire))
            return fail(SaveError::SizeMismatch);
        if ((fl & kPropRecLootPending) && !take(4)) return fail(SaveError::SizeMismatch);
        PropRecord rec{};
        visit_prop_rec(br, rec);
        ents.props.push_back(rec);
    }
    if (!get_table(br, left, ents.formBodies, kMaxSolidRows) ||
        !get_table(br, left, ents.corpses, kMaxSolidRows) ||
        !get_table(br, left, ents.solids, kMaxSolidRows) || !solids_valid(ents))
        return fail(SaveError::SizeMismatch);
    if (!get_table(br, left, ents.roomDeltas)) return fail(SaveError::SizeMismatch);
    if (!take(1)) return fail(SaveError::SizeMismatch);
    br.b8(ents.bodies);
    if (ents.bodies) {
        if (!get_table(br, left, ents.mobs) || !get_table(br, left, ents.residents))
            return fail(SaveError::SizeMismatch);
        if (!take(8)) return fail(SaveError::SizeMismatch);
        br.u32(cnt);
        br.u32(ents.deedsUnread);
        if (cnt > EventBus::kDeedWindowCap || ents.deedsUnread > cnt ||
            !take(static_cast<std::size_t>(cnt) * kFactWire))
            return fail(SaveError::SizeMismatch);
        ents.deeds.resize(cnt);
        for (std::uint32_t i = 0; i < cnt; ++i) {
            Fact& f = ents.deeds[i];
            visit_fact(br, f);
            const bool inRow = i == 0 ? cnt == EventBus::kDeedWindowCap || f.seq == 0
                                      : f.seq == ents.deeds[i - 1].seq + 1u;
            if (!inRow || !fact_deed_valid(f.what))
                return fail(SaveError::SizeMismatch);
        }
    }

    const std::size_t geoOff = blobBytes - left;
    if (!br.ok() || br.at() != geoOff) return fail(SaveError::SizeMismatch);
    std::int32_t snapFloor = 0;
    std::uint8_t mode = 0;
    if (!validate_snapshot_blob(p + geoOff, left, &snapFloor, &mode))
        return fail(SaveError::SizeMismatch);

    if (mode == kSnapModeDelta) {
        const FloorModuleKey fileKey{kind, seed, genVersion};
        if (!valid_module_key_for_delta(&fileKey))
            return fail(SaveError::ModuleChanged);
        const FloorKind fk = static_cast<FloorKind>(kind);
        floor_declare_rules(w, snapFloor, fk, seed);
        generate_floor(w, snapFloor, fk, seed);
        floor_apply_rules(w, snapFloor, fk, seed);
        settle_uniform_pages(w);
        if (!apply_floor_snapshot(w, p + geoOff, left, floorOut, &w))
            return fail(SaveError::SizeMismatch);
    } else {
        if (!apply_floor_snapshot(w, p + geoOff, left, floorOut, nullptr))
            return fail(SaveError::SizeMismatch);
    }

    if (entsOut) *entsOut = std::move(ents);
    return true;
}

}
