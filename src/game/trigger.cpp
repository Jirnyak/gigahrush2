#include "game/trigger.h"

#include <cmath>
#include <cstdio>

#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "ecs/components.h"
#include "game/chronicle.h"
#include "game/container.h"
#include "game/damage.h"
#include "game/deed.h"
#include "game/door.h"
#include "game/network.h"
#include "game/noise.h"
#include "game/npc_ref.h"
#include "game/room.h"
#include "game/samosbor.h"
#include "game/session.h"
#include "game/trigger_table.h"
#include "world/destruct.h"
#include "world/material_props.h"
#include "world/types.h"
#include "world/world.h"

namespace giga::game {
namespace {

// Аргументы дверей читаются/пишутся LE-побайтово: раскладка args — часть
// словаря дверей, а хостовый паддинг в файл не едет.
std::uint16_t args_u16(const TriggerRow& r, std::size_t at) {
    return static_cast<std::uint16_t>(static_cast<std::uint16_t>(r.args[at]) |
                                      static_cast<std::uint16_t>(r.args[at + 1]) << 8);
}

std::uint32_t args_u32(const TriggerRow& r, std::size_t at) {
    return static_cast<std::uint32_t>(r.args[at]) |
           (static_cast<std::uint32_t>(r.args[at + 1]) << 8) |
           (static_cast<std::uint32_t>(r.args[at + 2]) << 16) |
           (static_cast<std::uint32_t>(r.args[at + 3]) << 24);
}

void put_u32(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

// Тик последнего срабатывания строки — nullptr, если строка ещё не стреляла
const std::uint64_t* journal_last(const std::array<TriggerJournalEntry,
                                                  kTriggerJournalMax>& journal,
                                  std::size_t count, std::uint32_t rowId) {
    for (std::size_t i = 0; i < count; ++i)
        if (journal[i].rowId == rowId) return &journal[i].lastTick;
    return nullptr;
}

// Фильтр bus-строки: бит i в filterMask — поле i события названо и обязано
// сойтись. Поле 3 — tick — не предикатится: время источника, не содержание.
bool event_matches(const TriggerRow& r, const Event& e) {
    if ((r.filterMask & 0x1u) != 0u && r.filterA != e.a) return false;
    if ((r.filterMask & 0x2u) != 0u && r.filterB != e.b) return false;
    if ((r.filterMask & 0x4u) != 0u && r.filterC != e.c) return false;
    return true;
}

// Место холодной строки: этаж строки и связность клеточного тора — расстояние
// Чебышёва по клеткам от якоря (В6: шум опрашивается по локальности мира).
bool where_holds(const TriggerCtx& ctx, const TriggerRow& r) {
    switch (static_cast<TriggerWhere>(r.where)) {
        case TriggerWhere::None: return true;
        case TriggerWhere::Floor: return r.anchor.floor == ctx.floor;
        case TriggerWhere::Noise: {
            if (ctx.noise == nullptr || ctx.emitterPos == nullptr ||
                r.radiusCells == 0)
                return false;
            const int ax = cell_of_metres(ctx.emitterPos->x);
            const int ay = cell_of_metres(ctx.emitterPos->y);
            const int az = cell_of_metres(ctx.emitterPos->z);
            for (const Noise& n : ctx.noise->slot) {
                if (n.id == 0u || n.ttlMs == 0u) continue;
                if (static_cast<LayerId>(n.layer) != ctx.layer) continue;
                const int dx = wrap_delta(cell_of_metres(n.x), ax, kMacroDim);
                const int dy = wrap_delta(cell_of_metres(n.y), ay, kMacroDim);
                const int dz = wrap_delta(cell_of_metres(n.z), az, kMacroDim);
                const int d2 = dx * dx + dy * dy + dz * dz;
                if (d2 <= static_cast<int>(r.radiusCells) * static_cast<int>(r.radiusCells))
                    return true;
            }
            return false;
        }
        default: return false;
    }
}

bool cond_holds(const TriggerCtx& ctx, const TriggerRow& r) {
    if (r.condId == kNoCond) return true;
    if (ctx.view == nullptr) return false;
    CondCtx c;
    c.view = ctx.view;
    c.floor = ctx.floor;
    return cond_eval(c, r.condId);
}

// id дефолтной строки — хеш параметров: стабилен между запусками, работает
// ключом журнала повторов. Имя строке не нужно: строка рождена сидом.
std::uint32_t schedule_row_id(std::uint32_t floorSeed, int floorZ,
                              std::uint64_t slot, SamosborBeat beat) {
    const std::uint32_t zU = static_cast<std::uint32_t>(floorZ);
    const std::uint32_t sLo = static_cast<std::uint32_t>(slot);
    const std::uint32_t sHi = static_cast<std::uint32_t>(slot >> 32);
    const std::uint32_t b = static_cast<std::uint32_t>(beat) ^ 0x5A303B0Du;
    return hash3(hash2(hash2(hash2(floorSeed, zU), sLo), sHi), b, 0x01000193u);
}

TriggerRow schedule_row(std::uint32_t floorSeed, int floorZ, std::uint64_t slot,
                        const SamosborWave& w, SamosborBeat beat,
                        std::uint64_t atTick) {
    TriggerRow r;
    r.id = schedule_row_id(floorSeed, floorZ, slot, beat);
    r.atTick = atTick;
    r.source = static_cast<std::uint8_t>(TriggerSource::At);
    r.where = static_cast<std::uint8_t>(TriggerWhere::Floor);
    r.anchor = ObjectRef{ObjectKind::None, 0, static_cast<std::int16_t>(floorZ), 0u};
    r.condId = kNoCond;
    r.door = static_cast<std::uint8_t>(TriggerDoor::SamosborPhase);
    r.repeat = static_cast<std::uint8_t>(TriggerRepeat::Once);
    r.enabled = 1;
    r.args[kTriggerArgsSamosborBeat] = static_cast<std::uint8_t>(beat);
    r.args[kTriggerArgsSamosborVariant] = static_cast<std::uint8_t>(w.variant);
    put_u32(&r.args[kTriggerArgsSamosborWarnMs], w.warnMs);
    put_u32(&r.args[kTriggerArgsSamosborActiveMs], w.activeMs);
    put_u32(&r.args[kTriggerArgsSamosborAfterMs], w.afterMs);
    return r;
}

std::size_t trigger_samosbor_rows(std::uint32_t floorSeed, int floorZ,
                                  std::uint64_t slot, TriggerRow* out,
                                  std::size_t cap) {
    SamosborWave w;
    samosbor_wave(floorSeed, floorZ, slot, w);
    if (!w.hasWave) return 0;
    std::size_t n = 0;
    if (n < cap)
        out[n++] = schedule_row(floorSeed, floorZ, slot, w, SamosborBeat::Warning,
                                w.waveStartTick);
    if (n < cap)
        out[n++] = schedule_row(floorSeed, floorZ, slot, w, SamosborBeat::Impact,
                                w.activeStartTick);
    if (n < cap)
        out[n++] = schedule_row(floorSeed, floorZ, slot, w, SamosborBeat::Seal,
                                w.sealTick);
    if (n < cap)
        out[n++] = schedule_row(floorSeed, floorZ, slot, w, SamosborBeat::Clear,
                                w.activeEndTick);
    if (n < cap)
        out[n++] = schedule_row(floorSeed, floorZ, slot, w, SamosborBeat::CycleEnd,
                                w.cycleEndTick);
    return n;
}

} // namespace

void TriggerSystem::init() {
    rowsCount_ = 0;
    journalCount_ = 0;
    floorZ_ = 0;
    floorSeed_ = 0;
    scheduledThrough_ = 0;
    lastDrainTick_ = 0;
}

void TriggerSystem::set_floor(std::int16_t floorZ, std::uint32_t floorSeed,
                              std::uint64_t simTick) {
    floorZ_ = floorZ;
    floorSeed_ = floorSeed;
    lastDrainTick_ = simTick;
    rowsCount_ = 0;
    // Общие строки ядра — первыми; модульные догружаются в хвост (порядок
    for (const TriggerRow& core : kTriggerTable) {
        if (rowsCount_ >= kTriggerRowsMax) break;
        rows_[rowsCount_++] = core;
    }
    scheduledThrough_ = simTick & ~kSamosborSlotMask;
    extend_schedule(floorSeed, simTick);
    // История свёрнута в синк: границы волн, уже прошедшие к загрузке, машина
    // не проигрывает — они помечены прожитыми.
    for (std::size_t i = kTriggerTableCount; i < rowsCount_; ++i) {
        if (rows_[i].source == static_cast<std::uint8_t>(TriggerSource::At) &&
            rows_[i].atTick <= simTick)
            mark_fired(rows_[i].id, rows_[i].atTick);
    }
}

bool TriggerSystem::add_row(const TriggerRow& row) {
    if (rowsCount_ >= kTriggerRowsMax) {
        std::fprintf(stderr, "[trigger] строка %u не влезла: %zu строк — горячий "
                             "этаж переполнен\n",
                     row.id, rowsCount_);
        return false;
    }
    rows_[rowsCount_++] = row;
    return true;
}

void TriggerSystem::extend_schedule(std::uint32_t floorSeed, std::uint64_t simTick) {
    // Тики порождают триггеры: горизонт строк дотягивается до текущего слота.
    // Слот, ушедший в прошлое целиком, не хранится — история свёрнута в проекцию.
    TriggerRow buf[8];
    while (scheduledThrough_ <= simTick) {
        const std::uint64_t slot = scheduledThrough_ >> kSamosborSlotShift;
        const std::size_t n = trigger_samosbor_rows(floorSeed, floorZ_, slot, buf, 8);
        const bool past =
            ((slot + 1ull) << kSamosborSlotShift) <= simTick;
        if (!past) {
            for (std::size_t i = 0; i < n; ++i) {
                if (!add_row(buf[i])) return; // переполнение — не молча
            }
        } // ушедший слот не хранится вовсе: история свернута в проекцию машины
        scheduledThrough_ += kSamosborSlotTicks;
    }
}

bool TriggerSystem::fired(std::uint32_t rowId) const {
    for (std::size_t i = 0; i < journalCount_; ++i)
        if (journal_[i].rowId == rowId) return true;
    return false;
}

void TriggerSystem::mark_fired(std::uint32_t rowId, std::uint64_t tick) {
    for (std::size_t i = 0; i < journalCount_; ++i) {
        if (journal_[i].rowId == rowId) {
            journal_[i].lastTick = tick;
            return;
        }
    }
    if (journalCount_ >= kTriggerJournalMax) {
        std::fprintf(stderr, "[trigger] журнал повторов полон (%zu) — строка %u "
                             "потеряет память once/cooldown\n",
                     kTriggerJournalMax, rowId);
        return;
    }
    journal_[journalCount_] = TriggerJournalEntry{rowId, 0u, tick};
    ++journalCount_;
}

void TriggerSystem::drain(const TriggerCtx& ctx, TriggerDrainReport& rep) {
    extend_schedule(floorSeed_, ctx.simTick);
    // Горячий дрен — по снапшоту пачки: двери могут публиковать в шину
    // свободно, события за снапшотом не съедаются собственным выходом.
    if (ctx.bus != nullptr) {
        const std::size_t n = ctx.bus->size();
        const Event* evs = ctx.bus->events();
        for (std::size_t i = 0; i < n; ++i) dispatch_bus(ctx, evs[i], rep);
    }
    dispatch_cold(ctx, rep);
    lastDrainTick_ = ctx.simTick;
}

void TriggerSystem::dispatch_bus(const TriggerCtx& ctx, const Event& e,
                                 TriggerDrainReport& rep) {
    for (std::size_t i = 0; i < rowsCount_; ++i) {
        const TriggerRow& r = rows_[i];
        if (!r.enabled) continue;
        if (r.source != static_cast<std::uint8_t>(TriggerSource::Bus)) continue;
        if (r.eventType != static_cast<std::uint8_t>(e.type)) continue;
        if (!event_matches(r, e)) continue;
        if (!repeat_opens(r, ctx.simTick)) continue;
        if (!cond_holds(ctx, r)) continue;
        fire(ctx, r, rep);
    }
}

void TriggerSystem::dispatch_cold(const TriggerCtx& ctx, TriggerDrainReport& rep) {
    for (std::size_t i = 0; i < rowsCount_; ++i) {
        const TriggerRow& r = rows_[i];
        if (!r.enabled) continue;
        if (r.source == static_cast<std::uint8_t>(TriggerSource::At)) {
            // Окно разовое — once независимо от колонки repeat. Пarity кадра:
            // дрен на T ведёт шаг (T → T+1), граница ложится на достигший её тик.
            if (r.atTick > ctx.simTick + 1ull) continue;
            if (fired(r.id)) continue;
            if (!cond_holds(ctx, r)) continue;
            fire(ctx, r, rep);
        } else if (r.source == static_cast<std::uint8_t>(TriggerSource::Poll)) {
            // кадр шагает несколько тиков: равенство тика кратному теряло периоды
            if (r.pollPeriod == 0u ||
                ctx.simTick / r.pollPeriod == lastDrainTick_ / r.pollPeriod)
                continue;
            if (!where_holds(ctx, r)) continue;
            if (!repeat_opens(r, ctx.simTick)) continue;
            if (!cond_holds(ctx, r)) continue;
            fire(ctx, r, rep);
        }
    }
}

// Разрешён ли повтор строки журналом: once — ровно один раз, cooldown — не
// раньше конца кулдауна, every — всегда (журнал не тратится).
bool TriggerSystem::repeat_opens(const TriggerRow& r, std::uint64_t now) const {
    switch (static_cast<TriggerRepeat>(r.repeat)) {
        case TriggerRepeat::Every: return true;
        case TriggerRepeat::Once: return !fired(r.id);
        case TriggerRepeat::Cooldown: {
            const std::uint64_t* last = journal_last(journal_, journalCount_, r.id);
            return last == nullptr || now >= *last + r.cooldownTicks;
        }
        default: return false;
    }
}

void TriggerSystem::fire(const TriggerCtx& ctx, const TriggerRow& r,
                         TriggerDrainReport& rep) {
    // Якорь выстрела: у at-строк — сама граница (переход ложится на тик
    // машины, где она и была в прежней машине), у bus/poll — текущий тик.
    const std::uint64_t fireTick =
        r.source == static_cast<std::uint8_t>(TriggerSource::At) ? r.atTick
                                                                 : ctx.simTick;
    // память ограниченного повтора пишется самим выстрелом
    if (static_cast<TriggerRepeat>(r.repeat) != TriggerRepeat::Every)
        mark_fired(r.id, fireTick);
    switch (static_cast<TriggerDoor>(r.door)) {
        case TriggerDoor::SamosborPhase: {
            if (ctx.samosbor == nullptr) break;
            const auto beat = static_cast<SamosborBeat>(r.args[kTriggerArgsSamosborBeat]);
            const auto variant =
                static_cast<SamosborVariant>(r.args[kTriggerArgsSamosborVariant]);
            const SamosborTransition tr = samosbor_force_phase(
                *ctx.samosbor, beat, variant,
                args_u32(r, kTriggerArgsSamosborWarnMs),
                args_u32(r, kTriggerArgsSamosborActiveMs),
                args_u32(r, kTriggerArgsSamosborAfterMs), fireTick);
            // from — фаза ДО кадра: первый удар дрена её запоминает (шаг
            // начнётся уже после смены фазы и сам её не увидит)
            if (rep.samosbor.steps == 0) rep.samosbor.from = tr.from;
            rep.samosbor.steps += tr.steps;
            rep.samosbor.warningBegan |= tr.warningBegan;
            rep.samosbor.activeBegan |= tr.activeBegan;
            rep.samosbor.sealed |= tr.sealed;
            rep.samosbor.activeEnded |= tr.activeEnded;
            rep.samosbor.cycleEnded |= tr.cycleEnded;
            rep.samosbor.changed = rep.samosbor.steps != 0;
            break;
        }
        case TriggerDoor::SoundNow: {
            if (ctx.noise == nullptr || ctx.emitterPos == nullptr) break;
            const auto row = static_cast<SoundRow>(r.args[kTriggerArgsSoundRow]);
            noise_publish(*ctx.noise, ctx.layer, *ctx.emitterPos,
                          sound_noise(row), kNoiseAnonActor);
            break;
        }
        case TriggerDoor::FileFact: {
            if (ctx.chron == nullptr) break;
            ctx.chron->file(ctx.simTick,
                            static_cast<VerbId>(args_u16(r, kTriggerArgsFactVerb)),
                            kInvalidHandle, kInvalidHandle, ctx.floor, kNoRoom);
            break;
        }
        case TriggerDoor::Count:
            break;
    }
    ++rep.fired;
}

void TriggerSystem::save_journal(TriggerJournalEntry* out, std::size_t cap,
                                 std::size_t& count) const {
    count = 0;
    for (std::size_t i = 0; i < journalCount_ && count < cap; ++i)
        out[count++] = journal_[i];
}

bool TriggerSystem::load_journal(const TriggerJournalEntry* entries,
                                 std::size_t count) {
    if (count > kTriggerJournalMax) return false;
    if (count > 0 && entries == nullptr) return false;
    for (std::size_t i = 0; i < count; ++i) journal_[i] = entries[i];
    journalCount_ = count;
    return true;
}

namespace {

struct ProgramConsequenceSpec {
    SoundRow winSound;
    SoundRow failSound;
    float failNoiseBoostDb;
    std::uint16_t winXpBase;
    std::uint16_t fallbackXpBase;
    std::uint8_t failDmgBase;
    std::uint8_t failDmgDiv;
    const char* failTextRu;
};

constexpr ProgramConsequenceSpec kProgramConsequenceTable[5] = {
    {SoundRow::Count, SoundRow::Count, 0.0f, 0u, 0u, 0u, 0u, ""},
    {SoundRow::Door, SoundRow::ElectricArc, 0.0f, 15u, 15u, 0u, 0u,
     "Коротнуло! Треск дуги разнёсся по сектору."},
    {SoundRow::GasHiss, SoundRow::GasHiss, 6.0f, 15u, 15u, 3u, 20u,
     "Гидроудар! Трубу рвануло паром и отдачей."},
    {SoundRow::DryFire, SoundRow::CanClatter, 6.0f, 20u, 20u, 0u, 0u,
     "Несущая сорвалась: визг помехи выдал точку."},
    {SoundRow::CrateOpen, SoundRow::LiftBell, 0.0f, 25u, 30u, 0u, 0u,
     "Считыватель взвыл: сработал сигнал тревоги."},
};

ProgramTerminalRecord* program_record_mut(ProgramWorldState& st, std::int16_t floor,
                                          std::uint32_t carrierKey,
                                          ProgramEffectKind effect) {
    const std::uint8_t eff = static_cast<std::uint8_t>(effect);
    for (std::size_t i = 0; i < st.recordCount; ++i) {
        ProgramTerminalRecord& r = st.records[i];
        if (r.floor == floor && r.carrierKey == carrierKey && r.effect == eff) return &r;
    }
    std::size_t slot = st.recordCount < kProgramRecordMax ? st.recordCount++ : 0u;
    if (st.recordCount == kProgramRecordMax) {
        for (std::size_t i = 0; i < kProgramRecordMax; ++i)
            if (st.records[i].solved == 0u) { slot = i; break; }
    }
    ProgramTerminalRecord& rec = st.records[slot];
    rec = ProgramTerminalRecord{carrierKey, floor, eff, 0u, 0u};
    return &rec;
}

std::uint16_t find_network_node(const NetworkField& field, const vec3& pos,
                                NetworkDomain domain, bool anyDomain) {
    if (!field.built()) return kNoNetworkNode;
    std::uint16_t id = network_find_switch_near(field, pos, 16.0f, domain);
    if (id != kNoNetworkNode) return id;
    id = network_find_switch_near(field, pos, kWorldExtent, domain);
    if (id != kNoNetworkNode) return id;
    const vec3 wp = wrap_pos(pos, kWorldExtent);
    std::uint16_t best = kNoNetworkNode;
    float bestD2 = 0.0f;
    for (std::size_t i = 0; i < field.nodes.size(); ++i) {
        const NetworkNode& nd = field.nodes[i];
        if (nd.ci >= kMacroCells) continue;
        if (!anyDomain && nd.domain != static_cast<std::uint8_t>(domain)) continue;
        if (nd.kind != static_cast<std::uint8_t>(NetworkNodeKind::Switch) &&
            nd.kind != static_cast<std::uint8_t>(NetworkNodeKind::Source))
            continue;
        int cx = 0, cy = 0, cz = 0;
        network_cell_coords(nd.ci, cx, cy, cz);
        const vec3 c{(static_cast<float>(cx) + 0.5f) * kCellSize,
                     (static_cast<float>(cy) + 0.5f) * kCellSize,
                     (static_cast<float>(cz) + 0.5f) * kCellSize};
        const float d2 = wrap_dist2(wp, c, kWorldExtent);
        if (best == kNoNetworkNode || d2 < bestD2) {
            best = static_cast<std::uint16_t>(i);
            bestD2 = d2;
        }
    }
    return best;
}

bool cell_has_gas(const World& w, int cx, int cy, int cz) {
    const int wx = wrap_macro(cx), wy = wrap_macro(cy), wz = wrap_macro(cz);
    const std::size_t ci = macro_index(wx, wy, wz);
    const SubField<CellType>* sm = w.subfields().find<CellType>(kSubMaterialName);
    const CellType* pg = sm != nullptr ? sm->page(ci) : nullptr;
    if (pg == nullptr) {
        const CellType m = w.grid().cell(wx, wy, wz);
        return m != kCellAir && material_phase(m) == MatPhase::Gas;
    }
    for (int i = 0; i < kSubVoxels; ++i)
        if (pg[i] != kCellAir && material_phase(pg[i]) == MatPhase::Gas) return true;
    return false;
}

std::uint32_t vent_gas_box(World& w, int x0, int y0, int z0, int rXY, int rZ,
                           std::vector<std::uint32_t>* dirtyCells) {
    constexpr std::uint32_t kBudget = 4096u;
    std::uint32_t vented = 0u;
    for (int dz = -rZ; dz <= rZ && vented < kBudget; ++dz) {
        for (int dy = -rXY; dy <= rXY && vented < kBudget; ++dy) {
            for (int dx = -rXY; dx <= rXY && vented < kBudget; ++dx) {
                const int cx = wrap_macro(x0 + dx), cy = wrap_macro(y0 + dy), cz = wrap_macro(z0 + dz);
                if (!cell_has_gas(w, cx, cy, cz)) continue;
                for (int sz = 0; sz < kSubDim && vented < kBudget; ++sz)
                    for (int sy = 0; sy < kSubDim && vented < kBudget; ++sy)
                        for (int sx = 0; sx < kSubDim && vented < kBudget; ++sx) {
                            const CellType m = sub_material_at(w, cx, cy, cz, sx, sy, sz);
                            if (m == kCellAir || material_phase(m) != MatPhase::Gas) continue;
                            if (write_matter_atom(w, cx, cy, cz, sx, sy, sz, kCellAir,
                                                  MatterWriteMode::ReplaceAirAndMedium,
                                                  dirtyCells) == MatterAtomStatus::Written)
                                ++vented;
                        }
            }
        }
    }
    return vented;
}

std::uint32_t vent_gas_near(World& w, const vec3& pos, std::vector<std::uint32_t>* dirtyCells) {
    const vec3 wp = wrap_pos(pos, kWorldExtent);
    const int x0 = cell_of_metres(wp.x), y0 = cell_of_metres(wp.y), z0 = cell_of_metres(wp.z);
    if (const std::uint32_t n = vent_gas_box(w, x0, y0, z0, 4, 2, dirtyCells); n > 0u) return n;
    int bx = x0, by = y0, bz = z0, bestD2 = 1 << 30;
    bool found = false;
    for (int dz = -3; dz <= 3; ++dz)
        for (int dy = -12; dy <= 12; ++dy)
            for (int dx = -12; dx <= 12; ++dx) {
                const int d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= bestD2 || !cell_has_gas(w, x0 + dx, y0 + dy, z0 + dz)) continue;
                bx = x0 + dx; by = y0 + dy; bz = z0 + dz; bestD2 = d2; found = true;
            }
    return found ? vent_gas_box(w, bx, by, bz, 3, 2, dirtyCells) : 0u;
}

SamosborForecast forecast_next_wave(std::uint32_t floorSeed, int floorZ, std::uint64_t simTick) {
    SamosborForecast out{};
    out.capturedTick = simTick;
    out.floor = static_cast<std::int16_t>(floorZ);
    const std::uint64_t baseSlot = simTick >> kSamosborSlotShift;
    constexpr std::uint64_t kMaxSlot = (~std::uint64_t{0}) >> kSamosborSlotShift;
    for (std::uint64_t i = 0; i <= 16ull && baseSlot < kMaxSlot && i < kMaxSlot - baseSlot; ++i) {
        SamosborWave w;
        samosbor_wave(floorSeed, floorZ, baseSlot + i, w);
        if (!w.hasWave || simTick >= w.activeEndTick) continue;
        out.nextWaveTick = w.waveStartTick;
        out.activeStartTick = w.activeStartTick;
        out.activeEndTick = w.activeEndTick;
        out.variant = w.variant;
        out.valid = true;
        return out;
    }
    return out;
}

void emit_program_noise(const ProgramWorldCtx& ctx, SoundRow row, float dbBoost,
                        ProgramConsequenceReport& rep) {
    if (ctx.noise == nullptr || ctx.layer == kInvalidLayer || row == SoundRow::Count) return;
    NoiseProfile p = sound_noise(row);
    p.levelDb += dbBoost;
    const std::uint32_t actorTok =
        ctx.actor == entt::null ? kNoiseAnonActor
                                : noise_actor_token(static_cast<std::uint32_t>(ctx.actor));
    if (noise_publish(*ctx.noise, ctx.layer, ctx.pos, p, actorTok) != 0u) {
        rep.noisePublished = true;
        rep.soundPlayed = row;
    }
}

} // namespace

ProgramConsequenceReport program_apply_session_consequence(const ProgramWorldCtx& ctx,
                                                           Entity session,
                                                           std::uint8_t actorSeat) {
    ProgramConsequenceReport rep{};
    if (ctx.reg == nullptr) return rep;
    if (ctx.state != nullptr && ctx.state->activeDepth > 0u) {
        rep.skippedIdempotent = true;
        ++ctx.state->idempotentSkips;
        return rep;
    }
    struct DepthGuard {
        ProgramWorldState* st;
        explicit DepthGuard(ProgramWorldState* s) : st(s) {
            if (st != nullptr) ++st->activeDepth;
        }
        ~DepthGuard() {
            if (st != nullptr && st->activeDepth > 0u) --st->activeDepth;
        }
    } guard(ctx.state);
    ProgramOutcome outcome{};
    const bool claimed = session_claim_outcome(*ctx.reg, session, actorSeat, outcome);
    rep.outcome = outcome;
    if (!claimed) {
        if (outcome.kind == ProgramOutcomeKind::Won || outcome.kind == ProgramOutcomeKind::Lost) {
            rep.skippedIdempotent = true;
            if (ctx.state != nullptr) ++ctx.state->idempotentSkips;
        }
        return rep;
    }
    const std::size_t effIdx = static_cast<std::size_t>(outcome.effect);
    if (effIdx == 0u || effIdx >= 5u) return rep;
    const ProgramConsequenceSpec& spec = kProgramConsequenceTable[effIdx];
    const std::uint32_t key = program_carrier_key(ctx.carrier, ctx.pos);
    const std::uint32_t jRow = program_journal_row_id(ctx.floor, key, outcome.effect);

    if (outcome.kind == ProgramOutcomeKind::Won) {
        if (ctx.triggers != nullptr && ctx.triggers->fired(jRow)) {
            rep.alreadySolved = true;
            rep.skippedIdempotent = true;
            if (ctx.state != nullptr) ++ctx.state->idempotentSkips;
            return rep;
        }
        if (ctx.state != nullptr) {
            ProgramTerminalRecord* rec =
                program_record_mut(*ctx.state, ctx.floor, key, outcome.effect);
            if (rec->solved != 0u) {
                rep.alreadySolved = true;
                rep.skippedIdempotent = true;
                ++ctx.state->idempotentSkips;
                return rep;
            }
            rec->solved = 1u;
            rec->cooldownUntil = 0u;
            ++ctx.state->winsApplied;
        }
        if (ctx.triggers != nullptr) ctx.triggers->mark_fired(jRow, ctx.simTick);
        rep.applied = true;
        bool primaryHit = false;
        switch (outcome.effect) {
            case ProgramEffectKind::PowerGrid: {
                if (ctx.network != nullptr && ctx.network->built()) {
                    std::uint16_t id = ctx.targetNodeId < ctx.network->nodes.size()
                                           ? ctx.targetNodeId
                                           : find_network_node(*ctx.network, ctx.pos,
                                                               NetworkDomain::Power, false);
                    if (id == kNoNetworkNode)
                        id = find_network_node(*ctx.network, ctx.pos, NetworkDomain::Power, true);
                    if (id < ctx.network->nodes.size()) {
                        const bool nextOn = ctx.network->nodes[id].enabled == 0u;
                        if (network_set_node_enabled(*ctx.network, id, nextOn, ctx.simTick)) {
                            rep.networkToggled = true;
                            rep.networkEnabledNow = nextOn;
                            rep.networkNodeId = id;
                            primaryHit = true;
                        }
                    }
                }
                break;
            }
            case ProgramEffectKind::PressureVent: {
                if (ctx.world != nullptr)
                    rep.gasAtomsVented = vent_gas_near(*ctx.world, ctx.pos, ctx.dirtyCells);
                if (ctx.world != nullptr && ctx.doors != nullptr && ctx.dirtyCells != nullptr) {
                    const std::uint32_t did =
                        door_query_near_closed(*ctx.world, *ctx.doors, ctx.pos);
                    if (did != kNoPortal && did < ctx.doors->list.size()) {
                        door_open(*ctx.world, ctx.doors->list[did], *ctx.dirtyCells);
                        rep.doorOpened = true;
                    }
                }
                if (ctx.network != nullptr && ctx.network->built()) {
                    const std::uint16_t wn =
                        find_network_node(*ctx.network, ctx.pos, NetworkDomain::Water, false);
                    if (wn < ctx.network->nodes.size() && ctx.network->nodes[wn].enabled == 0u &&
                        network_set_node_enabled(*ctx.network, wn, true, ctx.simTick)) {
                        rep.networkToggled = true;
                        rep.networkEnabledNow = true;
                        rep.networkNodeId = wn;
                    }
                }
                primaryHit = rep.gasAtomsVented > 0u || rep.doorOpened || rep.networkToggled;
                break;
            }
            case ProgramEffectKind::SignalIntel: {
                const SamosborForecast f =
                    forecast_next_wave(ctx.floorSeed, ctx.floor, ctx.simTick);
                if (f.valid) {
                    if (ctx.state != nullptr) ctx.state->forecast = f;
                    rep.forecastRecorded = true;
                    primaryHit = true;
                }
                break;
            }
            case ProgramEffectKind::TapeAccess: {
                const Entity unlocked = container_unlock_near(
                    *ctx.reg, ctx.layer, ctx.pos, ctx.targetContainer, ctx.bus);
                if (unlocked != entt::null) {
                    rep.containerUnlocked = true;
                    rep.unlockedContainer = unlocked;
                    primaryHit = true;
                }
                break;
            }
            case ProgramEffectKind::None:
                break;
        }
        emit_program_noise(ctx, spec.winSound, 0.0f, rep);
        if (ctx.chron != nullptr) {
            const NpcRef* nr = ctx.actor != entt::null && ctx.reg->valid(ctx.actor)
                                   ? ctx.reg->try_get<const NpcRef>(ctx.actor)
                                   : nullptr;
            const NpcHandle h = nr != nullptr ? npc_handle(nr->id, nr->gen) : kInvalidHandle;
            const vec3 wp = wrap_pos(ctx.pos, kWorldExtent);
            const RoomId rid = ctx.rooms != nullptr
                                   ? room_at(*ctx.rooms, cell_of_metres(wp.x),
                                             cell_of_metres(wp.y), cell_of_metres(wp.z))
                                   : kNoRoom;
            rep.chronicleFiled =
                ctx.chron->file(ctx.simTick, kVerbHeal, h, kInvalidHandle, ctx.floor, rid);
        }
        const std::uint32_t xp =
            static_cast<std::uint32_t>(primaryHit ? spec.winXpBase : spec.fallbackXpBase) +
            static_cast<std::uint32_t>(outcome.quality / 10u);
        if (ctx.bus != nullptr && xp > 0u) {
            deed_publish(*ctx.bus, kVerbFulfil, ctx.actor, kDeedNotPerson, ctx.pos,
                         ctx.simTick, xp);
            rep.xpPublished = xp;
        }
        return rep;
    }

    if (outcome.kind != ProgramOutcomeKind::Lost) return rep;
    if (ctx.state != nullptr &&
        program_terminal_on_cooldown(*ctx.state, ctx.floor, key, outcome.effect, ctx.simTick)) {
        rep.skippedIdempotent = true;
        ++ctx.state->idempotentSkips;
        return rep;
    }
    rep.applied = true;
    rep.cooldownUntil = ctx.simTick + kProgramFailCooldownTicks;
    if (ctx.state != nullptr) {
        ProgramTerminalRecord* rec =
            program_record_mut(*ctx.state, ctx.floor, key, outcome.effect);
        if (rep.cooldownUntil > rec->cooldownUntil) rec->cooldownUntil = rep.cooldownUntil;
        ++ctx.state->failsApplied;
    }
    const float sevBoost = static_cast<float>(outcome.severity) * 0.08f;
    emit_program_noise(ctx, spec.failSound, spec.failNoiseBoostDb + sevBoost, rep);
    if (spec.failDmgBase > 0u && ctx.pool != nullptr && ctx.actor != entt::null &&
        ctx.reg->valid(ctx.actor)) {
        const auto raw = static_cast<std::int16_t>(
            spec.failDmgBase + (spec.failDmgDiv > 0u ? outcome.severity / spec.failDmgDiv : 0u));
        const DamageResult dr = apply_damage(
            *ctx.reg, *ctx.pool, ctx.actor, raw, DamageChannel::Kinetic, kWorldActor,
            ctx.world != nullptr ? &ctx.world->grid() : nullptr, nullptr,
            ctx.world != nullptr ? &ctx.world->gravity() : nullptr, 0u, nullptr,
            ctx.simTick, ctx.noise);
        rep.operatorDamage = dr.applied;
    }
    return rep;
}

std::size_t program_format_forecast_ru(const SamosborForecast& f,
                                       std::uint64_t nowTick, char* out,
                                       std::size_t cap) {
    if (out == nullptr || cap == 0u || !f.valid) return 0u;
    const char* vName = samosbor_variant_name_ru(f.variant);
    int w = 0;
    if (nowTick < f.nextWaveTick) {
        const std::uint64_t remSec =
            ((f.nextWaveTick - nowTick) * static_cast<std::uint64_t>(kSimStepMs) + 999ull) /
            1000ull;
        w = std::snprintf(out, cap, "Пеленг (этаж %d): %s через %llu:%02llu",
                          static_cast<int>(f.floor), vName,
                          static_cast<unsigned long long>(remSec / 60ull),
                          static_cast<unsigned long long>(remSec % 60ull));
    } else if (nowTick < f.activeEndTick) {
        const std::uint64_t remSec =
            ((f.activeEndTick - nowTick) * static_cast<std::uint64_t>(kSimStepMs) + 999ull) /
            1000ull;
        w = std::snprintf(out, cap, "Пеленг (этаж %d): %s идёт, ещё %llu с",
                          static_cast<int>(f.floor), vName,
                          static_cast<unsigned long long>(remSec));
    } else {
        w = std::snprintf(out, cap, "Пеленг (этаж %d): волна %s прошла",
                          static_cast<int>(f.floor), vName);
    }
    if (w < 0) { out[0] = '\0'; return 0u; }
    return static_cast<std::size_t>(w) < cap ? static_cast<std::size_t>(w) : cap - 1u;
}

std::size_t program_format_report_ru(const ProgramConsequenceReport& rep,
                                     char* out, std::size_t cap) {
    if (out == nullptr || cap == 0u) return 0u;
    int w = 0;
    const std::size_t effIdx = static_cast<std::size_t>(rep.outcome.effect);
    if (rep.alreadySolved) {
        w = std::snprintf(out, cap, "Узел уже отработан, повторного отклика не будет.");
    } else if (!rep.applied || effIdx == 0u || effIdx >= 5u) {
        out[0] = '\0';
        return 0u;
    } else if (rep.outcome.kind == ProgramOutcomeKind::Lost) {
        w = std::snprintf(out, cap, "%s", kProgramConsequenceTable[effIdx].failTextRu);
    } else if (rep.outcome.kind == ProgramOutcomeKind::Won) {
        switch (rep.outcome.effect) {
            case ProgramEffectKind::PowerGrid:
                w = rep.networkToggled
                        ? std::snprintf(out, cap, "Реле щёлкнуло: щиток #%u %s.",
                                        static_cast<unsigned>(rep.networkNodeId),
                                        rep.networkEnabledNow ? "под напряжением" : "обесточен")
                        : std::snprintf(out, cap, "Реле щёлкнуло: шина под нагрузкой.");
                break;
            case ProgramEffectKind::PressureVent:
                w = rep.gasAtomsVented > 0u
                        ? std::snprintf(out, cap, "Клапан стравил %u ед. газа, воздух чище.",
                                        static_cast<unsigned>(rep.gasAtomsVented))
                        : (rep.doorOpened
                               ? std::snprintf(out, cap, "Пневмозатвор шипнул и отпустил створку.")
                               : std::snprintf(out, cap, "Манометры встали в норму, трасса держит."));
                break;
            case ProgramEffectKind::SignalIntel:
                w = std::snprintf(out, cap,
                                  rep.forecastRecorded
                                      ? "Пеленг пойман: окно Самосбора в Журнале и Хрущнете."
                                      : "Частота поймана, эфир чистый.");
                break;
            case ProgramEffectKind::TapeAccess:
                w = std::snprintf(out, cap,
                                  rep.containerUnlocked
                                      ? "Лента прошла: ближайший замок отщёлкнул."
                                      : "Лента считана, архивный код записан.");
                break;
            case ProgramEffectKind::None:
                break;
        }
    }
    if (w < 0) { out[0] = '\0'; return 0u; }
    return static_cast<std::size_t>(w) < cap ? static_cast<std::size_t>(w) : cap - 1u;
}

} // namespace giga::game
