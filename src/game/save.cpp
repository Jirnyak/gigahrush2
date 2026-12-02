#include "game/save.h"

#include <cstdio>
#include <cstring>
#include <utility>

#include "core/tick.h"        // kSimHz — the one number the header must not guess
#include "core/wrap.h"
#include "ecs/components.h"   // Transform, Velocity, AABB, Renderable
#include "game/container.h"   // Container, kContainerSlots
#include "game/appearance.h"  // appearance_of — вид трупа из входов записи (v14)
#include "game/embody.h"      // NpcRef, kEmbodyCellSize
#include "game/floor_gen.h"   // generate_floor, floor_declare_rules, floor_spec
#include "game/floor_stream.h"  // FloorStreamer, FloorRegistry, RideResult
#include "game/item_table.h"  // kItemNames, kItemCount
#include "world/medium.h"     // kSubMaterialName-соседи: агрегаты сред в снимке НЕ живут
#include "game/mob_table.h"   // kMobNames, kMobKindCount
#include "game/room.h"        // FloorRooms — репутация комнат в снимке (S13.6)
#include "game/craft.h"       // craft_write, craft_read, kCraftingWire
#include "game/combat.h"      // PlayerRanged (visit_ranged / SAVMAG); Corpse (v15)
#include "game/door.h"        // DoorRef — ссылка кнопки в записи пропа (v20/F)
#include "game/loot.h"        // Pickup, spawn_pickup — лут на полу в снимке (v20/F)
#include "game/prop_light.h"  // PropLight, attach_prop_light — навес света в снимке (v10)
#include "game/prop_system.h" // Interactable — a respawned corpse must be findable
#include "sim/physics.h"      // aabb_overlaps_solid — the solver's own predicate
#include "sim/rigid.h"        // rigid_attach_* — сборка тел ядра (v18 обломки)
#include "world/floor_awaken.h" // settle_uniform_pages — бейслайн дельты (E)
#include "world/material_props.h" // material_is_medium — нормализация страниц
#include "world/stain.h"      // StainRGB, kStainFieldName — секция пятен этажа (v7)
#include "world/types.h"      // kCellSize, kVoxelSize, wrap_macro
#include "world/world.h"      // World::grid, for the placement probes

namespace giga::game {

namespace {

// ---------------------------------------------------------------------------
// One traversal, two directions
// ---------------------------------------------------------------------------
// Every struct below is walked by a single `visit_*` template that both the writer and
// the reader instantiate. That is not a style preference: hand-written `write_ledger` /
// `read_ledger` pairs are where save formats break, because the two halves drift by one
// field and the result is a load that succeeds with every subsequent field shifted. With
// one traversal that bug is not expressible — a field the writer emits is a field the
// reader consumes, in the same order, by construction.
//
// The archives take a reference to each field, so `T` can be deduced as `const Foo` when
// writing (binding to the writer's `const&` parameters) and `Foo` when reading.

// Little-endian, byte at a time. NOT a memcpy of the struct: a struct copy would put
// this compiler's padding and this host's byte order into the file, and then a save
// written by one of the two builds would be unreadable by the other for reasons nothing
// in the format could diagnose.
class Writer {
public:
    explicit Writer(std::vector<std::uint8_t>& out) : out_(&out) {}

    void u8(const std::uint8_t& v) { out_->push_back(v); }
    // A `bool` field needs its own method, not a cast at the call site. `u8` takes
    // `std::uint8_t&` on the Reader side, so a bool cannot bind there — and papering
    // over that with a temporary at each site would be the first place in this file
    // where the writer and the reader stop being the SAME visit function, which is
    // the property that keeps the two halves of the format from drifting apart.
    // Normalised to 0/1 on write and to false/true on read, so no bit pattern other
    // than those two ever reaches or leaves the file.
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
    // Signed -> unsigned is a modular conversion, always has been; unsigned -> signed
    // is well-defined the same way since C++20 mandated two's complement, and this tree
    // is C++23. So a negative floor number round-trips exactly.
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
    // Подглядеть байт на +k от курсора, не двигая его (floor file v3: флаг
    // записи пропа решает ширину строки ДО visit). За границей — 0;
    // вызывающий уже оплатил длину фикс-части своим take().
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
    // v26: на месте `bookBytes` и двух квестовых проверок — РЕЗЕРВ. Байты
    // по-прежнему пишутся и читаются, потому что смещения шапки — договор:
    // `poolBytes` обязан лежать на 56 ([save.h] о раскладке).
    ar.u16(h.reserved34_);
    ar.u16(h.needsBytes);
    ar.u16(h.invBytes);
    ar.u32(h.payloadBytes);
    ar.u32(h.payloadCrc);
    // v27: резерв на 48 занят счётчиком фактов летописи (S21) — ровно так, как
    // обещал абзац при его освобождении в v26. Смещения 52/56/60 не поехали.
    ar.u32(h.factCount);
    ar.u32(h.reserved52_);
    // Version 6 fields: macro-world blob lengths.
    ar.u32(h.poolBytes);
    ar.u32(h.macroBytes);
}

// v25: скоровые поля экстракшн-лупа (lostToDeath/bestHaul/deposits/deaths)
// умерли со сносом пада (2026-11-08) — кошелёк и глубина, живые читатели.
// Старый run.sav отвергается ЧЕСТНО дважды: kSaveVersion и ledgerBytes.
template <class Ar, class L>
void visit_ledger(Ar& ar, L& led) {
    ar.i64(led.banked);
    ar.i32(led.deepestFloor);
    ar.u8(led.deepestBand);
}

// v26: `visit_contract` и `visit_book` снесены вместе с системой контрактов
// (79 Б с провода). Правило, которое они собой показывали, живо и действует для
// всех визиторов ниже: `pad_` НЕ ПИШЕТСЯ — байт выравнивания на проводе есть
// байт, за который будущему полю пришлось бы воевать.

// All nine floats, including the two "pending" queues, `hpDebt` and `hpBank`. Dropping
// the pending queues would silently forgive a bladder you had already filled, dropping
// `hpDebt` would forgive sub-1-HP attrition — the exact fraction the elevator test pins
// as surviving a body swap ([suite_needs.inl] survives_the_body_swap) — and dropping
// `hpBank` would forgive healing already earned in a ward. A save is a bigger body
// swap, so it keeps the same fields.
template <class Ar, class N>
void visit_needs(Ar& ar, N& n) {
    ar.f32(n.food);
    ar.f32(n.water);
    ar.f32(n.sleep);
    ar.f32(n.pee);
    ar.f32(n.poo);
    ar.f32(n.pendingPee);
    ar.f32(n.pendingPoo);
    ar.f32(n.hpDebt);
    ar.f32(n.hpBank);
    ar.u8(n.seeded);
}

template <class Ar, class I>
void visit_inventory(Ar& ar, I& inv) {
    // Version 14: 5 B per slot — the count went back to u16 for the ruble's
    // 65535 stack, and condition kept its byte, so this time the width is paid
    // on the wire instead of traded ([inventory.h]). The struct's pad byte
    // never travels.
    for (int i = 0; i < kInvSlots; ++i) {
        ar.u16(inv.slots[i].item);
        ar.u16(inv.slots[i].count);
        ar.u8(inv.slots[i].condition);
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
    // v13: the player's equip decisions ride the snapshot ([save.h] eq).
    // Четвёртый байт писался с v13 ровно затем, чтобы будущее поле не
    // потерялось молча, — и оно пришло: выключатель рук ([equip.h] off).
    ar.u8(p.eq.handL); // байт бывшего weapon — раскладка сейва не менялась
    ar.u8(p.eq.armor);
    ar.u8(p.eq.handR); // байт бывшего tool — старый tool честно в правой руке
    ar.u8(p.eq.off);
}

// `visit_rpg` (лист носителя камеры, v7) снесён в v31 — лист едет строкой
// пула ([npc_pool.cpp] `kRpgRowWire`).

// Version 8 / SAVMAG: PlayerRanged field-by-field. weapon is ItemId = u16.
template <class Ar, class R>
void visit_ranged(Ar& ar, R& r) {
    // v21: ДВЕ РУКИ — ствольное состояние поле-за-полем на каждую
    // ([combat.h] GunHand; акимбо-агностика владельца 2026-08-31).
    // v28 (CANON S22): `cooldownMs`/`reloadMs` из руки СНЕСЕНЫ — занятость
    // руки едет своей секцией (`visit_acting` ниже) остатком окна, а не
    // двумя таймерами в миллисекундах. Рука несёт то, чем она является помимо
    // времени: магазин и ствол.
    for (int h = 0; h < 2; ++h) {
        ar.u16(r.hand[h].magCount);
        ar.u16(r.hand[h].weapon);
    }
    ar.u32(r.shots);
    ar.u32(r.hits);
}

// v28 / S22: ЗАНЯТОСТЬ НОСИТЕЛЯ — три окна, каждое ОСТАТКОМ.
//
// Абсолютный `startTick` на провод НЕ идёт, и это не экономия двух байт:
// `simTick` после перезапуска начинается с нуля, и окно, начавшееся «на
// пятисоттысячном тике», осталось бы занятым навсегда. Остаток же значит одно и
// то же в любой сессии ([game/action.h] acting_snap/acting_restore — там и
// перебазирование).
template <class Ar, class A>
void visit_acting(Ar& ar, A& a) {
    for (std::size_t i = 0; i < kActSlotCount; ++i) {
        ar.u16(a.slot[i].durTicks);
        ar.u16(a.slot[i].remainTicks);
        ar.u16(a.slot[i].applyTicks);
        ar.u8(a.slot[i].action);
        ar.u8(a.slot[i].applied);
        ar.u16(a.slot[i].item);
    }
}

// Version 9 / SAVSTAT: StatusSet field-by-field. Order is remainMs then
// intensityE3 then alt for each of the six slots — NOT interleaved per-slot
// structs, so a future field can append without shifting the existing wire.
template <class Ar, class S>
void visit_status(Ar& ar, S& s) {
    for (std::size_t i = 0; i < kStatusCount; ++i) ar.u32(s.remainMs[i]);
    for (std::size_t i = 0; i < kStatusCount; ++i) ar.u16(s.intensityE3[i]);
    for (std::size_t i = 0; i < kStatusCount; ++i) ar.u8(s.alt[i]);
}

// Version 10 / SAVCLOCK: the samosbor automaton, field by field. `count` is a u16
// and rides as one — it is the per-run tally `MobDef::minSamosbor` unlocks against,
// so widening it later is a wire change and must bump the version. The three tail
// padding bytes of the struct are NOT written.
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

// visit_key/visit_container_rec МЕРТВЫ (v20/F): ящик — PropRecord с
// инвентарём внутри floor-файла, позиционного ключа не существует.

// v27: ОДИН ФАКТ ЛЕТОПИСИ (S21, [game/chronicle.h]). 25 Б с провода.
//
// `nextInRoom` НЕ ПИШЕТСЯ, и это не экономия четырёх байт, а закон: звено цепи
// есть производная кольца, а хранимая производная — вторая правда. Разъехавшись
// с кольцом (а разъехаться она может только молча), она отвечала бы на «что
// помнит эта комната» уверенно и неверно. Цепи пересобирает `load_facts`.
//
// `pad_` не пишется по общему правилу визиторов этого файла: байт выравнивания
// на проводе есть байт, за который будущему полю пришлось бы воевать.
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
    for (int i = 0; i < kInvSlots; ++i) {
        ar.u16(rec.inv.slots[i].item);
        ar.u16(rec.inv.slots[i].count);
        ar.u8(rec.inv.slots[i].condition);
    }
}

// v18: один сорванный проп. Поза отсутствует намеренно (как у трупа —
// решение владельца): тело пересобирается и ложится заново.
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

// v20 / floor file v3: один проп этажа (S20.6 инкремент F). Контейнерная
// секция — ХВОСТОМ под флагом: запись без ящика не платит 322 Б за пустые
// слоты. Якорь — 7 байт, клетка и субвоксель байты по построению.
template <class Ar, class R>
void visit_prop_rec(Ar& ar, R& rec) {
    ar.u16(rec.propId);
    ar.u8(rec.flags);
    visit_vec3(ar, rec.pos);
    ar.f32(rec.q.x); // ориентация вещи (v15: и статики) — см. PropRecord
    ar.f32(rec.q.y);
    ar.f32(rec.q.z);
    ar.f32(rec.q.w);
    ar.u8(rec.animPhase);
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
    if (rec.flags & kPropRecHasContainer) {
        ar.u8(rec.box.kind);
        ar.b8(rec.box.opened);
        for (int i = 0; i < kInvSlots; ++i) {
            ar.u16(rec.box.inv.slots[i].item);
            ar.u16(rec.box.inv.slots[i].count);
            ar.u8(rec.box.inv.slots[i].condition);
        }
    }
}

template <class Ar, class R>
void visit_pickup_rec(Ar& ar, R& rec) {
    ar.u16(rec.item);
    ar.u16(rec.count);
    ar.u8(rec.condition);
    visit_vec3(ar, rec.pos);
}

// v26: `visit_bank` снесён вместе со счётом пад-банка (45 Б с провода).
// Кошелёк едет в `visit_ledger` выше и никуда не уходил.

// CRC-32 (reflected 0xEDB88320), computed bit-serially rather than from a table.
// 8 shifts per byte over a ~3.6 KB save is a few microseconds — a lookup table would be
// 1 KB of static data and a first-use question, to save nothing measurable on a
// once-per-event operation.
std::uint32_t crc32(const std::uint8_t* p, std::size_t n) {
    std::uint32_t c = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < n; ++i) {
        c ^= static_cast<std::uint32_t>(p[i]);
        for (int k = 0; k < 8; ++k)
            c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

// FNV-1a over a NUL-terminated string, terminator included. The terminator matters: it
// is what stops "ab" + "c" from hashing the same as "a" + "bc", i.e. what makes the
// fingerprint sensitive to where one row ends and the next begins.
std::uint32_t fnv1a_cstr(std::uint32_t h, const char* s) {
    if (!s) return h;
    for (const char* p = s;; ++p) {
        h ^= static_cast<std::uint32_t>(static_cast<std::uint8_t>(*p));
        h *= 0x01000193u;
        if (*p == '\0') break;
    }
    return h;
}

} // namespace

// ---------------------------------------------------------------------------
// Table fingerprints — the strong half of the version check
// ---------------------------------------------------------------------------
// Hashed over the display NAMES in table order, not over the stat rows. A name is a
// row's identity, so this moves on insert, delete, rename and reorder — the last two
// being exactly the cases the row COUNT cannot see. Deliberately blind to stats: an
// item's value or spawn weight changing is a balance patch, and refusing to load a save
// after a balance patch would be a worse bug than the one being defended against.
//
// The names are UTF-8 Cyrillic ([item_table.cpp] carries 6608 Cyrillic lead bytes), and
// the hash is over raw bytes, so it needs no locale and no text handling of any kind.
std::uint32_t item_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kItemCount; ++i) h = fnv1a_cstr(h, kItemNames[i]);
    return h;
}

std::uint32_t mob_table_fingerprint() {
    std::uint32_t h = 0x811C9DC5u;
    for (std::size_t i = 0; i < kMobKindCount; ++i) h = fnv1a_cstr(h, kMobNames[i]);
    return h;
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
        default:                           return "unknown save error";
    }
}

// The wire footprints the header advertises must be the footprints the visitors actually
// produce. Asserted at build time because the alternative is discovering the mismatch as
// a `SizeMismatch` rejection of a save this very build just wrote.
static_assert(sizeof(SaveHeader) == kSaveHeaderWire,
              "SaveHeader happens to have no padding; if that changes, the wire size is "
              "still 64 and only this assert needs relaxing");
static_assert(kLedgerWire == 8 + 4 + 1); // v25: banked + deepestFloor + band
static_assert(kNeedsWire == 9 * 4 + 1);
static_assert(kInventoryWire == 64 * 5);  // v14: item u16 + count u16 + condition u8
// kSaveFixedWire: ledger+player + v7 rpg(12)+craft(89) + v8 combat(29)
// + v9 status(42) + v10 samosbor(17)+fastTravel(32). v26 снял книгу (79),
// квест-лог (294) и банк (45). v31 снял лист rpg(12) — он в строке пула.
//
// The running prose here USED TO SAY "was 850 in v8; +42 = 892 in v9" and "header 64
// + fixed 892 + faction 36 = 992", while the asserts one line below said 878 and 978.
// The asserts were right and the sentences were three-version-old drift, repeated
// into tests/suite_saveload.inl. Numbers that are checked and numbers that are merely
// written down diverge; only the former are load-bearing, so the arithmetic now lives
// ONLY in asserts and the prose only names the parts.
static_assert(kCraftingWire == 89);
static_assert(kRangedWire == 16); // v28: таймеры рук ушли в снимок занятости
static_assert(kCombatSaveWire == 51); // + kActingWire 30 (три окна по 10 Б)
static_assert(kActingWire == 30);
static_assert(kStatusWire == 42);
static_assert(kSamosborWire == 17);
static_assert(kFastTravelWire == 32);
// The wire size and the runtime footprint of the unlock set must not drift apart:
// widening kFloorSlots changes the struct and would silently change the format.
static_assert(FastTravelState::wire_bytes() == kFastTravelWire);
// 927 is ALSO the number v10 asserted before hpBank existed. Same integer, two
// different formats (v10: nine craft axes, no hpBank; v12: eight axes, hpBank) —
// the version field is what tells them apart, not this sum.
//
// СУММА ПРОВЕРЯЕТСЯ ДВАЖДЫ И ПО-РАЗНОМУ, и это не дублирование: первое
// утверждение складывает ИМЕНОВАННЫЕ слагаемые (поедет ширина любой секции —
// упадёт здесь), второе пинит ИТОГ числом (поедет сам состав секций — упадёт
// там). Гейт в обе стороны, тот же приём, что у гейта столбцов CSV.
static_assert(kSaveFixedWire ==
              kLedgerWire + kPlayerWire + kCraftingWire +
                  kCombatSaveWire + kStatusWire + kSamosborWire +
                  kFastTravelWire);
static_assert(kSaveFixedWire == 620);  // v31: −12, лист уехал в строку пула
static_assert(kFactionWire == 36);
// v16: the empty save carried fixed 1284 + faction 36 + header 64 + the inline
// corpse-count u32 = 1388; v18 added the inline debris-count u32 (1392); v19
// cut the bank ring (-244) = 1148; v20 cut both inline counts with their
// sections (-8): сущности этажа живут в floor_<N>.sav v3 = 1140.
// v26: шапка 64 + фикс 610 + фракции 36 = 710 (было 1128, снято 418).
static_assert(save_bytes_for() == kSaveHeaderWire + kSaveFixedWire + kFactionWire);
static_assert(save_bytes_for() == 720);  // v29: 726 + 6; v31: −12 листа
static_assert(save_bytes_for(100, 50) == 720 + 150);

// ЗДЕСЬ СТОЯЛ ЕДИНСТВЕННЫЙ В ДЕРЕВЕ ПИН `sizeof(ContractBook) == 88` — книга
// контрактов была сериализуемой структурой, которую никто не пинил рядом с её
// объявлением, и этот файл закрывал дыру за `contract.h`. Снесён в v26 вместе с
// самой книгой. Урок, за который он был поставлен, адресуется сюда: структура,
// которая едет в сейв, обязана иметь пин размера, и дом пина — рядом с
// объявлением, а не у сериализатора.
static_assert(sizeof(Inventory) == 384, "the 8x8 grid is 64 x 6 B ([inventory.h])");

void save_write(const SaveState& st, std::vector<std::uint8_t>& out) {
    // Payload first: the header carries the payload's length and checksum, so it cannot
    // be written until the payload exists.
    std::vector<std::uint8_t> body;
    // The same size the writer will actually produce, minus the header this
    // buffer does not carry — `save_bytes_for` is the one place that arithmetic
    // lives, so the reserve cannot drift from the wire format.
    body.reserve(save_bytes_for(st.poolBlob.size(), st.macroBlob.size(),
                                st.facts.size()) -
                 kSaveHeaderWire);
    Writer bw(body);
    visit_ledger(bw, st.ledger);
    visit_player(bw, st.player);
    // Version 7: crafting bank (fixed-size, in kSaveFixedWire). Лист — в строке
    // пула с v31.
    {
        const std::size_t at = body.size();
        body.resize(at + kCraftingWire);
        craft_write(st.craft, body.data() + at);
    }
    // Version 8 / SAVMAG: firearm chamber + kill tally.
    bw.u8(st.hasRanged);
    visit_ranged(bw, st.ranged);
    bw.u32(st.kills);
    // v28: занятость игрока — фиксированный блок, и он встаёт ЗДЕСЬ, рядом со
    // своей роднёй (ствол, замах), а не в хвосте: закон раскладки — фиксы
    // впереди переменных.
    visit_acting(bw, st.acting);
    // Version 9 / SAVSTAT: live status effects.
    visit_status(bw, st.status);
    // Version 10 / SAVCLOCK: the two run-scoped clocks. Placed HERE — after the last
    // fixed block, before the variable-length opened-key list — because that is where
    // v7, v8 and v9 each went in, and appending a fixed block after a variable one
    // would make the reader's offset depend on a count.
    visit_samosbor(bw, st.samosbor);
    for (std::size_t i = 0; i < kFastTravelWire; ++i) bw.u8(st.fastTravel.raw()[i]);
    // v26: здесь стоял блок банка (SAVBANK v16). Закон, по которому он стоял
    // ИМЕННО здесь, жив: фиксированные блоки идут впереди переменных, иначе
    // смещение читателя начинает зависеть от счётчика.
    // v20: секций сущностей нет — они в floor_<N>.sav v3 ([save.h]).
    // Version 6: the macro world — pool table, macro-sim state, faction matrix.
    body.insert(body.end(), st.poolBlob.begin(), st.poolBlob.end());
    body.insert(body.end(), st.macroBlob.begin(), st.macroBlob.end());
    for (std::size_t i = 0; i < kFactionWire; ++i)
        bw.u8(static_cast<std::uint8_t>(st.factions.v[i]));
    // v27: ЛЕТОПИСЬ — последняя секция, потому что она единственная
    // переменная из оставшихся, а переменное идёт после фиксированного (тот же
    // закон, по которому здесь когда-то стоял банк). Порядок фактов — от
    // СТАРОГО к СВЕЖЕМУ, как их отдаёт `Chronicle::save_facts`: на этом
    // порядке стоит пересборка цепей на загрузке.
    for (const Fact& f : st.facts) visit_fact(bw, f);
    // v26: квест-лог дописывался последним и был последней секцией run.sav;
    // v27: последняя — летопись. Геометрия в run.sav не едет никогда —
    // она в пер-этажных файлах ([save.h] modular layout).

    SaveHeader h{};
    h.magic = kSaveMagic;
    h.version = kSaveVersion;
    h.tickHz = static_cast<std::uint32_t>(kSimHz);
    h.itemCount = static_cast<std::uint32_t>(kItemCount);
    h.mobKindCount = static_cast<std::uint32_t>(kMobKindCount);
    h.itemFingerprint = item_table_fingerprint();
    h.mobFingerprint = mob_table_fingerprint();
    h.containerCount = 0; // v20: поле шапки осталось, секция мертва
    h.factCount = static_cast<std::uint32_t>(st.facts.size()); // v27
    h.poolBytes = static_cast<std::uint32_t>(st.poolBlob.size());
    h.macroBytes = static_cast<std::uint32_t>(st.macroBlob.size());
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
    // Handed back even when the load is about to be refused, so the caller can say WHAT
    // it refused ("written by version 3 at 120 Hz") instead of only that it did.
    if (hdrOut) *hdrOut = h;

    if (h.magic != kSaveMagic) return fail(SaveError::BadMagic);
    if (h.version != kSaveVersion) return fail(SaveError::BadVersion);

    // The weak checks first, because they name which table moved. Then the strong ones,
    // which catch the reorder/rename the counts cannot see. `tickHz` is deliberately not
    // a rejection — see the SaveHeader comment.
    if (h.itemCount != static_cast<std::uint32_t>(kItemCount))
        return fail(SaveError::ItemCountMismatch);
    if (h.mobKindCount != static_cast<std::uint32_t>(kMobKindCount))
        return fail(SaveError::MobCountMismatch);
    if (h.itemFingerprint != item_table_fingerprint())
        return fail(SaveError::ItemTableChanged);
    if (h.mobFingerprint != mob_table_fingerprint())
        return fail(SaveError::MobTableChanged);

    if (static_cast<std::size_t>(h.ledgerBytes) != sizeof(RunLedger) ||
        static_cast<std::size_t>(h.needsBytes) != sizeof(Needs) ||
        static_cast<std::size_t>(h.invBytes) != sizeof(Inventory))
        return fail(SaveError::LayoutMismatch);

    // Bound the count BEFORE it is used to size anything, so a corrupt or hostile header
    // cannot ask for a large allocation on the strength of numbers the checksum has not
    // vouched for yet.
    if (h.containerCount != 0) return fail(SaveError::SizeMismatch); // v20
    if (h.poolBytes > kMaxPoolBytes) return fail(SaveError::SizeMismatch);
    if (h.macroBytes > kMaxMacroBytes) return fail(SaveError::SizeMismatch);
    // v27: ПОТОЛОК ФАКТОВ — ёмкость кольца летописи, и он не «на всякий
    // случай»: сейв, объявивший больше фактов, чем летопись способна помнить,
    // либо порча, либо файл от сборки с другим кольцом. Проверяется ДО того,
    // как число пойдёт в арифметику длины.
    if (h.factCount > Chronicle::kCapacity) return fail(SaveError::SizeMismatch);
    // v20: переменных секций сущностей нет — payload обязан сойтись с
    // арифметикой шапки РОВНО. v27: + летопись, factCount × kFactWire.
    const std::size_t wantFixed =
        kSaveFixedWire + kFactionWire +
        static_cast<std::size_t>(h.poolBytes) +
        static_cast<std::size_t>(h.macroBytes) +
        static_cast<std::size_t>(h.factCount) * kFactWire;
    if (static_cast<std::size_t>(h.payloadBytes) != wantFixed)
        return fail(SaveError::SizeMismatch);
    if (n - kSaveHeaderWire < static_cast<std::size_t>(h.payloadBytes))
        return fail(SaveError::TooShort);
    if (crc32(bytes + kSaveHeaderWire, h.payloadBytes) != h.payloadCrc)
        return fail(SaveError::BadChecksum);

    // v26: здесь стояли две проверки квестовой таблицы (слабая по числу строк,
    // сильная по хэшу заголовков) — снесены вместе с системой. Таблицы предметов
    // и мобов проверяются выше тем же приёмом и остаются живыми.

    // Parse into a scratch copy and commit only on success: a half-applied load would
    // leave the game in a state no run has ever reached, which is harder to recover from
    // than simply not loading.
    SaveState tmp;
    Reader r(bytes + kSaveHeaderWire, h.payloadBytes);
    visit_ledger(r, tmp.ledger);
    visit_player(r, tmp.player);
    // Version 7: crafting bank (лист — в строке пула с v31).
    {
        const std::size_t pos = r.at();
        if (static_cast<std::size_t>(h.payloadBytes) < pos + kCraftingWire)
            return fail(SaveError::TooShort);
        if (!craft_read(bytes + kSaveHeaderWire + pos, kCraftingWire, tmp.craft))
            return fail(SaveError::TooShort);
        r.skip(kCraftingWire);
    }
    // Version 8 / SAVMAG: firearm chamber + kill tally.
    r.u8(tmp.hasRanged);
    visit_ranged(r, tmp.ranged);
    r.u32(tmp.kills);
    visit_acting(r, tmp.acting);
    // Version 9 / SAVSTAT: live status effects.
    visit_status(r, tmp.status);
    // Version 10 / SAVCLOCK: mirrors the writer exactly, same order, same position.
    visit_samosbor(r, tmp.samosbor);
    for (std::size_t i = 0; i < kFastTravelWire; ++i) r.u8(tmp.fastTravel.raw()[i]);
    // v26: здесь читался блок банка — снесён. Порядок читателя обязан совпадать
    // с порядком писателя байт в байт, и бэкстоп в конце это проверяет.
    // v20: секций сущностей нет — они в floor_<N>.sav v3.
    // Version 6: the macro blobs, verbatim (decoded by their owners against live
    // objects, which a parse must not require), then the faction matrix.
    {
        const std::uint8_t* pool = bytes + kSaveHeaderWire + r.at();
        r.skip(static_cast<std::size_t>(h.poolBytes));
        const std::uint8_t* macro = bytes + kSaveHeaderWire + r.at();
        r.skip(static_cast<std::size_t>(h.macroBytes));
        if (!r.ok()) return fail(SaveError::TooShort);
        tmp.poolBlob.assign(pool, pool + h.poolBytes);
        tmp.macroBlob.assign(macro, macro + h.macroBytes);
        for (std::size_t i = 0; i < kFactionWire; ++i) {
            std::uint8_t b = 0;
            r.u8(b);
            tmp.factions.v[i] = static_cast<std::int8_t>(b);
        }
    }
    // v27: ЛЕТОПИСЬ. Читается тем же визитором и в том же порядке — от
    // старого к свежему; связи не читаются, потому что не писались.
    tmp.facts.resize(h.factCount);
    for (std::uint32_t i = 0; i < h.factCount; ++i) visit_fact(r, tmp.facts[i]);
    if (!r.ok()) return fail(SaveError::TooShort);
    // Every declared byte consumed and no more. A surviving remainder would mean the
    // wire constants and the visitors disagree, which the static_asserts above already
    // forbid — this is the runtime backstop for the case where they are edited together
    // and both are wrong.
    //
    // v26: слагаемое `+ kQuestLogWire` убрано. Оно стояло здесь потому, что
    // квест-лог дописывался ПОСЛЕ матрицы фракций, а разбирался не читателем `r`,
    // а прямым вызовом по смещению — то есть курсор читателя до его байтов не
    // доходил, и бэкстоп обязан был доложить разницу руками. Секции нет, курсор
    // доходит до конца сам, и проверка стала тем, чем выглядит.
    if (r.at() != static_cast<std::size_t>(h.payloadBytes))
        return fail(SaveError::SizeMismatch);

    st = std::move(tmp);
    return true;
}

// ---------------------------------------------------------------------------
// Container state <-> registry
// ---------------------------------------------------------------------------
// container_key / refresh_floor_records / apply_container_records МЕРТВЫ
// (v20/F): сборщик — gather_floor_entities, применение — spawn_*_records.

std::size_t spawn_debris_records(Registry& reg, LayerId layer, int floorNumber,
                                 const DebrisRecord* recs, std::size_t n) {
    // Destroy-first, как у трупов: F9 на резидентный этаж иначе удвоил бы
    // каждый обломок. Минус PropOf (v20/F): сорванный проп — тело ядра, но
    // он СВОЯ секция (PropRecord с идентичностью); подметать его здесь
    // значило бы убить только что восстановленную запись.
    std::vector<Entity> stale;
    for (auto e : reg.view<const RigidBody, const Transform>()) {
        if (reg.all_of<Corpse>(e) || reg.all_of<Container>(e)) continue;
        if (reg.all_of<BodySegment>(e)) continue;
        if (reg.all_of<PropOf>(e)) continue;
        if (reg.get<const Transform>(e).layer == layer) stale.push_back(e);
    }
    for (Entity e : stale) reg.destroy(e);

    if (!recs || n == 0) return 0;
    const std::int16_t f = static_cast<std::int16_t>(floorNumber);
    std::size_t made = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const DebrisRecord& rec = recs[i];
        if (rec.floor != f) continue;
        Entity e = reg.create();
        reg.emplace<Transform>(e, Transform{rec.pos, layer});
        reg.emplace<AABB>(e, AABB{rec.half});
        reg.emplace<Renderable>(e, Renderable{rec.colour});
        reg.emplace<Velocity>(e);
        reg.emplace<DynamicBodyTag>(e);
        // Поза не восстанавливается — тело ложится заново (как труп).
        if (rec.sphere)
            rigid_attach_sphere(reg, e, rec.half.x, rec.massKg,
                                rec.restitution, rec.friction);
        else
            rigid_attach_box(reg, e, rec.half, rec.massKg, rec.restitution,
                             rec.friction);
        ++made;
    }
    return made;
}

std::size_t spawn_corpse_records(Registry& reg, LayerId layer, int floorNumber,
                                 const CorpseRecord* recs, std::size_t n,
                                 const GravityFrame& gf) {
    // Destroy-first is what makes this a REBUILD rather than an append: an F9
    // onto the currently resident floor still has last session's corpse
    // entities standing, and spawning records beside them would double every
    // body. Two-phase — collect, then destroy — because destroying inside a
    // view invalidates it.
    std::vector<Entity> stale;
    for (auto e : reg.view<const Corpse, const Transform>()) {
        if (reg.get<const Transform>(e).layer == layer) stale.push_back(e);
    }
    // Сегменты и линки гуманоида умирают ВМЕСТЕ с корнем (инкремент 8) —
    // иначе после ребилда этажа висели бы осиротевшие головы и ноги.
    destroy_body_segments(reg, stale);
    for (Entity e : stale) reg.destroy(e);

    if (!recs || n == 0) return 0;
    const std::int16_t f = static_cast<std::int16_t>(floorNumber);
    std::size_t made = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const CorpseRecord& rec = recs[i];
        if (rec.floor != f) continue;
        Entity e = reg.create();
        Transform tr;
        tr.pos = rec.pos;
        tr.layer = layer;
        reg.emplace<Transform>(e, tr);
        reg.emplace<AABB>(e, AABB{rec.half});
        reg.emplace<Renderable>(e, Renderable{rec.colour});
        Corpse c;
        c.mobKind = rec.mobKind;
        c.searched = rec.searched != 0;
        c.bodyHalf = rec.half;
        reg.emplace<Corpse>(e, c);
        Container box{};
        box.inv = rec.inv;
        reg.emplace<Container>(e, box);
        // C: труп — RagdollRoll-проп; поза не сейвится (решение владельца) —
        // тело ложится заново физикой после загрузки. Инкременты 6+8: та же
        // сборка гуманоида, что finalize_deaths (масса — дефолт 70 кг: Mass
        // в сейве трупа нет, тело уже не агент).
        reg.emplace<Velocity>(e);
        reg.emplace<PropFallMode>(e, PropFallMode::RagdollRoll);
        reg.emplace<DynamicBodyTag>(e);
        // Вид тела (v14): пересчёт из входов — до сборки, её читает сборка
        // частей (меши и слои атласа каждого сегмента).
        if (rec.lookSex != 0)
            reg.emplace<Appearance>(e, appearance_of(rec.lookSex, rec.lookAge,
                                                     rec.lookFaction,
                                                     rec.lookSeed));
        spawn_form_segments(reg, e, FormId::Humanoid, rec.half, Mass{}.kg,
                            kFleshRestitution, kFleshFriction, gf,
                            vec3{0.0f, 0.0f, 0.0f});
        // Записанный силуэт — НЕПОДВИЖНАЯ ТОЧКА пересборки (v20/F, гейт
        // бит-в-бит), и держит её `Corpse::bodyHalf`, а не AABB корня: сборка
        // переписывает AABB корня габаритом таза ровно как при смерти, и
        // корень после загрузки обязан быть тем же, что после смерти. Прежняя
        // форма возвращала корню весь силуэт и писала в запись габарит таза —
        // неподвижная точка была, но точкой КАРЛИКА (рост 1.8 → 0.36 м).
        // The same reach constant finalize_deaths uses; a respawned body must be
        // findable by the same interaction that found it live. [jirnyak.md] §18
        // `active` ВЫВОДИТСЯ, как гасил живой путь ([loot.cpp]): обысканный
        // ПУСТОЙ труп выходит из интеракций — иначе restore снова предлагал
        // LOOT CORPSE над выпотрошенным телом (аудит F, №9).
        bool hasLoot = false;
        for (int s = 0; s < kInvSlots && !hasLoot; ++s)
            hasLoot = rec.inv.slots[s].item != 0 && rec.inv.slots[s].count > 0;
        reg.emplace<Interactable>(
            e, Interactable{Interactable::Kind::Corpse,
                            hasLoot || rec.searched == 0});
        ++made;
    }
    return made;
}

// ---------------------------------------------------------------------------
// Сущности этажа ↔ снимок (S20.6 инкремент F)
// ---------------------------------------------------------------------------

std::size_t gather_floor_entities(Registry& reg, LayerId layer, int floorNumber,
                                  FloorEntityState& out,
                                  const PowerGridState* power,
                                  const FloorRooms* rooms) {
    out = FloorEntityState{};
    // floor в записях трупов/обломков — этикетка спавнеров (они фильтруют по
    // ней при применении); у пропов/лута этажность даёт сам файл.
    const std::int16_t f = static_cast<std::int16_t>(floorNumber);
    // ПРОПЫ — всё с PropOf на слое: статика с якорем И сорванные (у сорванного
    // якоря нет — kPropRecDetached, тело ложится заново). Идентичность записи
    // — сама запись; ни хэндла, ни позиционного ключа (S20.6 закон 1).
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
            rec.animPhase = pm->animPhase;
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
        if (const DoorRef* dr = reg.try_get<DoorRef>(e))
            rec.doorGroup = dr->group;
        if (const PropLight* pl = reg.try_get<PropLight>(e))
            rec.lightId = pl->lightId;
        out.props.push_back(rec);
    }
    // ТРУПЫ — прежняя запись v15/v17 (пересборка формой, решение владельца).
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
    // ЛУТ НА ПОЛУ — раньше терялся (unload подметал без записи).
    for (auto e : reg.view<const Pickup, const Transform>()) {
        const Transform& t = reg.get<const Transform>(e);
        if (t.layer != layer) continue;
        const Pickup& p = reg.get<const Pickup>(e);
        PickupRecord rec;
        rec.item = p.item;
        rec.count = p.count;
        rec.condition = p.condition;
        rec.pos = t.pos;
        out.pickups.push_back(rec);
    }
    // ОБЛОМКИ БЕЗ СТРОКИ — тела ядра без PropOf (мяч стенда): прежний отбор
    // v18 минус пропы (сорванный проп теперь едет С ИДЕНТИЧНОСТЬЮ выше;
    // возить его ещё и обломком значило бы дублировать тело на ревизите).
    for (auto e : reg.view<const RigidBody, const Transform>()) {
        if (reg.all_of<Corpse>(e) || reg.all_of<Container>(e)) continue;
        if (reg.all_of<BodySegment>(e)) continue;
        if (reg.all_of<PropOf>(e)) continue;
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
    // ОБЕСТОЧКА: все ключи текущего состояния — они принадлежат ЭТОМУ этажу
    // по построению (PowerGridState чистится на каждом прибытии).
    if (power)
        for (std::uint32_t i = 0; i < power->count; ++i)
            out.powerKeys.push_back(power->destroyedShieldKeys[i]);
    // Дельты комнат (S18, floor v8): только комнаты с изменившейся репутацией
    // или владельцем — чистый этаж весит 0 байт.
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
           out.debris.size() + out.powerKeys.size();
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
        // Гейт якоря ВЫКЛЮЧЕН (единственный законный обход, [prop_system.h]):
        // судьбу записи решает проба ниже, потеря вещи молчанием запрещена.
        Entity e = spawn_prop_from_id(reg, world, rec.pos, rec.anchor,
                                      static_cast<PropId>(rec.propId), layer,
                                      0.0f, rec.animPhase, /*flags*/ 0,
                                      /*gateAnchor=*/false);
        if (e == entt::null) continue; // невалидная строка таблицы
        if (interact_valid(static_cast<InteractId>(rec.interactId)))
            attach_prop_interact(reg, e, static_cast<InteractId>(rec.interactId));
        if (light_valid(static_cast<LightId>(rec.lightId)))
            attach_prop_light(reg, e, static_cast<LightId>(rec.lightId));
        if (PropMesh* pm = reg.try_get<PropMesh>(e)) {
            // Верните флаги как были: attach_prop_light уже вклеил мерцание
            // из таблицы, запись хранит точное поле (яблоко от яблока — бит в бит).
            pm->flags = rec.meshFlags;
            // Ориентация вещи (v15) — до детача: тот сеет тело из `PropMesh::q`.
            const float ql2 = rec.q.x * rec.q.x + rec.q.y * rec.q.y +
                              rec.q.z * rec.q.z + rec.q.w * rec.q.w;
            if (ql2 > 0.5f) pm->q = rec.q;
        }
        if (rec.flags & kPropRecInactive)
            if (Interactable* ia = reg.try_get<Interactable>(e))
                ia->active = false;
        if (rec.flags & kPropRecHasContainer) {
            Container& box = reg.emplace_or_replace<Container>(e, rec.box);
            if (box.opened) (void)container_mark_opened(reg, e, box);
        }
        if (rec.doorGroup != 0xFFFFFFFFu)
            reg.emplace_or_replace<DoorRef>(e, DoorRef{rec.doorGroup});
        ++made;
        // ЯКОРНАЯ ПРОБА RESTORE (закон 3): сорванное остаётся сорванным, а
        // якорь, мёртвый в восстановленной материи, — честный детач тем же
        // единственным глаголом. Несовместимость снимков невозможна как
        // состояние.
        if ((rec.flags & kPropRecDetached) || !anchor_alive(world, rec.anchor))
            prop_detach(reg, e, bus);
        // Снятая при выгрузке ориентация тела возвращается ПОВЕРХ детача
        // (тот сеет q из `PropMesh::q`): лежавший на боку встаёт на бок.
        // Нулевой кватернион означает пустую запись, ненулевой (включая 180°,
        // где w == 0) восстанавливается целиком.
        const float qLen2 = rec.q.x * rec.q.x + rec.q.y * rec.q.y +
                            rec.q.z * rec.q.z + rec.q.w * rec.q.w;
        if ((rec.flags & kPropRecDetached) && qLen2 > 0.5f)
            if (RigidBody* rb = reg.try_get<RigidBody>(e)) rb->q = rec.q;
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
        // Тот же единственный писатель, что у живого дропа ([loot.h]
        // spawn_pickup) — восстановленный лут неотличим по построению.
        if (spawn_pickup(reg, layer, rec.pos, static_cast<ItemId>(rec.item),
                         rec.count, rec.condition) != entt::null)
            ++made;
    }
    return made;
}

void restore_room_reps(FloorRooms& rooms, const std::int16_t* reps,
                       std::size_t n) {
    // По индексу объявления; хвост длиннее списка (модуль перенарезал
    // комнаты между версиями) отбрасывается — декларация главнее.
    if (!reps || n == 0) return;
    const std::size_t m = rooms.records.size() < n ? rooms.records.size() : n;
    for (std::size_t i = 0; i < m; ++i) rooms.records[i].rep = reps[i];
}

void restore_room_deltas(FloorRooms& rooms, std::span<const RoomDelta> deltas) {
    for (const RoomDelta& d : deltas) {
        if (d.roomId == kNoRoom || d.roomId > rooms.records.size()) continue;
        RoomRecord& rec = rooms.records[d.roomId - 1];
        rec.rep = d.rep;
        rec.owner = d.owner;
    }
}

void restore_power_keys(PowerGridState& power, const std::uint64_t* keys,
                        std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) {
        if (power.count >= kMaxDestroyedShields) break;
        power.destroyedShieldKeys[power.count++] = keys[i];
        power.stamp_power_cut(PowerGridState::shield_pos(keys[i]));
    }
}

// ---------------------------------------------------------------------------
// Coming back to where you stood
// ---------------------------------------------------------------------------

// The hop ceiling must cover every label the registry can hold, or a deep travelling
// load could stop short of the floor its own save named and report success.
static_assert(kMaxLoadHops >= kFloorSlots,
              "kMaxLoadHops is FloorRegistry::kFloorSlots; keep them together");
// Placement puts a body at a cell centre by kCellSize; `embody` puts one there by
// kEmbodyCellSize. They are the same 2 m today and the day they are not, a restored body
// lands off the grid its floor was generated on.
static_assert(kEmbodyCellSize == kCellSize,
              "embody and placement must agree on the size of a macro cell");

LoadTravel travel_to_saved_floor(LevelStack& stack, FloorRegistry& reg, Registry& ecs,
                                 NpcPool& pool, FloorStreamer& streamer, Entity player,
                                 int fromFloor, int targetFloor,
                                 std::uint8_t arrivalCoord) {
    LoadTravel out;
    out.floor = fromFloor;
    out.player = player;
    if (const Transform* tr = ecs.try_get<Transform>(player)) out.layer = tr->layer;

    if (targetFloor == fromFloor) {
        out.arrived = true;
        return out;
    }
    // A save from a build whose stack carried a floor this one does not. Refused before
    // anything moves: a load that travelled halfway and then stopped is harder to
    // explain to the player than one that says it could not go at all.
    if (reg.module_at(targetFloor) == kInvalidModule) return out;

    for (int hop = 0; hop < kMaxLoadHops && out.floor != targetFloor; ++hop) {
        const int dir = targetFloor > out.floor ? +1 : -1;
        // The player's DURABLE record id, re-read each hop because every ride destroys
        // the body and builds a new one. kInvalidNpc here would make `ensure_loaded`
        // designate a NEW player on the destination floor — a second camera holder — so
        // a body with no NpcRef stops the travel instead of riding it.
        NpcId pid = kInvalidNpc;
        if (const NpcRef* ref = ecs.try_get<NpcRef>(out.player)) pid = ref->id;
        if (pid == kInvalidNpc) break;

        const RideResult ride = streamer.travel(stack, reg, ecs, pool, out.player,
                                               out.floor, dir, arrivalCoord, pid);
        if (!ride.moved) break;   // end of the stack, or the next floor would not load
        out.player = ride.player;
        out.layer = ride.layer;
        out.floor = ride.floor;
        out.moved = true;
        ++out.hops;
        // `next_labelled_floor` steps to the nearest LABEL beyond the current floor and
        // the target is itself a label, so the target cannot be passed. Checked anyway:
        // the loop condition tests equality, so an overshoot would ride to the end of
        // the building before the hop ceiling stopped it.
        if ((dir > 0 && out.floor > targetFloor) ||
            (dir < 0 && out.floor < targetFloor))
            break;
    }
    out.arrived = (out.floor == targetFloor);
    return out;
}

void macro_cell_of(const vec3& pos, std::uint8_t& cx, std::uint8_t& cy,
                   std::uint8_t& cz) {
    cx = static_cast<std::uint8_t>(wrap_macro(static_cast<int>(pos.x / kCellSize)));
    cy = static_cast<std::uint8_t>(wrap_macro(static_cast<int>(pos.y / kCellSize)));
    cz = static_cast<std::uint8_t>(wrap_macro(static_cast<int>(pos.z / kCellSize)));
}

vec3 macro_cell_centre(std::uint8_t cx, std::uint8_t cy, std::uint8_t cz) {
    return vec3{(static_cast<float>(cx) + 0.5f) * kCellSize,
                (static_cast<float>(cy) + 0.5f) * kCellSize,
                (static_cast<float>(cz) + 0.5f) * kCellSize};
}

namespace {

// Half-extents `physics_step` would use for this entity. The fallback is the solver's
// own (a 0.4 m cube) and NOT `AABB`'s default member of {0.4, 0.4, 0.9}: matching the
// solver matters more than matching the struct, because a placement test more permissive
// than the solver hands back a cell the body cannot actually occupy.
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
    // ОДИН ПРЕДИКАТ ([sim/physics.h] stand_probe): плита в субвоксель под
    // подошвой вдоль низа ФРЕЙМА. Здесь стояла своя копия с осью, зашитой
    // буквой (`c.z - half.z`), — верная ровно для одного из шести направлений
    // гравитации.
    const StandProbe p = stand_probe(world, c, half);
    fits = p.fits;
    supported = p.supported;
}

// The wire carries hp as std::int32_t and the pool row is std::int16_t, so the load side
// is where that narrowing happens. Clamped rather than truncated: a forged save with
// hp = 65636 would otherwise wrap to 100 and look plausible.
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
        // The cell the caller asked for still holds a body. Support is reported and NOT
        // required: a player who saved mid-jump or in fly mode was legitimately in the
        // air, and moving them to the nearest floor would be a teleport to fix nothing.
        out.ok = true;
        out.supported = supported;
        return out;
    }
    if (radius < 1) return out;
    if (radius > kPlaceRadiusMax) radius = kPlaceRadiusMax;

    // Two buckets, filled by one scan: the best cell with a floor under it, and the best
    // cell without. The supported bucket wins whenever it has anything, because a body
    // dropped into a shaft falls and lands while a body sealed in solid never moves
    // again — so "no floor nearby" must not be reported as failure.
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
    // Strictly better under (ring, |dz|, planar distance). STRICT, so the first
    // candidate found at a given key keeps it and the scan order settles ties — which is
    // what makes two loads of the same save place the body identically.
    auto improves = [](const Best& b, int ring, int adz, int planar) {
        if (!b.have) return true;
        if (ring != b.ring) return ring < b.ring;
        if (adz != b.adz) return adz < b.adz;
        return planar < b.planar;
    };

    for (int dz = -radius; dz <= radius; ++dz) {
        const int adz = dz < 0 ? -dz : dz;
        for (int dy = -radius; dy <= radius; ++dy) {
            const int ady = dy < 0 ? -dy : dy;
            for (int dx = -radius; dx <= radius; ++dx) {
                const int adx = dx < 0 ? -dx : dx;
                int ring = adx > ady ? adx : ady;
                if (adz > ring) ring = adz;
                if (ring == 0) continue;   // the requested cell, already rejected above
                const int planar = adx * adx + ady * ady;
                const bool couldSup = improves(best[0], ring, adz, planar);
                const bool couldFree = improves(best[1], ring, adz, planar);
                // Skip the solidity test outright once neither bucket can improve. This
                // is what keeps the default 17^3 = 4,913-cell neighbourhood cheap: once
                // a ring-1 cell is found, only ring-1 cells are ever probed again.
                if (!couldSup && !couldFree) continue;
                probe_cell(world, half, cx + dx, cy + dy, cz + dz, fits, supported);
                if (!fits) continue;
                if (!(supported ? couldSup : couldFree)) continue;
                Best& b = best[supported ? 0 : 1];
                b.ring = ring;
                b.adz = adz;
                b.planar = planar;
                b.cx = static_cast<std::uint8_t>(wrap_macro(cx + dx));
                b.cy = static_cast<std::uint8_t>(wrap_macro(cy + dy));
                b.cz = static_cast<std::uint8_t>(wrap_macro(cz + dz));
                b.have = true;
            }
        }
    }

    const Best& pick = best[0].have ? best[0] : best[1];
    // Nothing in the neighbourhood holds a body. `ok` stays false and the cell stays
    // exactly as asked — see the header on why a plausible-looking substitute would be
    // the worse answer.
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
    // SHOTLOG: headless --shot harnesses cannot see a soft-lock; emit when the
    // requested cell was solid (relocated) or nothing nearby fits (refused).
    // Quiet on the common path (ok && !moved) so interactive play stays clean.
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
    // Not tidiness: a load can land mid-fall, and physics resolves the next step from
    // the NEW position — a carried-over 30 m/s would drive the body straight through the
    // floor it was just placed on.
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

// ---------------------------------------------------------------------------
// The active-floor snapshot / delta codec (v7, инкремент E)
// ---------------------------------------------------------------------------
// Формат геометрии (little-endian):
//   i32 floorNumber
//   u8  mode (0 = Full RLE snapshot, 1 = Delta against baseline)
//
// mode == 0 (Full):
//   u32 typeRuns;   typeRuns  x (u16 value, u32 len)
//   u32 stateRuns;  stateRuns x (u8 state, u32 len)
//   u32 mixedCount; mixedCount x 8 x u64
//   u32 pageCount;  pageCount x (u32 cell, u16 runs, runs x (u16 val, u16 len))
//   u32 stainCount; stainCount x (u32 cell, u16 runs, runs x (u8 r, u8 g, u8 b, u16 len))
//
// mode == 1 (Delta):
//   u32 deltaCount; deltaCount x (u32 cell, u8 flags, [u16 type], [8*u64 mask], [page RLE])
//   u32 stainCount; stainCount x (u32 cell, u16 runs, runs x (u8 r, u8 g, u8 b, u16 len))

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

bool validate_sub_page_rle(Reader& r) {
    std::uint16_t runs = 0;
    r.u16(runs);
    if (!r.ok()) return false;
    int at = 0;
    for (std::uint16_t k = 0; k < runs && r.ok(); ++k) {
        std::uint16_t v = 0, len = 0;
        r.u16(v);
        r.u16(len);
        (void)v;
        if (len == 0 || len > static_cast<std::uint16_t>(kSubVoxels - at))
            return false;
        at += static_cast<int>(len);
    }
    return r.ok() && at == kSubVoxels;
}

bool read_sub_page_rle(Reader& r, CellType* pg, const SubMask& pm) {
    std::uint16_t runs = 0;
    r.u16(runs);
    int at = 0;
    for (std::uint16_t k = 0; k < runs && r.ok(); ++k) {
        std::uint16_t v = 0, len = 0;
        r.u16(v);
        r.u16(len);
        if (len == 0 || len > static_cast<std::uint16_t>(kSubVoxels - at))
            return false;
        for (std::uint16_t q = 0; q < len; ++q) pg[at++] = v;
    }
    if (!r.ok() || at != kSubVoxels) return false;
    // Нормализация фантомных неподвижных атомов без бита маски (S16.1).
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
    for (std::uint32_t p = 0; p < stainCount && r.ok(); ++p) {
        std::uint32_t cell = 0;
        r.u32(cell);
        if (cell >= kMacroCells) return false;
        StainRGB* pg = stains.ensure_page(cell, StainRGB{});
        std::uint16_t runs = 0;
        r.u16(runs);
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
        std::size_t at = 0;
        for (std::uint32_t k = 0; k < typeRuns && r.ok(); ++k) {
            std::uint16_t v = 0;
            std::uint32_t len = 0;
            r.u16(v);
            r.u32(len);
            (void)v;
            if (len > kMacroCells - at) return false;
            at += len;
        }
        if (!r.ok() || at != kMacroCells) return false;

        std::uint32_t stateRuns = 0;
        r.u32(stateRuns);
        std::size_t mixedCountExpected = 0;
        at = 0;
        for (std::uint32_t k = 0; k < stateRuns && r.ok(); ++k) {
            std::uint8_t s = 0;
            std::uint32_t len = 0;
            r.u8(s);
            r.u32(len);
            if (s > 2u || len > kMacroCells - at) return false;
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
        for (std::uint32_t p = 0; p < pageCount && r.ok(); ++p) {
            std::uint32_t cell = 0;
            r.u32(cell);
            if (cell >= kMacroCells) return false;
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
                (void)t;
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

        // Инвариант S16.1 / S16.9 / S16.10: страница, побайтово равная
        // бесстраничному чтению `(wType, wMask)`, избыточна. Это убирает как
        // 649k схлопнутых страниц на Khrushi, так и страницы смешанных масок,
        // материализованные фронтиром (`floor_open_frontier`).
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
            w.grid().types_mut() = baseline->grid().types();
            w.grid().masks_mut() = baseline->grid().masks();
            SubField<CellType>& dstMats =
                w.subfields().get_or_create<CellType>(kSubMaterialName);
            if (const SubField<CellType>* srcMats =
                    baseline->subfields().find<CellType>(kSubMaterialName)) {
                dstMats = *srcMats;
            } else {
                dstMats.clear();
            }
        }
        std::vector<CellType>& types = w.grid().types_mut();
        std::vector<SubMask>& masks = w.grid().masks_mut();
        SubField<CellType>& mats =
            w.subfields().get_or_create<CellType>(kSubMaterialName);

        std::uint32_t deltaCount = 0;
        r.u32(deltaCount);
        for (std::uint32_t d = 0; d < deltaCount && r.ok(); ++d) {
            std::uint32_t cell = 0;
            std::uint8_t flags = 0;
            r.u32(cell);
            r.u8(flags);
            const std::uint8_t maskMode =
                static_cast<std::uint8_t>((flags & kDeltaMaskField) >>
                                          kDeltaMaskShift);
            const std::uint8_t pageMode =
                static_cast<std::uint8_t>((flags & kDeltaPageField) >>
                                          kDeltaPageShift);

            if (flags & kDeltaTypeBit) {
                std::uint16_t v = 0;
                r.u16(v);
                types[cell] = v;
            }
            if (maskMode == kDeltaMaskEmpty) {
                masks[cell].clear_all();
            } else if (maskMode == kDeltaMaskFull) {
                masks[cell].set_all();
            } else if (maskMode == kDeltaMaskMixed) {
                for (std::size_t k2 = 0; k2 < kSubMaskWords; ++k2)
                    r.u64(masks[cell].words[k2]);
            }
            if (pageMode == kDeltaPageDrop) {
                mats.drop_page(cell);
            } else if (pageMode == kDeltaPageSet) {
                CellType* pg = mats.ensure_page(cell, types[cell]);
                if (!read_sub_page_rle(r, pg, masks[cell])) return false;
            }
        }
        if (!apply_stain_pages(r, w)) return false;
        return r.ok() && r.at() == n;
    }

    // mode == kSnapModeFull
    std::vector<CellType>& types = w.grid().types_mut();
    std::vector<SubMask>& masks = w.grid().masks_mut();

    std::uint32_t typeRuns = 0;
    r.u32(typeRuns);
    std::size_t at = 0;
    for (std::uint32_t k2 = 0; k2 < typeRuns && r.ok(); ++k2) {
        std::uint16_t v = 0;
        std::uint32_t len = 0;
        r.u16(v);
        r.u32(len);
        if (len > kMacroCells - at) return false;
        for (std::uint32_t j = 0; j < len; ++j) types[at + j] = v;
        at += len;
    }
    if (!r.ok() || at != kMacroCells) return false;

    std::uint32_t stateRuns = 0;
    r.u32(stateRuns);
    std::vector<std::uint32_t> mixedCells;
    at = 0;
    for (std::uint32_t k2 = 0; k2 < stateRuns && r.ok(); ++k2) {
        std::uint8_t s = 0;
        std::uint32_t len = 0;
        r.u8(s);
        r.u32(len);
        if (s > 2u || len > kMacroCells - at) return false;
        for (std::uint32_t j = 0; j < len; ++j) {
            if (s == 0u) masks[at + j].clear_all();
            else if (s == 1u) masks[at + j].set_all();
            else mixedCells.push_back(static_cast<std::uint32_t>(at + j));
        }
        at += len;
    }
    if (!r.ok() || at != kMacroCells) return false;

    std::uint32_t mixedCount = 0;
    r.u32(mixedCount);
    if (mixedCount != mixedCells.size()) return false;
    for (std::uint32_t mc : mixedCells) {
        for (std::size_t k2 = 0; k2 < kSubMaskWords; ++k2)
            r.u64(masks[mc].words[k2]);
        if (masks[mc].empty() || masks[mc].full()) return false;
    }
    if (!r.ok()) return false;

    std::uint32_t pageCount = 0;
    r.u32(pageCount);
    SubField<CellType>& mats =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    mats.clear();
    mats.reserve_pages(pageCount);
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
    // v3..v7 ([save.h] раскладка): floor внутри блоба геометрии, мета —
    // ключ модуля и сущности, геометрия хвостом (в v7 — дельта при валидном
    // ключе или переданном baseline).
    std::vector<std::uint8_t> blob;
    {
        Writer bw(blob);
        const FloorModuleKey k = key ? *key : FloorModuleKey{};
        bw.u8(k.kind);
        bw.u32(k.seed);
        bw.u32(k.genVersion);
        static const FloorEntityState kEmpty{};
        const FloorEntityState& e = ents ? *ents : kEmpty;
        if (e.props.size() > kMaxFloorRecords ||
            e.corpses.size() > kMaxFloorRecords ||
            e.pickups.size() > kMaxFloorRecords ||
            e.debris.size() > kMaxFloorRecords)
            std::fprintf(stderr,
                         "[persist] WARN floor %d: записей больше потолка "
                         "%u (props %zu, corpses %zu, pickups %zu, debris "
                         "%zu) — файл этажа не прочитается обратно\n",
                         floorNumber, kMaxFloorRecords, e.props.size(),
                         e.corpses.size(), e.pickups.size(), e.debris.size());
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
        bw.u32(static_cast<std::uint32_t>(e.powerKeys.size()));
        for (std::uint64_t kkey : e.powerKeys) bw.u64(kkey);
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

    if (ents) {
        const std::size_t counts[6] = {ents->props.size(), ents->corpses.size(),
                                       ents->pickups.size(), ents->debris.size(),
                                       ents->powerKeys.size(),
                                       ents->roomDeltas.size()};
        for (std::size_t c : counts)
            if (c > static_cast<std::size_t>(kMaxFloorRecords))
                std::fprintf(stderr,
                             "[save] floor %d entity section holds %zu rows, "
                             "past the %u read cap — this file will be "
                             "REFUSED on load\n",
                             floorNumber, c, kMaxFloorRecords);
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
    out.insert(out.end(), blob.begin(), blob.end());
}

bool floor_file_read(const std::uint8_t* bytes, std::size_t n, World& w,
                     std::int32_t* floorOut, SaveError* err,
                     const FloorModuleKey* expect, FloorEntityState* entsOut) {
    if (err) *err = SaveError::None;
    if (entsOut) *entsOut = FloorEntityState{};
    auto fail = [err](SaveError e) {
        if (err) *err = e;
        return false;
    };
    if (!bytes || n < kFloorHeaderWire) return fail(SaveError::TooShort);
    Reader r(bytes, kFloorHeaderWire);
    std::uint32_t magic = 0, version = 0, blobBytes = 0, crc = 0;
    r.u32(magic);
    r.u32(version);
    r.u32(blobBytes);
    r.u32(crc);
    if (magic != kFloorMagic) return fail(SaveError::BadMagic);
    if (version != kFloorFileVersion) return fail(SaveError::BadVersion);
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

    FloorEntityState ents;
    auto take = [&left](std::size_t bytesNeeded) {
        if (left < bytesNeeded) return false;
        left -= bytesNeeded;
        return true;
    };
    std::uint32_t cnt = 0;
    if (!take(4)) return fail(SaveError::SizeMismatch);
    br.u32(cnt);
    if (cnt > kMaxFloorRecords) return fail(SaveError::SizeMismatch);
    ents.props.resize(cnt);
    for (PropRecord& rec : ents.props) {
        if (!take(kPropRecWire)) return fail(SaveError::SizeMismatch);
        const std::uint8_t fl = br.peek(2);
        if ((fl & kPropRecHasContainer) &&
            !take(kPropRecContainerWire))
            return fail(SaveError::SizeMismatch);
        visit_prop_rec(br, rec);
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
    if (!take(static_cast<std::size_t>(cnt) * 8)) return fail(SaveError::SizeMismatch);
    ents.powerKeys.resize(cnt);
    for (std::uint64_t& kkey : ents.powerKeys) br.u64(kkey);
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

    // Геометрия — остаток blob. Валидируем ВЕСЬ поток ДО касания `w`
    // (атомарность отказа).
    const std::size_t geoOff = blobBytes - left;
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
    // `floor` is deliberately not written — it is the seeding label, and nothing in the
    // tree reads it. `cx/cy/cz` are not written either: placement moves the BODY and
    // `fold_back` re-derives the row from that transform.
}

} // namespace giga::game
