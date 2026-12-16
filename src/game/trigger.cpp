#include "game/trigger.h"

#include <cstdio>

#include "core/rng.h"
#include "core/tick.h"
#include "core/wrap.h"
#include "game/chronicle.h"
#include "game/noise.h"
#include "game/samosbor.h"
#include "game/trigger_table.h"
#include "world/types.h"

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
    c.self = ctx.self;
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
                        const TriggerSamosborWave& w, SamosborBeat beat,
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

} // namespace

// Расписание самосбора: бывший slot_wave (samosbor.cpp); хеш-цепочка
// base→gate→rng не менялась ни битом — детерминизм этажей сохранён.

// 2^17 тиков = 1048.576 с (~17.5 мин, полсмены): вмещает самую длинную волну
void trigger_samosbor_wave(std::uint32_t floorSeed, int floorZ,
                           std::uint64_t slot, TriggerSamosborWave& out) {
    out = TriggerSamosborWave{};
    const std::uint64_t kMaxSlot = (~std::uint64_t{0}) >> kSamosborSlotShift;
    if (slot >= kMaxSlot) return;

    const std::uint32_t sLo = static_cast<std::uint32_t>(slot);
    const std::uint32_t sHi = static_cast<std::uint32_t>(slot >> 32);
    const std::uint32_t zU = static_cast<std::uint32_t>(floorZ);
    const std::uint32_t base = hash3(floorSeed ^ sHi, zU, sLo ^ 0x5A303B0Du);

    if (slot > 0ull) {
        const double slotMs = static_cast<double>(kSamosborSlotTicks) *
                              static_cast<double>(kSimStepMs);
        const double meanCycleMs =
            static_cast<double>(samosbor_duration_mean_ms(floorZ)) +
            static_cast<double>(samosbor_cooldown_mean_ms(floorZ));
        const double pWave = slotMs / meanCycleMs;
        if (pWave < 1.0) {
            SamosborRng gateRng{hash2(base, 0x11112222u)};
            if (static_cast<double>(samosbor_rand01(gateRng)) >= pWave) return;
        }
    }

    SamosborRng rng{hash2(base, 0x33334444u)};
    out.variant = samosbor_pick_variant(rng);
    const std::uint32_t durMs =
        samosbor_duration_ms(floorZ, out.variant, rng);
    const std::uint64_t warnTicks = ms_to_ticks(kSamosborWarningMs);
    const std::uint64_t afterTicks = ms_to_ticks(kSamosborAftermathMs);
    const std::uint64_t minLeadTicks = ms_to_ticks(kSamosborMinIdleMs);
    const std::uint64_t maxActiveTicks =
        kSamosborSlotTicks - minLeadTicks - warnTicks - afterTicks;
    const std::uint64_t activeTicks =
        std::min<std::uint64_t>(ms_to_ticks(durMs), maxActiveTicks);
    const std::uint64_t cycleTicks = warnTicks + activeTicks + afterTicks;
    const std::uint64_t slackTicks = kSamosborSlotTicks - minLeadTicks - cycleTicks;
    const std::uint64_t maxOffset = minLeadTicks + slackTicks;

    std::uint64_t lo = minLeadTicks;
    std::uint64_t hi = maxOffset;
    if (slot == 0ull) {
        const std::uint64_t firstMin =
            ms_to_ticks(kSamosborFirstTimerMinMs - kSamosborWarningMs);
        const std::uint64_t firstMax =
            ms_to_ticks(kSamosborFirstTimerMaxMs - kSamosborWarningMs);
        if (maxOffset >= firstMin) {
            lo = std::max(minLeadTicks, firstMin);
            hi = std::min(maxOffset, firstMax);
        }
    }
    const std::uint64_t span = hi > lo ? (hi - lo + 1ull) : 1ull;
    std::uint64_t startOffset =
        lo + static_cast<std::uint64_t>(static_cast<double>(samosbor_rand01(rng)) *
                                        static_cast<double>(span));
    if (startOffset > hi) startOffset = hi;

    const std::uint64_t slotStart = slot << kSamosborSlotShift;
    out.waveStartTick = slotStart + startOffset;
    out.activeStartTick = out.waveStartTick + warnTicks;
    out.activeEndTick = out.activeStartTick + activeTicks;
    const std::uint64_t sealBefore =
        ms_to_ticks(samosbor_seal_before_end_ms(out.variant));
    out.sealTick = out.activeEndTick - std::min(activeTicks, sealBefore);
    out.cycleEndTick = out.activeEndTick + afterTicks;
    out.warnMs = kSamosborWarningMs;
    out.activeMs = static_cast<std::uint32_t>(activeTicks * kSimStepMs);
    out.afterMs = kSamosborAftermathMs;
    out.hasWave = true;
}

std::size_t trigger_samosbor_rows(std::uint32_t floorSeed, int floorZ,
                                  std::uint64_t slot, TriggerRow* out,
                                  std::size_t cap) {
    TriggerSamosborWave w;
    trigger_samosbor_wave(floorSeed, floorZ, slot, w);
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

void TriggerSystem::init() {
    rowsCount_ = 0;
    journalCount_ = 0;
    floorZ_ = 0;
    floorSeed_ = 0;
    scheduledThrough_ = 0;
}

void TriggerSystem::set_floor(std::int16_t floorZ, std::uint32_t floorSeed,
                              std::uint64_t simTick) {
    floorZ_ = floorZ;
    floorSeed_ = floorSeed;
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
            if (r.pollPeriod == 0u || ctx.simTick % r.pollPeriod != 0u) continue;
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
            ctx.chron->file(ctx.simTick, args_u16(r, kTriggerArgsFactVerb),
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

} // namespace giga::game
