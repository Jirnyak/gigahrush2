#include "game/save.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

#include "core/tick.h"
#include "ecs/components.h"
#include "game/action_table.h"
#include "game/appearance.h"
#include "game/body_pose.h"
#include "game/container.h"
#include "game/container_kind.h"
#include "game/embody.h"
#include "game/floor_gen.h"
#include "game/item_instance.h"
#include "game/item_need.h"
#include "game/item_table.h"
#include "game/mob_table.h"
#include "game/room.h"
#include "game/craft.h"
#include "game/combat.h"
#include "game/door.h"
#include "game/loot.h"
#include "game/prop_light.h"
#include "game/prop_system.h"
#include "game/verb_table.h"
#include "sim/physics.h"
#include "sim/rigid.h"
#include "world/floor_awaken.h"
#include "world/material_props.h"
#include "world/materials.h"
#include "world/stain.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {

namespace {

// Побайтно LE, не memcpy структуры: паддинг и порядок байт хоста попали бы в файл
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

    // Jump over `k` bytes handled out-of-band (the snapshot blob, the quest log).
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
    ar.u16(h.reserved34_);
    ar.u16(h.needsBytes);
    ar.u16(h.invBytes);
    ar.u32(h.payloadBytes);
    ar.u32(h.payloadCrc);
    ar.u32(h.factCount);
    ar.u32(h.rowFingerprint);
    ar.u32(h.poolBytes);
    ar.u32(h.macroBytes);
    ar.u32(h.instanceCount);
    ar.u32(h.desireCount);
}

template <class Ar, class L>
void visit_ledger(Ar& ar, L& led) {
    ar.i32(led.deepestFloor);
    ar.u8(led.deepestBand);
}

template <class Ar, class N>
void visit_needs(Ar& ar, N& n) {
    ar.f32(n.food);
    ar.f32(n.water);
    ar.f32(n.sleep);
    ar.f32(n.pee);
    ar.f32(n.poo);
    ar.f32(n.hpDebt);
    ar.u8(n.seeded);
}

template <class Ar, class I>
void visit_inventory(Ar& ar, I& inv) {
    for (int i = 0; i < kInvSlots; ++i) {
        ar.item(inv.slots[i].item);
        ar.u16(inv.slots[i].count);
        ar.u16(inv.slots[i].charge);
    }
}

template <class Ar, class P>
void visit_player(Ar& ar, P& p) {
    visit_needs(ar, p.clock);
    visit_inventory(ar, p.inv);
    ar.i32(p.hp);
    ar.i32(p.maxHp);
    ar.i32(p.floorNumber);
    ar.u8(p.cx);
    ar.u8(p.cy);
    ar.u8(p.cz);
    ar.u8(p.eq.handL);
    ar.u8(p.eq.armor);
    ar.u8(p.eq.handR);
    ar.u8(p.eq.off);
}

template <class Ar, class R>
void visit_ranged(Ar& ar, R& r) {
    for (int h = 0; h < 2; ++h) ar.item(r.hand[h].weapon);
    ar.u32(r.shots);
    ar.u32(r.hits);
}

template <class Ar, class A>
void visit_acting(Ar& ar, A& a) {
    for (std::size_t i = 0; i < kActSlotCount; ++i) {
        ar.u64(a.slot[i].startTick);
        ar.u16(a.slot[i].durTicks);
        ar.u16(a.slot[i].applyTicks);
        ar.u8(a.slot[i].action);
        ar.u8(a.slot[i].applied);
        ar.item(a.slot[i].item);
    }
}

template <class Ar, class S>
void visit_effects(Ar& ar, S& s) {
    for (std::size_t i = 0; i < kEffectCount; ++i) ar.u64(s.until[i]);
}

template <class Ar, class S>
void visit_samosbor(Ar& ar, S& s) {
    ar.u32(s.phaseMs);
    ar.u32(s.phaseTotalMs);
    ar.u32(s.activeMs);
    ar.u16(s.count);
    ar.u8(s.phase);
    ar.u8(s.variant);
    ar.b8(s.sealed);
}


template <class Ar, class F>
void visit_fact(Ar& ar, F& f) {
    ar.u64(f.tick);
    ar.u32(f.seq);
    ar.u32(f.subject);
    ar.u32(f.object);
    ar.i16(f.floor);
    ar.u16(f.room);
    ar.u8(f.kind);
}

template <class Ar>
void visit_vec3(Ar& ar, vec3& v) {
    ar.f32(v.x);
    ar.f32(v.y);
    ar.f32(v.z);
}

// v15: one fallen body. deathTick deliberately absent ([save.h] — no reader).
template <class Ar, class R>
void visit_corpse_rec(Ar& ar, R& rec) {
    ar.i16(rec.floor);
    visit_vec3(ar, rec.pos);
    visit_vec3(ar, rec.colour);
    visit_vec3(ar, rec.half);
    ar.u8(rec.mobKind);
    ar.u8(rec.searched);
    ar.u8(rec.lookSex); // v14: входы вида
    ar.u8(rec.lookAge);
    ar.u8(rec.lookFaction);
    ar.u32(rec.lookSeed);
    visit_inventory(ar, rec.inv);
}

template <class Ar, class R>
void visit_debris_rec(Ar& ar, R& rec) {
    ar.i16(rec.floor);
    visit_vec3(ar, rec.pos);
    visit_vec3(ar, rec.half);
    visit_vec3(ar, rec.colour);
    ar.f32(rec.massKg);
    ar.f32(rec.restitution);
    ar.f32(rec.friction);
    ar.u8(rec.sphere);
}

template <class Ar, class R>
void visit_prop_rec(Ar& ar, R& rec) {
    ar.u16(rec.propId);
    ar.u8(rec.flags);
    visit_vec3(ar, rec.pos);
    ar.f32(rec.q.x); // ориентация вещи (v15: и статики) — см. PropRecord
    ar.f32(rec.q.y);
    ar.f32(rec.q.z);
    ar.f32(rec.q.w);
    ar.u8(rec.meshFlags);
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
    ar.u32(rec.doorGroup);
    ar.u16(rec.lightId);
    ar.u16(rec.interactId);
    ar.item(rec.needItem);
    if (rec.flags & kPropRecHasContainer) {
        ar.u8(rec.box.kind);
        ar.b8(rec.box.opened);
        visit_inventory(ar, rec.box.inv);
    }
}

template <class Ar, class R>
void visit_pickup_rec(Ar& ar, R& rec) {
    ar.item(rec.item);
    ar.u16(rec.count);
    ar.u16(rec.charge);
    visit_vec3(ar, rec.pos);
    ar.f32(rec.q.x);
    ar.f32(rec.q.y);
    ar.f32(rec.q.z);
    ar.f32(rec.q.w);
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

bool finite_vec3(const vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

bool valid_world_pos(const vec3& v) {
    constexpr float kMaxCoord = kWorldExtent * 4.0f;
    return finite_vec3(v) && std::fabs(v.x) <= kMaxCoord &&
           std::fabs(v.y) <= kMaxCoord && std::fabs(v.z) <= kMaxCoord;
}

bool valid_half_extents(const vec3& h) {
    return finite_vec3(h) && h.x > 0.0f && h.y > 0.0f && h.z > 0.0f &&
           h.x <= 32.0f && h.y <= 32.0f && h.z <= 32.0f;
}

bool valid_colour(const vec3& c) {
    return finite_vec3(c) && std::fabs(c.x) <= 100.0f &&
           std::fabs(c.y) <= 100.0f && std::fabs(c.z) <= 100.0f;
}

bool finite_quat(const quat& q) {
    return std::isfinite(q.x) && std::isfinite(q.y) && std::isfinite(q.z) &&
           std::isfinite(q.w);
}

bool sanitize_quat(const quat& q, quat& out) {
    if (!finite_quat(q)) {
        out = quat{};
        return false;
    }
    const double dx = static_cast<double>(q.x);
    const double dy = static_cast<double>(q.y);
    const double dz = static_cast<double>(q.z);
    const double dw = static_cast<double>(q.w);
    const double n2 = dx * dx + dy * dy + dz * dz + dw * dw;
    if (!std::isfinite(n2) || n2 < 0.25 || n2 > 4.0) {
        out = quat{};
        return false;
    }
    if (std::fabs(n2 - 1.0) <= 1e-3) {
        out = q;
        return true;
    }
    const double inv = 1.0 / std::sqrt(n2);
    out = quat{static_cast<float>(dx * inv), static_cast<float>(dy * inv),
               static_cast<float>(dz * inv), static_cast<float>(dw * inv)};
    return true;
}

std::uint8_t safe_macro_coord(float v) {
    if (!std::isfinite(v)) return 0u;
    if (v < -1048576.0f || v > 1048576.0f) {
        v = std::fmod(v, kWorldExtent);
        if (!std::isfinite(v)) return 0u;
    }
    return static_cast<std::uint8_t>(wrap_macro(static_cast<int>(v / kCellSize)));
}

bool valid_anchor_bounds(const SubVoxelAnchor& a) {
    return a.subX < kSubDim && a.subY < kSubDim && a.subZ < kSubDim &&
           a.face < 6u;
}

void sanitize_inventory(Inventory& inv, const char* owner) {
    for (int i = 0; i < kInvSlots; ++i) {
        ItemSlot& s = inv.slots[i];
        if (s.item == kInvalidItem) {
            if (s.count != 0u) s = ItemSlot{};
            continue;
        }
        if (!item_valid(s.item)) {
            std::fprintf(stderr,
                         "[save] %s: invalid item id %u in slot %d — cleared\n",
                         owner, static_cast<unsigned>(item_bits(s.item)), i);
            s = ItemSlot{};
            continue;
        }
        if (s.count == 0u) s = ItemSlot{};
    }
}

void sanitize_equipped(Equipped& eq, const Inventory& inv) {
    auto fix = [&](std::uint8_t& idx, const char* slotName) {
        if (idx == kEquipNone) return;
        if (idx >= static_cast<std::uint8_t>(kInvSlots)) {
            std::fprintf(stderr,
                         "[save] player.eq.%s out of range (%u) — reset\n",
                         slotName, static_cast<unsigned>(idx));
            idx = kEquipNone;
            return;
        }
        if (inv.slots[idx].item == kInvalidItem || inv.slots[idx].count == 0u)
            idx = kEquipNone;
    };
    fix(eq.handL, "handL");
    fix(eq.armor, "armor");
    fix(eq.handR, "handR");
    eq.off &= 0x3u;
}

void sanitize_needs(Needs& n) {
    auto check = [](float& v, const char* field) {
        if (!std::isfinite(v)) {
            std::fprintf(stderr, "[save] player.clock.%s non-finite — reset\n",
                         field);
            v = 0.0f;
        }
    };
    check(n.food, "food");
    check(n.water, "water");
    check(n.sleep, "sleep");
    check(n.pee, "pee");
    check(n.poo, "poo");
    check(n.hpDebt, "hpDebt");
}

void write_item_dict(Writer& wr) {
    for (std::size_t i = 0; i < kItemCount; ++i) {
        const char* s = kItemIdStrs[i];
        const std::size_t len = s ? std::strlen(s) : 0u;
        const std::uint8_t n = static_cast<std::uint8_t>(len > 255u ? 255u : len);
        wr.u8(n);
        for (std::uint8_t k = 0; k < n; ++k)
            wr.u8(static_cast<std::uint8_t>(s[k]));
    }
}

bool read_item_dict(const std::uint8_t* p, std::size_t n,
                    std::uint32_t savedCount, std::uint32_t expectFp,
                    std::vector<std::uint16_t>& remap, bool& needRemap,
                    SaveError& err) {
    Reader dr(p, n);
    std::uint32_t fp = 0x811C9DC5u;
    bool identical = (savedCount == static_cast<std::uint32_t>(kItemCount));
    remap.assign(static_cast<std::size_t>(savedCount) + 1u, 0u);
    std::uint32_t dropped = 0u;
    char buf[256];
    for (std::uint32_t i = 0; i < savedCount; ++i) {
        std::uint8_t len = 0u;
        dr.u8(len);
        if (!dr.ok()) {
            err = SaveError::ItemCountMismatch;
            return false;
        }
        if (len == 0u) {
            err = SaveError::ItemTableChanged;
            return false;
        }
        for (std::uint8_t k = 0; k < len; ++k) {
            std::uint8_t ch = 0u;
            dr.u8(ch);
            if (ch == 0u) {
                err = SaveError::ItemTableChanged;
                return false;
            }
            buf[k] = static_cast<char>(ch);
        }
        if (!dr.ok()) {
            err = SaveError::ItemCountMismatch;
            return false;
        }
        buf[len] = '\0';
        fp = fnv1a_cstr(fp, buf);
        if (identical && std::strcmp(kItemIdStrs[i], buf) == 0) {
            remap[static_cast<std::size_t>(i) + 1u] =
                static_cast<std::uint16_t>(i + 1u);
            continue;
        }
        identical = false;
        const ItemId cur = item_by_string(buf);
        const std::uint16_t newRow = item_row(cur);
        remap[static_cast<std::size_t>(i) + 1u] = newRow;
        if (newRow == 0u) {
            ++dropped;
            if (dropped <= 4u)
                std::fprintf(stderr,
                             "[save] item '%s' (saved row %u) missing in items.csv — will clear\n",
                             buf, static_cast<unsigned>(i + 1u));
        }
    }
    if (dr.at() != n) {
        err = SaveError::ItemCountMismatch;
        return false;
    }
    if (fp != expectFp) {
        err = SaveError::ItemTableChanged;
        return false;
    }
    needRemap = !identical;
    if (needRemap) {
        std::fprintf(stderr,
                     "[save] remapping ItemId table (%u -> %zu rows, %u removed)\n",
                     static_cast<unsigned>(savedCount), kItemCount,
                     static_cast<unsigned>(dropped));
    }
    return true;
}

ItemId remap_item_id(ItemId id, const std::vector<std::uint16_t>& remap) {
    if (id == kInvalidItem) return kInvalidItem;
    const std::uint16_t oldRow = item_row(id);
    if (oldRow == 0u || static_cast<std::size_t>(oldRow) >= remap.size())
        return kInvalidItem;
    const std::uint16_t newRow = remap[oldRow];
    if (newRow == 0u) return kInvalidItem;
    const std::uint32_t inst = static_cast<std::uint32_t>(item_inst(id));
    return static_cast<ItemId>((inst << kItemRowBits) |
                               static_cast<std::uint32_t>(newRow));
}

void remap_inventory(Inventory& inv, const std::vector<std::uint16_t>& remap) {
    for (int i = 0; i < kInvSlots; ++i) {
        ItemSlot& s = inv.slots[i];
        if (s.item == kInvalidItem) continue;
        const ItemId nr = remap_item_id(s.item, remap);
        if (nr == kInvalidItem) s = ItemSlot{};
        else s.item = nr;
    }
}

constexpr std::size_t kPoolHeadWire = 10u;
constexpr std::size_t kPoolRpgRowWire =
    4u + 2u + 1u + 1u + kAttrCount + kPerkWords * 4u;
constexpr std::size_t kPoolNeedsOff = 18u + kPoolRpgRowWire + 4u;
constexpr std::size_t kPoolInvOff = kPoolNeedsOff + kNeedsWire;
constexpr std::size_t kPoolRowWire = kPoolInvOff + kInventoryWire;
static_assert(kPoolNeedsOff == 54u && kPoolInvOff == 79u &&
              kPoolRowWire == 591u);

bool parse_pool_blob_header(const std::vector<std::uint8_t>& blob,
                            std::uint32_t& countOut, std::size_t& strideOut) {
    if (blob.size() < kPoolHeadWire) return false;
    Reader hr(blob.data(), kPoolHeadWire);
    std::uint32_t count = 0u, recycled = 0u;
    std::uint8_t recycle = 0u, names = 0u;
    hr.u32(count);
    hr.u32(recycled);
    hr.u8(recycle);
    hr.u8(names);
    (void)recycled;
    if (!hr.ok() || count > kNpcPoolSize || recycle > 1u || names > 1u)
        return false;
    const std::size_t stride =
        kPoolRowWire + (names ? 2u * static_cast<std::size_t>(kNameLen) : 0u);
    const std::size_t body = blob.size() - kPoolHeadWire;
    if (body % stride != 0u || body / stride != static_cast<std::size_t>(count))
        return false;
    countOut = count;
    strideOut = stride;
    return true;
}

bool validate_pool_blob(const std::vector<std::uint8_t>& blob) {
    if (blob.empty()) return true;
    std::uint32_t count = 0u;
    std::size_t stride = 0u;
    return parse_pool_blob_header(blob, count, stride);
}

void remap_pool_blob(std::vector<std::uint8_t>& blob,
                     const std::vector<std::uint16_t>& remap) {
    std::uint32_t count = 0u;
    std::size_t stride = 0u;
    if (!parse_pool_blob_header(blob, count, stride)) return;
    std::uint32_t remapped = 0u, cleared = 0u;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t invBase =
            kPoolHeadWire + static_cast<std::size_t>(i) * stride + kPoolInvOff;
        for (int s = 0; s < kInvSlots; ++s) {
            const std::size_t off =
                invBase + static_cast<std::size_t>(s) * kItemSlotWire;
            const std::uint32_t raw =
                static_cast<std::uint32_t>(blob[off + 0]) |
                (static_cast<std::uint32_t>(blob[off + 1]) << 8) |
                (static_cast<std::uint32_t>(blob[off + 2]) << 16) |
                (static_cast<std::uint32_t>(blob[off + 3]) << 24);
            if (raw == 0u) continue;
            const ItemId oldId = static_cast<ItemId>(raw);
            const ItemId newId = remap_item_id(oldId, remap);
            if (newId == oldId) continue;
            const std::uint32_t nb = item_bits(newId);
            blob[off + 0] = static_cast<std::uint8_t>(nb & 0xFFu);
            blob[off + 1] = static_cast<std::uint8_t>((nb >> 8) & 0xFFu);
            blob[off + 2] = static_cast<std::uint8_t>((nb >> 16) & 0xFFu);
            blob[off + 3] = static_cast<std::uint8_t>((nb >> 24) & 0xFFu);
            if (newId == kInvalidItem) {
                blob[off + 4] = 0u;
                blob[off + 5] = 0u;
                blob[off + 6] = static_cast<std::uint8_t>(kChargeNew & 0xFFu);
                blob[off + 7] = static_cast<std::uint8_t>((kChargeNew >> 8) & 0xFFu);
                ++cleared;
            } else {
                ++remapped;
            }
        }
    }
    if (remapped > 0u || cleared > 0u) {
        std::fprintf(stderr,
                     "[save] poolBlob inventory remapped %u slots, cleared %u removed\n",
                     static_cast<unsigned>(remapped),
                     static_cast<unsigned>(cleared));
    }
}

void sanitize_pool_blob(std::vector<std::uint8_t>& blob) {
    if (blob.empty()) return;
    std::uint32_t count = 0u;
    std::size_t stride = 0u;
    if (!parse_pool_blob_header(blob, count, stride)) return;
    std::uint32_t badNeeds = 0u;
    std::uint32_t badSlots = 0u;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t rowBase =
            kPoolHeadWire + static_cast<std::size_t>(i) * stride;
        const std::size_t needsBase = rowBase + kPoolNeedsOff;
        for (std::size_t f = 0; f < 6u; ++f) {
            const std::size_t fOff = needsBase + f * 4u;
            const std::uint32_t bits =
                static_cast<std::uint32_t>(blob[fOff + 0]) |
                (static_cast<std::uint32_t>(blob[fOff + 1]) << 8) |
                (static_cast<std::uint32_t>(blob[fOff + 2]) << 16) |
                (static_cast<std::uint32_t>(blob[fOff + 3]) << 24);
            float fv = 0.0f;
            std::memcpy(&fv, &bits, sizeof(fv));
            if (!std::isfinite(fv)) {
                blob[fOff + 0] = 0u;
                blob[fOff + 1] = 0u;
                blob[fOff + 2] = 0u;
                blob[fOff + 3] = 0u;
                ++badNeeds;
            }
        }
        blob[needsBase + 24u] = blob[needsBase + 24u] ? 1u : 0u;
        const std::size_t invBase = rowBase + kPoolInvOff;
        for (int s = 0; s < kInvSlots; ++s) {
            const std::size_t off =
                invBase + static_cast<std::size_t>(s) * kItemSlotWire;
            const std::uint32_t raw =
                static_cast<std::uint32_t>(blob[off + 0]) |
                (static_cast<std::uint32_t>(blob[off + 1]) << 8) |
                (static_cast<std::uint32_t>(blob[off + 2]) << 16) |
                (static_cast<std::uint32_t>(blob[off + 3]) << 24);
            const std::uint16_t cnt = static_cast<std::uint16_t>(
                static_cast<std::uint32_t>(blob[off + 4]) |
                (static_cast<std::uint32_t>(blob[off + 5]) << 8));
            if (raw == 0u) {
                if (cnt != 0u) {
                    blob[off + 4] = 0u;
                    blob[off + 5] = 0u;
                    blob[off + 6] = static_cast<std::uint8_t>(kChargeNew & 0xFFu);
                    blob[off + 7] = static_cast<std::uint8_t>((kChargeNew >> 8) & 0xFFu);
                    ++badSlots;
                }
                continue;
            }
            if (!item_valid(static_cast<ItemId>(raw)) || cnt == 0u) {
                blob[off + 0] = 0u;
                blob[off + 1] = 0u;
                blob[off + 2] = 0u;
                blob[off + 3] = 0u;
                blob[off + 4] = 0u;
                blob[off + 5] = 0u;
                blob[off + 6] = static_cast<std::uint8_t>(kChargeNew & 0xFFu);
                blob[off + 7] = static_cast<std::uint8_t>((kChargeNew >> 8) & 0xFFu);
                ++badSlots;
            }
        }
    }
    if (badNeeds > 0u || badSlots > 0u) {
        std::fprintf(stderr,
                     "[save] poolBlob sanitized %u non-finite needs, %u invalid slots\n",
                     static_cast<unsigned>(badNeeds),
                     static_cast<unsigned>(badSlots));
    }
}

} // namespace

std::size_t item_dict_wire_bytes() {
    std::size_t total = 0u;
    for (std::size_t i = 0; i < kItemCount; ++i) {
        const char* s = kItemIdStrs[i];
        const std::size_t len = s ? std::strlen(s) : 0u;
        total += 1u + (len > 255u ? 255u : len);
    }
    return total;
}

std::uint32_t item_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kItemCount; ++i) h = fnv1a_cstr(h, kItemIdStrs[i]);
    return h;
}

std::uint32_t mob_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kMobKindCount; ++i) h = fnv1a_cstr(h, kMobTokens[i]);
    return h;
}

std::uint32_t row_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kEffectCount; ++i) h = fnv1a_cstr(h, kEffectIds[i]);
    for (std::size_t i = 0; i < kPerkCount; ++i) h = fnv1a_cstr(h, kPerkIds[i]);
    for (std::size_t i = 0; i < kQuestCount; ++i) h = fnv1a_cstr(h, kQuestIds[i]);
    for (std::size_t i = 0; i < kCraftMaterials; ++i) h = fnv1a_cstr(h, kCraftAxisIds[i]);
    for (std::size_t i = 0; i < kActionCount; ++i) h = fnv1a_cstr(h, kActionIds[i]);
    for (std::size_t i = 0; i < kVerbCount; ++i) h = fnv1a_cstr(h, kVerbIds[i]);
    return h;
}

std::uint32_t floor_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kMatCount; ++i) h = fnv1a_cstr(h, kMatNames[i]);
    for (std::size_t i = 0; i < kPropCount; ++i) h = fnv1a_cstr(h, kPropIds[i]);
    for (std::size_t i = 0; i < kInteractCount; ++i) h = fnv1a_cstr(h, kInteractIds[i]);
    for (std::size_t i = 0; i < kLightCount; ++i) h = fnv1a_cstr(h, kLightIds[i]);
    for (std::size_t i = 0; i < kContainerKindCount; ++i) h = fnv1a_cstr(h, kContainerDefs[i].id);
    for (std::size_t i = 0; i < kFloorKindCount; ++i) h = fnv1a_cstr(h, kFloorKindNames[i]);
    return h ^ item_table_fingerprint() ^ (mob_table_fingerprint() * 0x01000193u);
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
        case SaveError::RowTableChanged:   return "data/{effects,perks,quests,craft_axes,actions,verbs}.csv rows changed";
        case SaveError::FloorTableChanged: return "data/{materials,props,interactables,lights,containers,floors,items,mobs}.csv rows changed";
        default:                           return "unknown save error";
    }
}

static_assert(sizeof(SaveHeader) == kSaveHeaderWire,
              "SaveHeader happens to have no padding; if that changes, the wire size "
              "stays kSaveHeaderWire and only this assert needs relaxing");
static_assert(kLedgerWire == 4 + 1);
static_assert(kNeedsWire == 6 * 4 + 1);
static_assert(kInventoryWire == 64 * 8);
static_assert(kRangedWire == 16);
static_assert(kCombatSaveWire == 75); // + kActingWire 54 (три окна по 18 Б)
static_assert(kActingWire == 54);
static_assert(kSamosborWire == 17);
static_assert(kFastTravelWire == 32);
// The wire size and the runtime footprint of the unlock set must not drift apart:
// widening kFloorSlots changes the struct and would silently change the format.
static_assert(FastTravelState::wire_bytes() == kFastTravelWire);
static_assert(kSaveFixedWire ==
              kClockWire + kLedgerWire + kPlayerWire + kCraftingWire +
                  kCombatSaveWire + kEffectWire + kSamosborWire +
                  kFastTravelWire);
static_assert(kFactionWire == 36);
static_assert(kSaveHeaderWire + kSaveFixedWire + kFactionWire ==
              801 + kCraftingWire + kEffectWire);

static_assert(sizeof(Inventory) == 512, "the 8x8 grid is 64 x 8 B ([inventory.h])");

void save_write(const SaveState& st, std::vector<std::uint8_t>& out) {
    std::vector<std::uint8_t> body;
    body.reserve(save_bytes_for(st.poolBlob.size(), st.macroBlob.size(),
                                st.facts.size(), st.instances.size(),
                                st.desires.size()) -
                 kSaveHeaderWire);
    Writer bw(body);
    bw.u64(st.simTick);
    visit_ledger(bw, st.ledger);
    visit_player(bw, st.player);
    {
        const std::size_t at = body.size();
        body.resize(at + kCraftingWire);
        craft_write(st.craft, body.data() + at);
    }
    bw.u8(st.hasRanged);
    visit_ranged(bw, st.ranged);
    bw.u32(st.kills);
    visit_acting(bw, st.acting);
    visit_effects(bw, st.effects);
    visit_samosbor(bw, st.samosbor);
    for (std::size_t i = 0; i < kFastTravelWire; ++i) bw.u8(st.fastTravel.raw()[i]);
    body.insert(body.end(), st.poolBlob.begin(), st.poolBlob.end());
    body.insert(body.end(), st.macroBlob.begin(), st.macroBlob.end());
    for (std::size_t i = 0; i < kFactionWire; ++i)
        bw.u8(static_cast<std::uint8_t>(st.factions.v[i]));
    for (const Fact& f : st.facts) visit_fact(bw, f);
    for (const ItemInstance& r : st.instances) {
        bw.u16(r.row);
        bw.u8(static_cast<std::uint8_t>(r.bound.kind));
        bw.i16(r.bound.floor);
        bw.u32(r.bound.id);
    }
    for (const Desire& d : st.desires) {
        bw.u64(d.since);
        bw.u32(d.customer);
        bw.u32(d.executor);
        bw.u8(static_cast<std::uint8_t>(d.target.kind));
        bw.i16(d.target.floor);
        bw.u32(d.target.id);
        bw.u16(d.amount);
        bw.u8(d.quest);
        bw.u32(d.debt);
    }
    write_item_dict(bw);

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
    h.poolBytes = static_cast<std::uint32_t>(st.poolBlob.size());
    h.macroBytes = static_cast<std::uint32_t>(st.macroBlob.size());
    h.instanceCount = static_cast<std::uint32_t>(st.instances.size());
    h.desireCount = static_cast<std::uint32_t>(st.desires.size());
    h.ledgerBytes = static_cast<std::uint16_t>(sizeof(RunLedger));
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
    if (h.version != kSaveVersion && h.version != kSaveVersionPrev)
        return fail(SaveError::BadVersion);
    const bool hasDict = (h.version == kSaveVersion);

    if (!hasDict) {
        if (h.itemCount != static_cast<std::uint32_t>(kItemCount))
            return fail(SaveError::ItemCountMismatch);
    } else if (h.itemCount == 0u || h.itemCount > 0xFFFFu) {
        return fail(SaveError::ItemCountMismatch);
    }
    if (h.mobKindCount != static_cast<std::uint32_t>(kMobKindCount))
        return fail(SaveError::MobCountMismatch);
    if (!hasDict && h.itemFingerprint != item_table_fingerprint())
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
    if (h.poolBytes > kMaxPoolBytes) return fail(SaveError::SizeMismatch);
    if (h.macroBytes > kMaxMacroBytes) return fail(SaveError::SizeMismatch);
    if (h.factCount > Chronicle::kCapacity) return fail(SaveError::SizeMismatch);
    if (h.instanceCount > kItemInstanceCap) return fail(SaveError::SizeMismatch);
    if (h.desireCount > kDesireCap) return fail(SaveError::SizeMismatch);

    const std::size_t savedCraftKnownWords =
        (static_cast<std::size_t>(h.itemCount) + 63u) / 64u;
    const std::size_t savedCraftWire =
        hasDict ? (savedCraftKnownWords * 8u + kCraftMaterials * 4u)
                : kCraftingWire;
    const std::size_t baseFixed =
        (kSaveFixedWire - kCraftingWire) + savedCraftWire + kFactionWire +
        static_cast<std::size_t>(h.poolBytes) +
        static_cast<std::size_t>(h.macroBytes) +
        static_cast<std::size_t>(h.factCount) * kFactWire +
        static_cast<std::size_t>(h.instanceCount) * kItemInstanceWire +
        static_cast<std::size_t>(h.desireCount) * kDesireWire;
    if (!hasDict) {
        if (static_cast<std::size_t>(h.payloadBytes) != baseFixed)
            return fail(SaveError::SizeMismatch);
    } else if (static_cast<std::size_t>(h.payloadBytes) < baseFixed) {
        return fail(SaveError::SizeMismatch);
    }
    if (n - kSaveHeaderWire < static_cast<std::size_t>(h.payloadBytes))
        return fail(SaveError::TooShort);
    if (n - kSaveHeaderWire != static_cast<std::size_t>(h.payloadBytes))
        return fail(SaveError::SizeMismatch);
    if (crc32(bytes + kSaveHeaderWire, h.payloadBytes) != h.payloadCrc)
        return fail(SaveError::BadChecksum);

    std::vector<std::uint16_t> itemRemap;
    bool needRemap = false;
    if (hasDict) {
        SaveError dictErr = SaveError::None;
        if (!read_item_dict(bytes + kSaveHeaderWire + baseFixed,
                            static_cast<std::size_t>(h.payloadBytes) - baseFixed,
                            h.itemCount, h.itemFingerprint, itemRemap,
                            needRemap, dictErr))
            return fail(dictErr);
    }

    SaveState tmp;
    Reader r(bytes + kSaveHeaderWire, baseFixed);
    r.u64(tmp.simTick);
    visit_ledger(r, tmp.ledger);
    visit_player(r, tmp.player);
    if (!hasDict || (!needRemap && savedCraftKnownWords == kCraftKnownWords)) {
        const std::size_t pos = r.at();
        if (baseFixed < pos + kCraftingWire) return fail(SaveError::TooShort);
        if (!craft_read(bytes + kSaveHeaderWire + pos, kCraftingWire, tmp.craft))
            return fail(SaveError::TooShort);
        r.skip(kCraftingWire);
    } else {
        std::vector<std::uint64_t> oldKnown(savedCraftKnownWords, 0ull);
        for (std::size_t w = 0; w < savedCraftKnownWords; ++w) {
            std::uint32_t lo = 0u, hi = 0u;
            r.u32(lo);
            r.u32(hi);
            oldKnown[w] = static_cast<std::uint64_t>(lo) |
                          (static_cast<std::uint64_t>(hi) << 32);
        }
        tmp.craft = CraftingState{};
        for (std::size_t i = 0; i < kCraftMaterials; ++i) {
            std::uint32_t v = 0u;
            r.u32(v);
            tmp.craft.mat[i] = v > kCraftMaterialMax ? kCraftMaterialMax : v;
        }
        for (std::uint32_t oldRow = 1u; oldRow <= h.itemCount; ++oldRow) {
            const std::size_t oldBit = static_cast<std::size_t>(oldRow - 1u);
            if ((oldKnown[oldBit >> 6] & (1ull << (oldBit & 63u))) == 0ull)
                continue;
            const std::uint16_t newRow = itemRemap[oldRow];
            if (newRow == 0u || newRow > kCraftRecipeCount) continue;
            const std::size_t newBit = static_cast<std::size_t>(newRow - 1u);
            if ((newBit >> 6) < kCraftKnownWords)
                tmp.craft.known[newBit >> 6] |= (1ull << (newBit & 63u));
        }
    }
    r.u8(tmp.hasRanged);
    visit_ranged(r, tmp.ranged);
    r.u32(tmp.kills);
    visit_acting(r, tmp.acting);
    visit_effects(r, tmp.effects);
    visit_samosbor(r, tmp.samosbor);
    for (std::size_t i = 0; i < kFastTravelWire; ++i) r.u8(tmp.fastTravel.raw()[i]);
    {
        const std::uint8_t* pool = bytes + kSaveHeaderWire + r.at();
        r.skip(static_cast<std::size_t>(h.poolBytes));
        const std::uint8_t* macro = bytes + kSaveHeaderWire + r.at();
        r.skip(static_cast<std::size_t>(h.macroBytes));
        if (!r.ok()) return fail(SaveError::TooShort);
        tmp.poolBlob.assign(pool, pool + h.poolBytes);
        if (!validate_pool_blob(tmp.poolBlob))
            return fail(SaveError::SizeMismatch);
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
        if (tmp.facts[i].kind >= kVerbCount) {
            std::fprintf(stderr,
                         "[save] fact %u has invalid verb kind %u (max %zu)\n",
                         i, static_cast<unsigned>(tmp.facts[i].kind),
                         kVerbCount);
            return fail(SaveError::SizeMismatch);
        }
    }
    tmp.instances.resize(h.instanceCount);
    for (ItemInstance& row : tmp.instances) {
        std::uint8_t kind = 0;
        r.u16(row.row);
        r.u8(kind);
        r.i16(row.bound.floor);
        r.u32(row.bound.id);
        if (kind >= static_cast<std::uint8_t>(ObjectKind::Count) || row.row == 0 ||
            row.row > h.itemCount) {
            std::fprintf(stderr,
                         "[save] invalid item instance (kind=%u row=%u)\n",
                         static_cast<unsigned>(kind),
                         static_cast<unsigned>(row.row));
            return fail(SaveError::SizeMismatch);
        }
        if (needRemap) row.row = itemRemap[row.row];
        row.bound.kind = static_cast<ObjectKind>(kind);
    }
    tmp.desires.reserve(h.desireCount);
    for (std::uint32_t di = 0; di < h.desireCount; ++di) {
        Desire d{};
        std::uint8_t kind = 0;
        r.u64(d.since);
        r.u32(d.customer);
        r.u32(d.executor);
        r.u8(kind);
        r.i16(d.target.floor);
        r.u32(d.target.id);
        r.u16(d.amount);
        r.u8(d.quest);
        r.u32(d.debt);
        if (kind != static_cast<std::uint8_t>(ObjectKind::Item) || d.target.id == 0 ||
            d.target.id > h.itemCount || d.quest >= kQuestCount) {
            std::fprintf(stderr,
                         "[save] invalid desire (kind=%u target=%u quest=%u)\n",
                         static_cast<unsigned>(kind),
                         static_cast<unsigned>(d.target.id),
                         static_cast<unsigned>(d.quest));
            return fail(SaveError::SizeMismatch);
        }
        if (needRemap) {
            const std::uint16_t newRow = itemRemap[d.target.id];
            if (newRow == 0u) {
                std::fprintf(stderr,
                             "[save] desire target row %u removed from items.csv — dropped\n",
                             static_cast<unsigned>(d.target.id));
                continue;
            }
            d.target.id = newRow;
        }
        d.target.kind = ObjectKind::Item;
        tmp.desires.push_back(d);
    }
    if (!r.ok()) return fail(SaveError::TooShort);
    if (r.at() != baseFixed)
        return fail(SaveError::SizeMismatch);

    if (needRemap) {
        remap_inventory(tmp.player.inv, itemRemap);
        for (int hIdx = 0; hIdx < 2; ++hIdx)
            tmp.ranged.hand[hIdx].weapon =
                remap_item_id(tmp.ranged.hand[hIdx].weapon, itemRemap);
        for (std::size_t i = 0; i < kActSlotCount; ++i)
            tmp.acting.slot[i].item =
                remap_item_id(tmp.acting.slot[i].item, itemRemap);
        remap_pool_blob(tmp.poolBlob, itemRemap);
    }

    sanitize_pool_blob(tmp.poolBlob);
    sanitize_needs(tmp.player.clock);
    tmp.player.clock.seeded = tmp.player.clock.seeded ? 1u : 0u;
    tmp.hasRanged = tmp.hasRanged ? 1u : 0u;
    sanitize_inventory(tmp.player.inv, "player.inv");
    sanitize_equipped(tmp.player.eq, tmp.player.inv);
    if (tmp.player.cx >= kMacroDim || tmp.player.cy >= kMacroDim ||
        tmp.player.cz >= kMacroDim) {
        std::fprintf(stderr,
                     "[save] player cell (%u,%u,%u) out of grid — wrapped\n",
                     static_cast<unsigned>(tmp.player.cx),
                     static_cast<unsigned>(tmp.player.cy),
                     static_cast<unsigned>(tmp.player.cz));
        tmp.player.cx = static_cast<std::uint8_t>(wrap_macro(tmp.player.cx));
        tmp.player.cy = static_cast<std::uint8_t>(wrap_macro(tmp.player.cy));
        tmp.player.cz = static_cast<std::uint8_t>(wrap_macro(tmp.player.cz));
    }
    for (int hIdx = 0; hIdx < 2; ++hIdx) {
        GunHand& gh = tmp.ranged.hand[hIdx];
        if (gh.weapon != kInvalidItem && !item_valid(gh.weapon)) {
            std::fprintf(stderr,
                         "[save] ranged.hand[%d]: invalid item id %u — cleared\n",
                         hIdx, static_cast<unsigned>(item_bits(gh.weapon)));
            gh = GunHand{};
        }
    }
    for (std::size_t i = 0; i < kActSlotCount; ++i) {
        ActWindow& w = tmp.acting.slot[i];
        if (w.durTicks == 0u) {
            if (w.action >= kActionCount) {
                w = {};
                continue;
            }
        } else {
            if (w.action >= kActionCount) {
                std::fprintf(stderr,
                             "[save] acting.slot[%zu]: invalid action %u — cleared\n",
                             i, static_cast<unsigned>(w.action));
                w = {};
                continue;
            }
            if (w.applyTicks > w.durTicks ||
                (w.applied == 0u && act_is_flow(w) && w.applyTicks >= w.durTicks)) {
                std::fprintf(stderr,
                             "[save] acting.slot[%zu]: flow without room (apply %u >= dur %u) — "
                             "cleared\n",
                             i, static_cast<unsigned>(w.applyTicks),
                             static_cast<unsigned>(w.durTicks));
                w = {};
                continue;
            }
        }
        if (w.item != kInvalidItem && !item_valid(w.item)) {
            std::fprintf(stderr,
                         "[save] acting.slot[%zu]: invalid item id %u — cleared\n",
                         i, static_cast<unsigned>(item_bits(w.item)));
            w.item = kInvalidItem;
        }
        w.applied = w.applied ? 1u : 0u;
    }
    if (tmp.samosbor.phase >= static_cast<std::uint8_t>(SamosborPhase::Count)) {
        std::fprintf(stderr,
                     "[save] samosbor.phase %u out of range — reset to Idle\n",
                     static_cast<unsigned>(tmp.samosbor.phase));
        tmp.samosbor.phase = static_cast<std::uint8_t>(SamosborPhase::Idle);
        tmp.samosbor.phaseMs = 0u;
        tmp.samosbor.phaseTotalMs = 0u;
        tmp.samosbor.sealed = false;
    }
    if (tmp.samosbor.variant >= kSamosborVariantCount) {
        std::fprintf(stderr,
                     "[save] samosbor.variant %u out of range — reset to Classic\n",
                     static_cast<unsigned>(tmp.samosbor.variant));
        tmp.samosbor.variant = 0u;
    }

    st = std::move(tmp);
    return true;
}

std::size_t spawn_debris_records(Registry& reg, LayerId layer, int floorNumber,
                                 const DebrisRecord* recs, std::size_t n) {
    // Сперва снос: повторная загрузка резидентного этажа удвоила бы обломки; PropOf — своя секция
    std::vector<Entity> stale;
    for (auto e : reg.view<const RigidBody, const Transform>()) {
        if (reg.all_of<Corpse>(e) || reg.all_of<Container>(e)) continue;
        if (reg.all_of<BodySegment>(e)) continue;
        if (reg.any_of<PropOf, Pickup>(e)) continue;
        if (reg.get<const Transform>(e).layer == layer) stale.push_back(e);
    }
    for (Entity e : stale) reg.destroy(e);

    if (!recs || n == 0) return 0;
    const std::int16_t f = static_cast<std::int16_t>(floorNumber);
    std::size_t made = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const DebrisRecord& rec = recs[i];
        if (rec.floor != f) continue;
        if (!valid_world_pos(rec.pos) || !valid_half_extents(rec.half) ||
            !valid_colour(rec.colour) || !std::isfinite(rec.massKg) ||
            !std::isfinite(rec.restitution) || !std::isfinite(rec.friction) ||
            rec.massKg <= 0.0f || rec.massKg > 1e6f) {
            std::fprintf(stderr,
                         "[save] spawn_debris_records[%zu]: invalid geometry/mass — skipped\n",
                         i);
            continue;
        }
        const float rest = rec.restitution < 0.0f
                               ? 0.0f
                               : (rec.restitution > 1.0f ? 1.0f : rec.restitution);
        const float fric = rec.friction < 0.0f
                               ? 0.0f
                               : (rec.friction > 2.0f ? 2.0f : rec.friction);
        Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{rec.pos, layer});
        reg.emplace<AABB>(e, AABB{rec.half});
        reg.emplace<Renderable>(e, Renderable{rec.colour});
        reg.emplace<Velocity>(e);
        reg.emplace<DynamicBodyTag>(e);
        if (rec.sphere)
            rigid_attach_sphere(reg, e, rec.half.x, rec.massKg, rest, fric);
        else
            rigid_attach_box(reg, e, rec.half, rec.massKg, rest, fric);
        ++made;
    }
    return made;
}

std::size_t spawn_corpse_records(Registry& reg, LayerId layer, int floorNumber,
                                 const CorpseRecord* recs, std::size_t n,
                                 const GravityFrame& gf) {
    std::vector<Entity> stale;
    for (auto e : reg.view<const Corpse, const Transform>()) {
        if (reg.get<const Transform>(e).layer == layer) stale.push_back(e);
    }
    destroy_body_segments(reg, stale);
    for (Entity e : stale) reg.destroy(e);

    if (!recs || n == 0) return 0;
    const std::int16_t f = static_cast<std::int16_t>(floorNumber);
    std::size_t made = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const CorpseRecord& rec = recs[i];
        if (rec.floor != f) continue;
        if (!valid_world_pos(rec.pos) || !valid_half_extents(rec.half) ||
            !valid_colour(rec.colour)) {
            std::fprintf(stderr,
                         "[save] spawn_corpse_records[%zu]: invalid pos/half — skipped\n",
                         i);
            continue;
        }
        std::uint8_t mobKind = rec.mobKind;
        if (mobKind != 0xFFu && static_cast<std::size_t>(mobKind) >= kMobKindCount) {
            std::fprintf(stderr,
                         "[save] spawn_corpse_records[%zu]: unknown mobKind %u (max %zu) — reset to NPC\n",
                         i, static_cast<unsigned>(mobKind), kMobKindCount);
            mobKind = 0xFFu;
        }
        Entity e = reg.create();
        Transform tr;
        tr.pos = rec.pos;
        tr.layer = layer;
        reg.emplace<Transform>(e, tr);
        reg.emplace<AABB>(e, AABB{rec.half});
        reg.emplace<Renderable>(e, Renderable{rec.colour});
        Corpse c;
        c.mobKind = mobKind;
        c.searched = rec.searched != 0;
        c.bodyHalf = rec.half;
        reg.emplace<Corpse>(e, c);
        Container box{};
        box.inv = rec.inv;
        sanitize_inventory(box.inv, "corpse.inv");
        reg.emplace<Container>(e, box);
        reg.emplace<Velocity>(e);
        reg.emplace<PropFallMode>(e, PropFallMode::RagdollRoll);
        reg.emplace<DynamicBodyTag>(e);
        if (rec.lookSex != 0)
            reg.emplace<Appearance>(e, appearance_of(rec.lookSex, rec.lookAge,
                                                     rec.lookFaction,
                                                     rec.lookSeed));
        spawn_form_segments(reg, e, FormId::Humanoid, rec.half, Mass{}.kg,
                            kFleshRestitution, kFleshFriction, gf,
                            vec3{0.0f, 0.0f, 0.0f});
        bool hasLoot = false;
        for (int s = 0; s < kInvSlots && !hasLoot; ++s)
            hasLoot = box.inv.slots[s].item != kInvalidItem && box.inv.slots[s].count > 0;
        reg.emplace<Interactable>(
            e, Interactable{Interactable::Kind::Corpse,
                            hasLoot || rec.searched == 0});
        ++made;
    }
    return made;
}

std::size_t gather_floor_entities(Registry& reg, LayerId layer, int floorNumber,
                                  FloorEntityState& out,
                                  const FloorRooms* rooms) {
    out = FloorEntityState{};
    // floor в записях трупов/обломков — этикетка спавнеров (они фильтруют по
    // ней при применении); у пропов/лута этажность даёт сам файл.
    const std::int16_t f = static_cast<std::int16_t>(floorNumber);
    for (auto e : reg.view<const PropOf, const Transform>()) {
        // Взведённые заряды / гранаты в полёте — транзиент боя, не снимок.
        if (reg.all_of<ChargeArmed>(e)) continue;
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        if (reg.all_of<Corpse>(e)) continue; // труп — своя секция
        PropRecord rec;
        rec.propId = static_cast<std::uint16_t>(reg.get<const PropOf>(e).id);
        rec.pos = t.pos;
        if (const PropMesh* pm = reg.try_get<PropMesh>(e)) {
            rec.q = pm->q;
            rec.meshFlags = pm->flags;
        }
        if (const SubVoxelAnchor* a = reg.try_get<SubVoxelAnchor>(e))
            rec.anchor = *a;
        if (!reg.all_of<StaticPropTag>(e)) {
            rec.flags |= kPropRecDetached;
            // Ориентация лежащего тела — честный снимок (v4): без неё
            // загрузка ставила упавший проп стоймя.
            if (const RigidBody* rb = reg.try_get<RigidBody>(e))
                rec.q = rb->q;
        }
        if (const Interactable* ia = reg.try_get<Interactable>(e)) {
            if (!ia->active) rec.flags |= kPropRecInactive;
            const InteractId iid = interact_valid(ia->row)
                                       ? ia->row
                                       : interact_id_by_kind(ia->kind);
            if (interact_valid(iid))
                rec.interactId = static_cast<std::uint16_t>(iid);
        }
        if (const Container* box = reg.try_get<Container>(e)) {
            rec.flags |= kPropRecHasContainer;
            rec.box = *box;
        }
        rec.needItem = need_item_of(reg, e);
        if (const DoorRef* dr = reg.try_get<DoorRef>(e))
            rec.doorGroup = dr->group;
        if (const PropLight* pl = reg.try_get<PropLight>(e))
            rec.lightId = pl->lightId;
        out.props.push_back(rec);
    }
    for (auto e : reg.view<const Corpse, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        const Corpse& c = reg.get<const Corpse>(e);
        CorpseRecord rec;
        rec.floor = f;
        rec.pos = t.pos;
        if (const Renderable* rr = reg.try_get<Renderable>(e))
            rec.colour = rr->color;
        // Силуэт ЖИВОГО тела, а не AABB корня: тот — габарит таза после
        // сборки формы, и пересборка из него давала труп-карлик (Corpse).
        rec.half = c.bodyHalf;
        rec.mobKind = c.mobKind;
        rec.searched = c.searched ? 1 : 0;
        if (const Appearance* ap = reg.try_get<const Appearance>(e)) {
            rec.lookSex = ap->sex;
            rec.lookAge = ap->age;
            rec.lookFaction = ap->faction;
            rec.lookSeed = ap->seed;
        }
        if (const Container* box = reg.try_get<const Container>(e))
            rec.inv = box->inv;
        out.corpses.push_back(rec);
    }
    for (auto e : reg.view<const Pickup, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        const Pickup& p = reg.get<const Pickup>(e);
        PickupRecord rec;
        rec.item = p.item;
        rec.count = p.count;
        rec.charge = p.charge;
        rec.pos = t.pos;
        if (const RigidBody* rb = reg.try_get<const RigidBody>(e)) rec.q = rb->q;
        out.pickups.push_back(rec);
    }
    for (auto e : reg.view<const RigidBody, const Transform>()) {
        if (reg.all_of<Corpse>(e) || reg.all_of<Container>(e)) continue;
        if (reg.all_of<BodySegment>(e)) continue;
        if (reg.any_of<PropOf, Pickup>(e)) continue;
        // Заряды в полёте (догорающий фитиль) — транзиент боя, не снимок этажа.
        if (reg.all_of<ChargeArmed>(e)) continue;
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        const RigidBody& rb = reg.get<const RigidBody>(e);
        DebrisRecord rec;
        rec.floor = f;
        rec.pos = t.pos;
        rec.half = reg.all_of<AABB>(e) ? reg.get<AABB>(e).half
                                       : vec3{rb.radius, rb.radius, rb.radius};
        if (const Renderable* rr = reg.try_get<Renderable>(e))
            rec.colour = rr->color;
        rec.massKg = 1.0f / (rb.invMass > 1e-9f ? rb.invMass : 1.0f);
        rec.restitution = rb.restitution;
        rec.friction = rb.friction;
        rec.sphere = reg.all_of<ContactForm>(e) ? 0 : 1;
        out.debris.push_back(rec);
    }
    if (rooms != nullptr) {
        const std::size_t nRooms = rooms->records.size();
        for (std::size_t i = 0; i < nRooms; ++i) {
            const auto& rec = rooms->records[i];
            const std::uint16_t baseOwner =
                (i < rooms->features.size()) ? rooms->features[i].baseOwner : 0u;
            if (rec.rep != 0 || rec.owner != baseOwner) {
                RoomDelta d{};
                d.roomId = static_cast<std::uint16_t>(i + 1);
                d.rep = rec.rep;
                d.owner = rec.owner;
                out.roomDeltas.push_back(d);
            }
        }
    }
    return out.props.size() + out.corpses.size() + out.pickups.size() +
           out.debris.size();
}

std::size_t spawn_prop_records(Registry& reg, const World& world, LayerId layer,
                               const PropRecord* recs, std::size_t n,
                               EventBus& bus) {
    // Destroy-first по PropOf (идемпотентность F9 на резидентный этаж) —
    // покрывает и статику, и сорванные; трупы не PropOf и не задеваются.
    std::vector<Entity> stale;
    for (auto e : reg.view<const PropOf, const Transform>())
        if (reg.get<const Transform>(e).layer == layer) stale.push_back(e);
    for (Entity e : stale) reg.destroy(e);

    if (!recs || n == 0) return 0;
    std::size_t made = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const PropRecord& rec = recs[i];
        if (!valid_world_pos(rec.pos)) {
            std::fprintf(stderr,
                         "[save] spawn_prop_records[%zu]: non-finite pos — skipped\n",
                         i);
            continue;
        }
        const PropId pid = static_cast<PropId>(rec.propId);
        if (!prop_valid(pid)) {
            std::fprintf(stderr,
                         "[save] spawn_prop_records[%zu]: unknown propId %u (max %zu) — skipped\n",
                         i, static_cast<unsigned>(rec.propId), kPropCount);
            continue;
        }
        const bool anchorValid = valid_anchor_bounds(rec.anchor);
        SubVoxelAnchor anchor = rec.anchor;
        if (!anchorValid) {
            std::fprintf(stderr,
                         "[save] spawn_prop_records[%zu]: invalid anchor (%u,%u,%u face=%u) — detaching\n",
                         i, static_cast<unsigned>(rec.anchor.subX),
                         static_cast<unsigned>(rec.anchor.subY),
                         static_cast<unsigned>(rec.anchor.subZ),
                         static_cast<unsigned>(rec.anchor.face));
            anchor = SubVoxelAnchor{};
        }
        // Гейт якоря выключен: судьбу записи решает проба ниже, потеря вещи молчанием запрещена
        Entity e = spawn_prop_from_id(reg, world, rec.pos, anchor, pid, layer,
                                      0.0f, /*flags*/ 0, /*gateAnchor=*/false);
        if (e == entt::null) {
            std::fprintf(stderr,
                         "[save] spawn_prop_records[%zu]: failed to spawn propId %u\n",
                         i, static_cast<unsigned>(rec.propId));
            continue;
        }
        if (rec.interactId != kNoInteractId) {
            const InteractId iid = static_cast<InteractId>(rec.interactId);
            if (interact_valid(iid)) {
                attach_prop_interact(reg, e, iid);
            } else {
                std::fprintf(stderr,
                             "[save] spawn_prop_records[%zu]: unknown interactId %u (max %u) — skipped\n",
                             i, static_cast<unsigned>(rec.interactId),
                             static_cast<unsigned>(kInteractCount));
            }
        }
        if (rec.needItem != kInvalidItem) {
            if (item_valid(rec.needItem)) {
                reg.emplace_or_replace<NeedItem>(e, NeedItem{rec.needItem});
            } else {
                std::fprintf(stderr,
                             "[save] spawn_prop_records[%zu]: invalid needItem %u — cleared\n",
                             i, static_cast<unsigned>(item_bits(rec.needItem)));
            }
        }
        if (rec.lightId != kNoLightId) {
            const LightId lid = static_cast<LightId>(rec.lightId);
            if (light_valid(lid)) {
                attach_prop_light(reg, e, lid);
            } else {
                std::fprintf(stderr,
                             "[save] spawn_prop_records[%zu]: unknown lightId %u (max %u) — skipped\n",
                             i, static_cast<unsigned>(rec.lightId),
                             static_cast<unsigned>(kLightCount));
            }
        }
        quat cleanQ{};
        const bool qValid = sanitize_quat(rec.q, cleanQ);
        if (PropMesh* pm = reg.try_get<PropMesh>(e)) {
            // attach_prop_light вклеил мерцание из таблицы, но запись хранит точное поле
            pm->flags = rec.meshFlags;
            if (qValid) pm->q = cleanQ;
        }
        if (rec.flags & kPropRecInactive)
            if (Interactable* ia = reg.try_get<Interactable>(e))
                ia->active = false;
        if (rec.flags & kPropRecHasContainer) {
            Container sanitized = rec.box;
            if (sanitized.kind >= kContainerKindCount) {
                std::fprintf(stderr,
                             "[save] spawn_prop_records[%zu]: invalid container kind %u — reset\n",
                             i, static_cast<unsigned>(sanitized.kind));
                sanitized.kind = 0u;
            }
            sanitize_inventory(sanitized.inv, "prop.box.inv");
            Container& box = reg.emplace_or_replace<Container>(e, sanitized);
            if (box.opened) (void)container_mark_opened(reg, e, box);
        }
        if (rec.doorGroup != 0xFFFFFFFFu)
            reg.emplace_or_replace<DoorRef>(e, DoorRef{rec.doorGroup});
        ++made;
        const bool shouldDetach = (rec.flags & kPropRecDetached) ||
                                  !anchorValid || !anchor_alive(world, anchor);
        if (shouldDetach) prop_detach(reg, e, bus);
        if ((rec.flags & kPropRecDetached) && qValid)
            if (RigidBody* rb = reg.try_get<RigidBody>(e)) rb->q = cleanQ;
    }
    return made;
}

std::size_t spawn_pickup_records(Registry& reg, LayerId layer,
                                 const PickupRecord* recs, std::size_t n) {
    std::vector<Entity> stale;
    for (auto e : reg.view<const Pickup, const Transform>())
        if (reg.get<const Transform>(e).layer == layer) stale.push_back(e);
    for (Entity e : stale) reg.destroy(e);

    if (!recs || n == 0) return 0;
    std::size_t made = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const PickupRecord& rec = recs[i];
        if (!valid_world_pos(rec.pos) || rec.count == 0u) {
            std::fprintf(stderr,
                         "[save] spawn_pickup_records[%zu]: invalid pos or zero count — skipped\n",
                         i);
            continue;
        }
        quat cleanQ{};
        if (!sanitize_quat(rec.q, cleanQ)) {
            std::fprintf(stderr,
                         "[save] spawn_pickup_records[%zu]: invalid quat — reset to identity\n",
                         i);
            cleanQ = quat{};
        }
        if (spawn_pickup(reg, layer, rec.pos, rec.item,
                         rec.count, rec.charge, cleanQ) != entt::null)
            ++made;
    }
    return made;
}

void restore_room_deltas(FloorRooms& rooms, std::span<const RoomDelta> deltas) {
    for (const RoomDelta& d : deltas) {
        if (d.roomId == kNoRoom || d.roomId > rooms.records.size()) {
            std::fprintf(stderr,
                         "[save] restore_room_deltas: roomId %u out of range (max %zu) — skipped\n",
                         static_cast<unsigned>(d.roomId), rooms.records.size());
            continue;
        }
        RoomRecord& rec = rooms.records[d.roomId - 1];
        rec.rep = d.rep;
        rec.owner = d.owner;
    }
}

// The hop ceiling must cover every label the registry can hold, or a deep travelling
// load could stop short of the floor its own save named and report success.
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
    if (const AABB* b = reg.try_get<AABB>(e)) return b->half;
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

// Зажим, не усечение: поддельный hp = 65636 при усечении стал бы правдоподобными 100
std::int16_t clamp_i16(std::int32_t v) {
    if (v < INT16_MIN) return static_cast<std::int16_t>(INT16_MIN);
    if (v > INT16_MAX) return static_cast<std::int16_t>(INT16_MAX);
    return static_cast<std::int16_t>(v);
}

} // namespace

PlacedCell find_standable_cell(const World& world, const vec3& half, std::uint8_t cx,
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
    if (!tr) return out;   // not an embodied body; there is nothing to place

    out = find_standable_cell(world, half_extents_of(reg, body), cx, cy, cz, radius);
    if (!out.ok) {
        std::fprintf(stderr,
                     "[place] REFUSE body req=(%u,%u,%u) r=%d (no standable cell)\n",
                     static_cast<unsigned>(cx), static_cast<unsigned>(cy),
                     static_cast<unsigned>(cz), radius);
        return out;   // refuse rather than plant a body inside a wall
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
    const Transform* tr = reg.try_get<Transform>(body);
    if (!tr) return out;
    std::uint8_t cx = 0, cy = 0, cz = 0;
    macro_cell_of(tr->pos, cx, cy, cz);
    return place_body_at_cell(reg, world, body, cx, cy, cz, radius);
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

void write_stain_pages(std::vector<std::uint8_t>& out, Writer& wr,
                       const World& w) {
    const std::size_t countOff = out.size();
    wr.u32(0u);
    const SubField<StainRGB>* stains =
        w.subfields().find<StainRGB>(kStainFieldName);
    if (!stains || stains->pages_in_use() == 0u) return;

    std::uint32_t stainCount = 0u;
    for (std::size_t ci = 0; ci < kMacroCells; ++ci) {
        const StainRGB* pg = stains->page(ci);
        if (!pg) continue;
        if (SubField<StainRGB>::is_page_uniform(pg) && pg[0] == StainRGB{})
            continue;
        wr.u32(static_cast<std::uint32_t>(ci));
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
            wr.u8(pg[b].r);
            wr.u8(pg[b].g);
            wr.u8(pg[b].b);
            wr.u16(static_cast<std::uint16_t>(e - b));
            b = e;
        }
        ++stainCount;
    }
    patch_u32_le(out, countOff, stainCount);
}

bool validate_stain_pages(Reader& r) {
    std::uint32_t stainCount = 0;
    r.u32(stainCount);
    if (!r.ok() || stainCount > kMacroCells) return false;
    std::uint32_t prevCi = 0;
    for (std::uint32_t p = 0; p < stainCount && r.ok(); ++p) {
        std::uint32_t cell = 0;
        r.u32(cell);
        if (cell >= kMacroCells || (p > 0u && cell <= prevCi)) return false;
        prevCi = cell;
        std::uint16_t runs = 0;
        r.u16(runs);
        if (!r.ok() || runs == 0u ||
            runs > static_cast<std::uint16_t>(kSubVoxels))
            return false;
        int at = 0;
        for (std::uint16_t k = 0; k < runs && r.ok(); ++k) {
            std::uint8_t cr = 0, cg = 0, cb = 0;
            std::uint16_t len = 0;
            r.u8(cr);
            r.u8(cg);
            r.u8(cb);
            r.u16(len);
            (void)cr;
            (void)cg;
            (void)cb;
            if (len == 0 || len > static_cast<std::uint16_t>(kSubVoxels - at))
                return false;
            at += static_cast<int>(len);
        }
        if (at != kSubVoxels) return false;
    }
    return r.ok();
}

bool apply_stain_pages(Reader& r, World& w) {
    if (SubField<StainRGB>* existing =
            w.subfields().find<StainRGB>(kStainFieldName)) {
        existing->clear();
    }
    std::uint32_t stainCount = 0;
    r.u32(stainCount);
    if (!r.ok() || stainCount > kMacroCells) return false;
    if (stainCount == 0u) return r.ok();

    SubField<StainRGB>& stains =
        w.subfields().get_or_create<StainRGB>(kStainFieldName);
    stains.reserve_pages(stainCount);
    std::uint32_t prevCi = 0;
    for (std::uint32_t p = 0; p < stainCount && r.ok(); ++p) {
        std::uint32_t cell = 0;
        r.u32(cell);
        if (cell >= kMacroCells || (p > 0u && cell <= prevCi)) return false;
        prevCi = cell;
        StainRGB* pg = stains.ensure_page(cell, StainRGB{});
        std::uint16_t runs = 0;
        r.u16(runs);
        if (!r.ok() || runs == 0u ||
            runs > static_cast<std::uint16_t>(kSubVoxels))
            return false;
        int at = 0;
        for (std::uint16_t k = 0; k < runs && r.ok(); ++k) {
            StainRGB c{};
            std::uint16_t len = 0;
            r.u8(c.r);
            r.u8(c.g);
            r.u8(c.b);
            r.u16(len);
            if (len == 0 || len > static_cast<std::uint16_t>(kSubVoxels - at))
                return false;
            for (std::uint16_t q = 0; q < len; ++q) pg[at++] = c;
        }
        if (at != kSubVoxels) return false;
    }
    return r.ok();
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
        if (!r.ok()) return false;
        if (!validate_stain_pages(r)) return false;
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
        if (!r.ok()) return false;
        if (!validate_stain_pages(r)) return false;
        return r.ok() && r.at() == n;
    }

    return false;
}

bool valid_module_key_for_delta(const FloorModuleKey* key) {
    if (!key) return false;
    if (key->kind >= static_cast<std::uint8_t>(FloorKind::Count)) return false;
    if (key->genVersion == 0u) return false;
    return key->genVersion ==
           module_gen_version(static_cast<FloorKind>(key->kind));
}

} // namespace

std::size_t snapshot_floor(const World& w, int floorNumber,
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
        write_stain_pages(out, wr, w);
        return out.size();
    }

    // Дельта-режим (mode == 1): храним только расхождения с `*baseline`.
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

        // Быстрый путь: абсолютно идентичная клетка без страниц (большинство мира).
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
    write_stain_pages(out, wr, w);
    return out.size();
}

bool apply_floor_snapshot(World& w, const std::uint8_t* bytes, std::size_t n,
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
        if (!apply_stain_pages(r, w)) return false;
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
    if (!apply_stain_pages(r, w)) return false;
    return r.ok() && r.at() == n;
}

void floor_file_write(const World& w, int floorNumber,
                      std::vector<std::uint8_t>& out,
                      const FloorEntityState* ents,
                      const FloorModuleKey* key,
                      const World* baseline) {
    std::vector<std::uint8_t> blob;
    if (ents) {
        const std::size_t counts[5] = {ents->props.size(), ents->corpses.size(),
                                       ents->pickups.size(), ents->debris.size(),
                                       ents->roomDeltas.size()};
        for (std::size_t c : counts)
            if (c > static_cast<std::size_t>(kMaxFloorRecords)) {
                std::fprintf(stderr,
                             "[save] floor %d entity section holds %zu rows, "
                             "past the %u read cap — this file will be "
                             "REFUSED on load\n",
                             floorNumber, c, kMaxFloorRecords);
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
        bw.u32(static_cast<std::uint32_t>(e.props.size()));
        for (const PropRecord& rec : e.props) {
            PropRecord tmp = rec;
            visit_prop_rec(bw, tmp);
        }
        bw.u32(static_cast<std::uint32_t>(e.corpses.size()));
        for (const CorpseRecord& rec : e.corpses) {
            CorpseRecord tmp = rec;
            visit_corpse_rec(bw, tmp);
        }
        bw.u32(static_cast<std::uint32_t>(e.pickups.size()));
        for (const PickupRecord& rec : e.pickups) {
            PickupRecord tmp = rec;
            visit_pickup_rec(bw, tmp);
        }
        bw.u32(static_cast<std::uint32_t>(e.debris.size()));
        for (const DebrisRecord& rec : e.debris) {
            DebrisRecord tmp = rec;
            visit_debris_rec(bw, tmp);
        }
        bw.u32(static_cast<std::uint32_t>(e.roomDeltas.size()));
        for (const RoomDelta& d : e.roomDeltas) {
            bw.u16(d.roomId);
            bw.u16(static_cast<std::uint16_t>(d.rep));
            bw.u16(d.owner);
        }
    }
    {
        std::vector<std::uint8_t> geo;
        if (baseline != nullptr) {
            snapshot_floor(w, floorNumber, geo, baseline);
        } else if (valid_module_key_for_delta(key)) {
            World base;
            const FloorKind fk = static_cast<FloorKind>(key->kind);
            const FloorSpec& spec = floor_spec(fk);
            floor_declare_rules(base, floorNumber, spec, key->seed);
            generate_floor(base, floorNumber, spec, key->seed);
            floor_apply_rules(base, floorNumber, spec, key->seed);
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
        static_cast<std::size_t>(cnt) * kPropRecWire > left)
        return fail(SaveError::SizeMismatch);
    ents.props.reserve(cnt);
    for (std::uint32_t i = 0; i < cnt; ++i) {
        if (!take(kPropRecWire)) return fail(SaveError::SizeMismatch);
        const std::uint8_t fl = br.peek(2);
        if ((fl & kPropRecHasContainer) &&
            !take(kPropRecContainerWire))
            return fail(SaveError::SizeMismatch);
        PropRecord rec{};
        visit_prop_rec(br, rec);
        ents.props.push_back(rec);
    }
    if (!take(4)) return fail(SaveError::SizeMismatch);
    br.u32(cnt);
    if (cnt > kMaxFloorRecords) return fail(SaveError::SizeMismatch);
    if (!take(static_cast<std::size_t>(cnt) * kCorpseRecWire))
        return fail(SaveError::SizeMismatch);
    ents.corpses.resize(cnt);
    for (CorpseRecord& rec : ents.corpses) visit_corpse_rec(br, rec);
    if (!take(4)) return fail(SaveError::SizeMismatch);
    br.u32(cnt);
    if (cnt > kMaxFloorRecords) return fail(SaveError::SizeMismatch);
    if (!take(static_cast<std::size_t>(cnt) * kPickupRecWire))
        return fail(SaveError::SizeMismatch);
    ents.pickups.resize(cnt);
    for (PickupRecord& rec : ents.pickups) visit_pickup_rec(br, rec);
    if (!take(4)) return fail(SaveError::SizeMismatch);
    br.u32(cnt);
    if (cnt > kMaxFloorRecords) return fail(SaveError::SizeMismatch);
    if (!take(static_cast<std::size_t>(cnt) * kDebrisRecWire))
        return fail(SaveError::SizeMismatch);
    ents.debris.resize(cnt);
    for (DebrisRecord& rec : ents.debris) visit_debris_rec(br, rec);
    if (!take(4)) return fail(SaveError::SizeMismatch);
    br.u32(cnt);
    if (cnt > kMaxFloorRecords) return fail(SaveError::SizeMismatch);
    if (!take(static_cast<std::size_t>(cnt) * 6))
        return fail(SaveError::SizeMismatch);
    ents.roomDeltas.resize(cnt);
    for (RoomDelta& d : ents.roomDeltas) {
        std::uint16_t repU = 0;
        br.u16(d.roomId);
        br.u16(repU);
        br.u16(d.owner);
        d.rep = static_cast<std::int16_t>(repU);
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
        const FloorSpec& spec = floor_spec(fk);
        floor_declare_rules(w, snapFloor, spec, seed);
        generate_floor(w, snapFloor, spec, seed);
        floor_apply_rules(w, snapFloor, spec, seed);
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

void apply_player_snapshot(NpcPool& pool, NpcId id, const PlayerSnapshot& snap) {
    if (!pool.valid(id)) return;
    pool.needs(id) = snap.clock;
    pool.inventory(id) = snap.inv;
    pool.hp(id) = clamp_i16(snap.hp);
    // See the header: a zero maximum would make `entity_health` report 0/0 and every
    // heal a no-op, so a save that carries none leaves the row's own maximum alone.
    if (snap.maxHp > 0) pool.max_hp(id) = clamp_i16(snap.maxHp);
}

} // namespace giga::game
