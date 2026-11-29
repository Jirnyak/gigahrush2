#include "game/rebake.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "game/embody.h" // kBodyClearanceSub — габарит всех нав-бейков
#include "world/macro_grid.h"

namespace giga::game {

namespace {
inline float ms_between(std::chrono::steady_clock::time_point a,
                        std::chrono::steady_clock::time_point b) {
    return std::chrono::duration<float, std::milli>(b - a).count();
}
} // namespace

RebakeScheduler::RebakeScheduler() {
    // max(2, hw/2) — вывод в заголовке у set_rebake_threads.
    int hw = static_cast<int>(std::thread::hardware_concurrency());
    if (hw < 1) hw = 1;
    rebakeThreads_ = hw / 2 < 2 ? 2 : hw / 2;
}

RebakeScheduler::~RebakeScheduler() {
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
}

void RebakeScheduler::join_worker() {
    if (worker_.joinable()) worker_.join();
    running_ = false;
}

void RebakeScheduler::set_light_table(const LightVisLamp* lamps, std::size_t n,
                                      std::uint32_t slots,
                                      std::uint32_t tableGen) {
    lampsLive_.assign(lamps, lamps + n);
    lightSlots_ = slots;
    lightTableTag_ = tableGen;
    // Состав таблицы изменился (рождение/смерть лампы) — следующий
    // Rebake-цикл обязан печь свет ПОЛНОСТЬЮ (форма: слоты).
    ++lightTableGen_;
    // ...и этот цикл обязан СЛУЧИТЬСЯ: таблица ламп — такой же вход бейка,
    // как клетки, поэтому её смена поднимает поколение мира сама.
    ++worldGen_;
}

void RebakeScheduler::sync_shadow() {
    // Теневая сетка догоняет живую O(1)-копиями ровно карвнутых клеток —
    // зовётся ТОЛЬКО при стоящем воркере (обе start_* сначала джойнят).
    // Идемпотентно: возврат клеток из отменённого цикла копирует их дважды.
    if (shadowGrid_ == nullptr || liveGrid_ == nullptr) return;
    const std::vector<SubMask>& masks = liveGrid_->masks();
    const std::vector<CellType>& types = liveGrid_->types();
    for (std::uint32_t idx : carvedSinceLight_) {
        const int x = static_cast<int>(idx % kMacroDim);
        const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
        const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
        shadowGrid_->mask(x, y, z) = masks[idx];
        shadowGrid_->set_cell(x, y, z, types[idx]);
    }
}

void RebakeScheduler::start_light_patch() {
    // Воркер свободен (running_ проверен вызывающим). Карвы уезжают в
    // carvedSnap_ — новые, пришедшие во время полёта, лягут в свежий список
    // и запустят следующий цикл (стандартный приём генераций, гонок нет по
    // построению).
    join_worker();
    discard_pending();
    cancel_.store(false, std::memory_order_relaxed);

    // Тень догоняет мир ДО отъёма списка (sync читает его же); копий мира
    // на главном потоке больше нет (59.21) — только O(1)-долив.
    const auto tSnap = std::chrono::steady_clock::now();
    sync_shadow();
    snapCopyMs_ = ms_between(tSnap, std::chrono::steady_clock::now());
    carvedSnap_ = std::move(carvedSinceLight_);
    carvedSinceLight_.clear();
    std::sort(carvedSnap_.begin(), carvedSnap_.end());
    carvedSnap_.erase(std::unique(carvedSnap_.begin(), carvedSnap_.end()),
                      carvedSnap_.end());
    lampsSnap_ = lampsLive_;
    snapGen_ = worldGen_;

    running_ = true;
    mode_ = Mode::LightPatch;
    const int threads = rebakeThreads_;
    worker_ = std::thread([this, threads]() {
        if (shadowGrid_ != nullptr)
            bake_light_visibility_patch(*shadowGrid_, lampsSnap_.data(),
                                        lampsSnap_.size(), carvedSnap_.data(),
                                        carvedSnap_.size(), pendingPatch_,
                                        threads, &cancel_);
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::discard_pending() {
    // ОСВОБОДИТЬ, не clear(): clear() хранит capacity мёртвыми байтами ровно в
    // самый голодный момент. Решёточные 128 МиБ, ради которых это правило и
    // писалось, умерли вместе с бейком (§88/F.2 шаг 3) — правило осталось, его
    // предмет теперь зоны и свет.
    zonesPending_ = ZoneNav{};
    pendingLight_ = LightVisBake{};
    pendingPatch_ = LightVisPatch{};
    // Карвы отменённого цикла — назад в живой список: выброс оставил бы их
    // клетки навсегда непокрытыми патчем (карв-долг обязан быть допечён).
    carvedSinceLight_.insert(carvedSinceLight_.end(), carvedSnap_.begin(),
                             carvedSnap_.end());
    carvedSnap_.clear();
    // shadowGrid_ НЕ трогаем: тень — резидент этажа, воркер её только читал.
    lightDone_.store(false, std::memory_order_relaxed);
    exited_.store(false, std::memory_order_relaxed);
    lightSwapped_ = false;
    freshLightAsync_ = false; // отменённый машинный Fresh свет не свапает
    freshLightBaked_ = false;
}

void RebakeScheduler::cancel() {
    if (running_) cancel_.store(true, std::memory_order_relaxed);
}

void RebakeScheduler::start_fresh(const MacroGrid& grid, FloorKind kind,
                                  int floorNumber, const FloorRooms* rooms,
                                  GravityRegime gravity, bool lightAsync) {
    // Любой бейк в полёте — отменить и джойнить. Отмена узловая, так что join
    // здесь — десятки мс, не секунды: это и есть «F9/травел отменяет и едет».
    // Цена джойна — в приборе входа ниже: «десятки мс» — обещание, не замер.
    const auto tJoin = std::chrono::steady_clock::now();
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    const double joinMs = std::chrono::duration<double, std::milli>(
                              std::chrono::steady_clock::now() - tJoin)
                              .count();
    cancel_.store(false, std::memory_order_relaxed);
    discard_pending();
    // Карв-долг света — прошлого этажа: Fresh печёт текущую геометрию с нуля.
    carvedSinceLight_.clear();
    carvedSnap_.clear();
    patchChangedCells_.clear();
    lightPatchPending_ = false;

    (void)kind; // вид этажа печь не читает — поле kind_ было write-only
    floorNumber_ = floorNumber;

    // Оба живых оракула — с текущей геометрии, на всех ядрах (build сам
    // parallel_for). Двери к этому моменту все открыты (door_build зовётся до
    // begin_floor_nav и оставляет Open), так что премиса all-open впекается в
    // оракулы по построению — и patch_carved_cells её дальше хранит.
    const auto tClear = std::chrono::steady_clock::now();
    navClear_.build(grid);
    const double clearMs = std::chrono::duration<double, std::milli>(
                               std::chrono::steady_clock::now() - tClear)
                               .count();
    // Свету битсета мало — его лучи субвоксельные (S2): Fresh печёт прямо с
    // живой сетки (мы на главном потоке); фоновые циклы читают ТЕНЬ —
    // резидентную копию, которую sync_shadow дальше правит O(1) на карв
    // (59.21: копия мира на каждый цикл мертва). Единственная полная копия —
    // здесь, на входе этажа, где кадр и так платит генерацию/загрузку.
    liveGrid_ = &grid;
    const auto tShadow = std::chrono::steady_clock::now();
    shadowGrid_ = std::make_unique<MacroGrid>(grid);
    const double shadowMs = std::chrono::duration<double, std::milli>(
                                std::chrono::steady_clock::now() - tShadow)
                                .count();
    // ПРИБОР ВХОДА: джойн чужого бейка + два полных обхода объёма подряд.
    std::fprintf(stderr,
                 "[entry] prior bake join %.1f ms | clearance build %.1f ms | "
                 "shadow grid copy %.1f ms\n",
                 joinMs, clearMs, shadowMs);

    // Секция rooms УМЕРЛА (rooms-object F): комнаты — раскраска roomAt,
    // штампуется rooms_declare на входе; flow-полей по виду больше нет.

    // Свет. Дев-швы (lightAsync=false) — СИНХРОННО на всех ядрах: видимый
    // вход не терпит грязных клеток («войти со всеми грязными» стоило бы
    // десятки мс КАЖДОГО кадра первые секунды), и для прибора этот вывод в
    // силе. МАШИННЫЙ путь (lightAsync=true, рамка владельца 2026-11-08) — в
    // воркере ниже, с теневой копии: за закрытыми створками грязного света
    // не видит никто, а створки ждут Fresh-свапа уровнем nav.ready(), на
    // котором свет и ложится вместе с зонами.
    //
    // ХОД H ПОСТРОЕН (matwej.md §13; замер 2026-11-04: 1083/2302 мс на этажах
    // 0-1, 199 на 6 — «0.1-0.3 с принято» протухло в 7-10 раз). Лечение — НЕ
    // асинхронность (она вернула бы грязные клетки в кадр), а дисковый кэш:
    // ключ контент-адресный (маски+типы+лампы+slots, [light_vis_bake.h]) —
    // протухших записей не существует по построению, generate-ветка покрыта
    // без CRC-бухгалтерии. HIT заменяет бейк чтением; MISS печёт как пёк и
    // отдаёт свежее состояние хуку store. Пост-рестор-карвы догоняют патчем
    // (`patch_carved_cells`) ОБЕ ветки одинаково — в кэш едет только Fresh.
    // Кэш жив и в воркерной ветке: промах там ЗАКОНЕН почти всегда (этаж
    // мутирует за минуты жизни), но HIT после F9-круга остаётся HIT'ом.
    //
    // Цена печатается вслух — правило «бейк без замера прячет свою регрессию».
    freshLightAsync_ = lightAsync;
    freshLightBaked_ = false;
    if (lightAsync) {
        // Снапшоты для воркера — ровно те, которыми живёт Rebake-цикл:
        // лампы по значению, теги состава на старте полёта.
        lampsSnap_ = lampsLive_;
        lightTableGenSnap_ = lightTableGen_;
        lightTableTagSnap_ = lightTableTag_;
    } else {
        std::uint64_t cacheKey = 0;
        double keyMs = 0.0;
        bool cached = false;
        if (lightCacheLoad_ || lightCacheStore_) {
            const auto tKey = std::chrono::steady_clock::now();
            cacheKey = light_vis_cache_key(grid, lampsLive_.data(),
                                           lampsLive_.size(), lightSlots_);
            keyMs = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tKey)
                        .count();
        }
        if (lightCacheLoad_) {
            const auto tLoad = std::chrono::steady_clock::now();
            cached = lightCacheLoad_(cacheKey, lightVis_);
            if (cached)
                std::fprintf(
                    stderr,
                    "[lightvis] floor %d CACHED: %u lamps -> %u lit cells "
                    "(mean %.1f packed %.1f max %u/cell, overflow %u), "
                    "R_max %.1f m, key %.1f + load %.1f ms (bake skipped)\n",
                    floorNumber, lightVis_.lampCount, lightVis_.litCells,
                    lightVis_.meanPerCell, lightVis_.packedMeanPerCell,
                    lightVis_.maxPerCell, lightVis_.overflowCells,
                    lightVis_.rMaxM, keyMs,
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tLoad)
                        .count());
        }
        if (!cached) {
            bake_light_visibility(grid, lampsLive_.data(), lampsLive_.size(),
                                  lightSlots_, lightVis_, /*threads=*/0,
                                  nullptr);
            ++lightFullBakes_;
            if (lightCacheStore_) lightCacheStore_(cacheKey, lightVis_);
            std::fprintf(stderr,
                         "[lightvis] floor %d FRESH: %u lamps -> %u lit cells "
                         "(mean %.1f packed %.1f max %u/cell, overflow %u), "
                         "R_max %.1f m, "
                         "%.0f ms sync (key %.1f ms)\n",
                         floorNumber, lightVis_.lampCount, lightVis_.litCells,
                         lightVis_.meanPerCell, lightVis_.packedMeanPerCell,
                         lightVis_.maxPerCell, lightVis_.overflowCells,
                         lightVis_.rMaxM, lightVis_.bakeMs, keyMs);
        }
        lightGen_ = worldGen_;
        lightSwapPending_ = true;
        lightTableBakedGen_ = lightTableGen_; // Fresh = полный бейк состава
        lightTableBakedTag_ = lightTableTag_; // синхронно с живой таблицы
        // Пин видимости (образец GIGA_VERLET_PIN): хэш содержимого клеток
        // после Fresh-бейка; два прогона одного сида обязаны совпасть — И
        // между HIT/MISS кэша (кодек без потерь, бейк детерминирован): это
        // гейт хода H в обе полярности.
        static const bool kPin = std::getenv("GIGA_LIGHT_VIS_PIN") != nullptr;
        if (kPin)
            std::fprintf(stderr, "[lightvis-pin] floor %d fnv=%016llx\n",
                         floorNumber,
                         static_cast<unsigned long long>(
                             light_vis_fnv(lightVis_)));
    }

    // Живой nav-граф освободить сразу: до свапа ready() == false и толпа
    // стоит, а не ходит по геометрии чужого этажа (семантика AsyncBake).
    forget_live_graph();

    // Снапшот по значению — воркер не знает про World вообще.
    snapClear_.vals = navClear_.vals;
    // Вход нава по зонам — тем же снапшотом по значению. Копируется ТОЛЬКО
    // раскраска: списка комнат, бинов и потолков бейку зон не нужно, а тащить их
    // значило бы копировать 304 КиБ потолков на каждый вход впустую.
    haveZones_ = rooms != nullptr && !rooms->roomAt.empty();
    if (haveZones_) {
        snapRooms_.roomAt = rooms->roomAt;
        snapRooms_.features.assign(rooms->features.size(), RoomFeature{});
        snapGravity_ = gravity;
    }
    snapGen_ = worldGen_;
    bakedGen_ = worldGen_;
    lastSeenGen_ = worldGen_;
    haveDirty_ = false;
    lastRebakeDurTicks_ = 0;
    lastStartTick_ = 0;

    running_ = true;
    mode_ = Mode::Fresh;
    worker_ = std::thread([this]() {
        using clock = std::chrono::steady_clock;
        // СВЕТ ПЕРВЫМ (порядок — тот же, что у Rebake-цикла: заметнее всего),
        // с теневой копии — она снята этим же входом строкой выше и
        // бит-в-бит равна живой сетке (гейт: fnv async == fnv sync). Кэш
        // хода H целиком здесь же: ключ (единицы мс), чтение HIT'а, запись
        // MISS'а — кадру входа от света не остаётся ничего.
        if (freshLightAsync_ && shadowGrid_ != nullptr) {
            std::uint64_t cacheKey = 0;
            double keyMs = 0.0;
            bool cached = false;
            if (lightCacheLoad_ || lightCacheStore_) {
                const auto tKey = clock::now();
                cacheKey = light_vis_cache_key(*shadowGrid_, lampsSnap_.data(),
                                               lampsSnap_.size(), lightSlots_);
                keyMs = ms_between(tKey, clock::now());
            }
            if (lightCacheLoad_) {
                const auto tLoad = clock::now();
                cached = lightCacheLoad_(cacheKey, pendingLight_);
                if (cached)
                    std::fprintf(
                        stderr,
                        "[lightvis] floor %d CACHED worker: %u lamps -> %u "
                        "lit cells, R_max %.1f m, key %.1f + load %.1f ms "
                        "(bake skipped)\n",
                        floorNumber_, pendingLight_.lampCount,
                        pendingLight_.litCells, pendingLight_.rMaxM, keyMs,
                        ms_between(tLoad, clock::now()));
            }
            if (!cached) {
                bake_light_visibility(*shadowGrid_, lampsSnap_.data(),
                                      lampsSnap_.size(), lightSlots_,
                                      pendingLight_, /*threads=*/0, &cancel_);
                if (!cancel_.load(std::memory_order_relaxed)) {
                    freshLightBaked_ = true;
                    // Отменённый бейк — мусор по контракту, в кэш не едет.
                    if (lightCacheStore_)
                        lightCacheStore_(cacheKey, pendingLight_);
                    std::fprintf(
                        stderr,
                        "[lightvis] floor %d FRESH worker: %u lamps -> %u lit "
                        "cells (overflow %u), R_max %.1f m, %.0f ms async "
                        "(key %.1f ms)\n",
                        floorNumber_, pendingLight_.lampCount,
                        pendingLight_.litCells, pendingLight_.overflowCells,
                        pendingLight_.rMaxM, pendingLight_.bakeMs, keyMs);
                }
            }
            // Пин видимости — тот же гейт хода H (HIT/MISS бит-в-бит), из
            // воркера: вход бейка — копия, выход обязан совпасть с
            // синхронным дев-швом той же геометрии.
            static const bool kPinW =
                std::getenv("GIGA_LIGHT_VIS_PIN") != nullptr;
            if (kPinW && !cancel_.load(std::memory_order_relaxed))
                std::fprintf(stderr, "[lightvis-pin] floor %d fnv=%016llx\n",
                             floorNumber_,
                             static_cast<unsigned long long>(
                                 light_vis_fnv(pendingLight_)));
        }
        const auto t0 = clock::now();
        if (haveZones_)
            game::bake_zone_nav(snapRooms_, snapClear_, kBodyClearanceSub,
                                snapGravity_, zonesPending_, /*threads=*/0);
        const auto t1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed)) zonesMs_ = ms_between(t0, t1);
        // release: main прочтёт готовые pending_* после acquire в step().
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::start_prebuild(std::function<void()> job) {
    // Цикл в полёте — отменить и джойнить (узловая гранулярность — десятки
    // мс): поездка главнее фонового допекания, а его долг никуда не денется —
    // bakedGen < worldGen переживёт Prebuild, и цикл перезапустится сам.
    cancel_.store(true, std::memory_order_relaxed);
    join_worker();
    cancel_.store(false, std::memory_order_relaxed);
    discard_pending();
    prebuiltPending_ = false;

    // Живая сторона ЭТОГО этажа не трогается ничем: ни графа, ни тени, ни
    // карв-долга — источник живёт по stale до самого свапа поездки.
    running_ = true;
    mode_ = Mode::Prebuild;
    worker_ = std::thread([this, job = std::move(job)]() {
        job();
        exited_.store(true, std::memory_order_release);
    });
}

void RebakeScheduler::start_rebake(std::uint64_t simTick) {
    join_worker(); // не бежит (running_ проверен вызывающим) — страховка
    discard_pending();
    cancel_.store(false, std::memory_order_relaxed);

    // Снапшот по значению: клиренс-поле нава (4 МиБ, доли мс) + телесный
    // битсет комнат (256 KiB) и копия статик-таблицы ламп (12.5k × 16 Б ≈
    // 200 КБ); субвоксельные лучи света (S2) читают резидентную ТЕНЬ,
    // доливаемую sync_shadow O(1)-копиями карвнутых клеток (59.21 — копия
    // мира на каждый цикл мертва). Дальше живой мир может меняться сколько
    // угодно — воркер его не видит, а расхождение честно останется как
    // bakedGen < worldGen после свапа.
    snapClear_.vals = navClear_.vals;
    // Тень догоняет мир O(1)-доливом — копия 134 МиБ мертва (59.21).
    const auto tSnap = std::chrono::steady_clock::now();
    sync_shadow();
    snapCopyMs_ = ms_between(tSnap, std::chrono::steady_clock::now());
    lampsSnap_ = lampsLive_;
    // Карв-долг света уезжает в carvedSnap_ (на отмене — вернётся). Свет
    // цикла: ПОЛНЫЙ, если менялся состав таблицы (рождение/смерть лампы) или
    // дедлайн формы; иначе — ПАТЧЕМ этого же долга (гарантия: ни один карв не
    // остаётся непокрытым, каким бы расписанием ни шли циклы). Если долга нет
    // и полный не нужен — секции света в цикле нет вовсе.
    carvedSnap_.insert(carvedSnap_.end(), carvedSinceLight_.begin(),
                       carvedSinceLight_.end());
    carvedSinceLight_.clear();
    std::sort(carvedSnap_.begin(), carvedSnap_.end());
    carvedSnap_.erase(std::unique(carvedSnap_.begin(), carvedSnap_.end()),
                      carvedSnap_.end());
    const bool overdue =
        haveDirty_ && simTick - firstDirtyTick_ >= kRebakeDeadlineTicks;
    cycleLightFull_ = (lightTableGen_ != lightTableBakedGen_) || overdue;
    lightTableGenSnap_ = lightTableGen_;
    lightTableTagSnap_ = lightTableTag_; // состав, который бейк УВИДИТ
    if (!cycleLightFull_ && carvedSnap_.empty())
        lightSwapped_ = true; // свету нечего делать — секция закрыта заранее
    snapGen_ = worldGen_;
    lastStartTick_ = simTick;

    running_ = true;
    mode_ = Mode::Rebake;
    const int threads = rebakeThreads_;
    const int number = floorNumber_;
    worker_ = std::thread([this, threads, number]() {
        using clock = std::chrono::steady_clock;
        // Порядок — решение владельца (light-visibility-bake.md §финал):
        // СВЕТ ПЕРВЫМ, перед путями и всем остальным — он заметнее всего, а
        // его свап ужимает раздутые карвами списки клеток и возвращает кадры
        // сразу; затем нав. После сноса решётки (§88/F.2 шаг 3) секций у
        // цикла ДВЕ, а не четыре: свет и зоны.
        if (shadowGrid_ != nullptr && cycleLightFull_) {
            bake_light_visibility(*shadowGrid_, lampsSnap_.data(),
                                  lampsSnap_.size(), lightSlots_,
                                  pendingLight_, threads, &cancel_);
            if (!cancel_.load(std::memory_order_relaxed)) {
                std::fprintf(
                    stderr,
                    "[lightvis] floor %d gen %llu rebaked FULL: %u lamps -> "
                    "%u lit cells (overflow %u) in %.0f ms @ %d threads\n",
                    number, static_cast<unsigned long long>(snapGen_),
                    pendingLight_.lampCount, pendingLight_.litCells,
                    pendingLight_.overflowCells, pendingLight_.bakeMs,
                    threads);
                lightDone_.store(true, std::memory_order_release);
            }
        } else if (shadowGrid_ != nullptr && !carvedSnap_.empty()) {
            // Таблица не менялась — долг цикла закрывает дельта-патч
            // (та же гарантия покрытия при в разы меньшей работе).
            bake_light_visibility_patch(*shadowGrid_, lampsSnap_.data(),
                                        lampsSnap_.size(), carvedSnap_.data(),
                                        carvedSnap_.size(), pendingPatch_,
                                        threads, &cancel_);
            if (!cancel_.load(std::memory_order_relaxed))
                lightDone_.store(true, std::memory_order_release);
        }
        // Секция rooms умерла (rooms-object F), секция решётки — 2026-10-12
        // (§88/F.2 шаг 3). Фоновому циклу остались СВЕТ и ЗОНЫ, и зоны печёт
        // тот же снапшот оракула: карв протёк в него дренажом, значит зоны
        // перепекаются ровно тем же механизмом, а не вторым (§88/F, «единая
        // система»).
        const auto t0 = clock::now();
        if (haveZones_)
            game::bake_zone_nav(snapRooms_, snapClear_, kBodyClearanceSub,
                                snapGravity_, zonesPending_, threads);
        const auto t1 = clock::now();
        if (!cancel_.load(std::memory_order_relaxed)) {
            zonesMs_ = ms_between(t0, t1);
            // Строка-замер: по ней уточняются kWorstBakeTicks и производные
            // SLA-константы на реальном железе (S11: вывод, не назначение).
            // Числа решётки (coarse 1.9 + fine 1.8 с) отсюда УШЛИ вместе с
            // бейком — и ровно их место в бюджете цикла теперь свободно.
            std::fprintf(stderr,
                         "[rebake] floor %d gen %llu baked: zones %.0f ms "
                         "= %.1f s @ %d threads | shadow sync %.2f ms MAIN\n",
                         number, static_cast<unsigned long long>(snapGen_),
                         zonesMs_, ms_between(t0, t1) / 1000.0f, threads,
                         snapCopyMs_);
        }
        exited_.store(true, std::memory_order_release);
    });
}

bool RebakeScheduler::step(std::uint64_t simTick) {
    // 1. Летопись мутаций: дебаунс меряется от ПОСЛЕДНЕЙ, дедлайн — от ПЕРВОЙ
    // незапечённой.
    if (worldGen_ != lastSeenGen_) {
        lastSeenGen_ = worldGen_;
        lastMutTick_ = simTick;
        if (!haveDirty_) {
            haveDirty_ = true;
            firstDirtyTick_ = simTick;
        }
    }

    // 2. Свап готовых секций — единственная точка записи живых структур.
    if (running_) {
        if (cancel_.load(std::memory_order_relaxed)) {
            // Отменённый результат — мусор по контракту: дождаться выхода
            // воркера и выбросить. Секции, свапнутые ДО отмены, легальны —
            // это цельные бейки старого снапшота.
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                discard_pending();
                cancel_.store(false, std::memory_order_relaxed);
                mode_ = Mode::Idle;
            }
        } else if (mode_ == Mode::Fresh) {
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                // Свет машинного Fresh ложится ЗДЕСЬ ЖЕ, где зоны, — створки
                // читают один уровень nav.ready(), третьего сигнала нет
                // (вывод у start_fresh).
                if (freshLightAsync_) {
                    lightVis_ = std::move(pendingLight_);
                    pendingLight_ = LightVisBake{};
                    lightGen_ = snapGen_;
                    lightSwapPending_ = true; // вызывающий перезальёт GPU
                    lightTableBakedGen_ = lightTableGenSnap_;
                    lightTableBakedTag_ = lightTableTagSnap_;
                    if (freshLightBaked_) ++lightFullBakes_;
                    freshLightAsync_ = false;
                }
                if (haveZones_) zones_ = std::move(zonesPending_);
                bakedGen_ = snapGen_;
                if (bakedGen_ == lastSeenGen_) {
                    haveDirty_ = false;
                } else {
                    // Мутации пришли во время входного бейка: дедлайн-часы
                    // перезапускаются от свапа — цикл догонит сам.
                    haveDirty_ = true;
                    firstDirtyTick_ = simTick;
                }
                mode_ = Mode::Idle;
                return true; // вызывающий делает finish_floor_nav
            }
        } else if (mode_ == Mode::Prebuild) {
            // Свапать нечего: продукт — World в нерезидентном слоте, которым
            // до этого кадра владел воркер. Здесь только передача владения
            // главному потоку (acquire ниже + join); сам свап делает
            // вызывающий (prebuild_finish + start_fresh целевого этажа).
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                mode_ = Mode::Idle;
                prebuiltPending_ = true;
            }
        } else if (mode_ == Mode::LightPatch) {
            // Свап дельта-патча: добавки вливаются в ЖИВЫЕ списки на главном
            // потоке (единственная точка записи, тот же закон, что у секций),
            // lightGen поднимается — грязные клетки шара чистеют, GPU-фоллбэк
            // умирает. bakedGen НЕ трогается: nav/rooms патч не печёт, полный
            // цикл останется должен и придёт своим расписанием.
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                const std::size_t changed = light_vis_apply_patch(
                    lightVis_, pendingPatch_, lampsSnap_.data(),
                    lampsSnap_.size(), &patchChangedCells_);
                lightGen_ = snapGen_;
                lightPatchPending_ = true; // вызывающий зальёт клетки на GPU
                std::fprintf(
                    stderr,
                    "[lightvis] floor %d gen %llu patch: %u lamps affected -> "
                    "%zu cells changed in %.1f ms @ %d threads | shadow sync "
                    "%.2f ms MAIN\n",
                    floorNumber_, static_cast<unsigned long long>(snapGen_),
                    pendingPatch_.affectedLamps, changed,
                    pendingPatch_.bakeMs, rebakeThreads_, snapCopyMs_);
                carvedSnap_.clear(); // допечены
                pendingPatch_ = LightVisPatch{};
                mode_ = Mode::Idle;
            }
        } else { // Mode::Rebake — посекционно: свет -> зоны
            if (!lightSwapped_ &&
                lightDone_.load(std::memory_order_acquire)) {
                if (cycleLightFull_) {
                    lightVis_ = std::move(pendingLight_);
                    pendingLight_ = LightVisBake{};
                    lightSwapPending_ = true; // перезалить GPU-грид целиком
                    lightTableBakedGen_ = lightTableGenSnap_;
                    // Тег состава — СНАПШОТНЫЙ, не текущий (находка №2
                    // аудита 2026-08-23): таблица могла смениться за время
                    // полёта бейка, легшие списки отражают снапшот.
                    lightTableBakedTag_ = lightTableTagSnap_;
                    ++lightFullBakes_;
                } else {
                    // Свет цикла — патчем: те же добавки в живые списки и
                    // частичная заливка, что у одиночного LightPatch.
                    const std::size_t changed = light_vis_apply_patch(
                        lightVis_, pendingPatch_, lampsSnap_.data(),
                        lampsSnap_.size(), &patchChangedCells_);
                    lightPatchPending_ = true;
                    std::fprintf(
                        stderr,
                        "[lightvis] floor %d gen %llu patch-in-cycle: %u "
                        "lamps affected -> %zu cells changed in %.1f ms\n",
                        floorNumber_,
                        static_cast<unsigned long long>(snapGen_),
                        pendingPatch_.affectedLamps, changed,
                        pendingPatch_.bakeMs);
                    pendingPatch_ = LightVisPatch{};
                }
                lightGen_ = snapGen_;
                lightSwapped_ = true;
                carvedSnap_.clear(); // долг покрыт (полным или патчем)
            }
            if (exited_.load(std::memory_order_acquire)) {
                join_worker();
                if (haveZones_) zones_ = std::move(zonesPending_);
                bakedGen_ = snapGen_;
                lastRebakeDurTicks_ = simTick - lastStartTick_;
                mode_ = Mode::Idle;
                // тень живёт дальше — транзиента цикла больше нет (59.21).
                // Транзиентного пика «старый + новый fine ~260 МиБ» тоже
                // больше нет: решётка снесена (§88/F.2 шаг 3), и на свапе
                // удваиваются только зоны (их замер печатает [zones]).
                std::fprintf(
                    stderr,
                    "[rebake] swap: floor %d gen %llu live | %llu ticks "
                    "start->swap | resident %.1f MiB\n",
                    floorNumber_,
                    static_cast<unsigned long long>(bakedGen_),
                    static_cast<unsigned long long>(lastRebakeDurTicks_),
                    static_cast<double>(resident_bytes()) /
                        (1024.0 * 1024.0));
                if (bakedGen_ == lastSeenGen_) {
                    haveDirty_ = false;
                } else {
                    haveDirty_ = true;
                    firstDirtyTick_ = simTick; // цикл перезапустится сам
                }
            }
        }
        return false;
    }

    // 3. Планировщик старта фонового цикла.
    if (!ready()) return false; // нет живого графа — Fresh ещё не свапнулся
    if (!navClear_.built()) return false;
    if (bakedGen_ == worldGen_) return false; // запечённое актуально
    const bool quiet = simTick - lastMutTick_ >= kRebakeQuietTicks;
    const bool overdue =
        haveDirty_ && simTick - firstDirtyTick_ >= kRebakeDeadlineTicks;
    const bool fullDue = (quiet || overdue) &&
                         simTick - lastStartTick_ >= lastRebakeDurTicks_;
    // 3а. Дельта-патч света (carve-hitch.md §3): дешёвый цикл со своим
    // коротким дебаунсом — грязное окно GPU-фоллбэка сжимается с секунд до
    // долей секунды. Полный цикл ГЛАВНЕЕ: если созрел он — стартует он (и
    // кроет те же карвы целиком), патч лишь заполняет паузу до него.
    if (!fullDue && lightVis_.valid() && !carvedSinceLight_.empty() &&
        simTick - lastMutTick_ >= kLightPatchQuietTicks) {
        start_light_patch();
        return false;
    }
    if (!fullDue) return false;
    start_rebake(simTick);
    return false;
}

void RebakeScheduler::patch_carved_cells(const MacroGrid& grid,
                                         const std::uint32_t* cells,
                                         std::size_t n) {
    if (!navClear_.built()) return;
    // ЧУЖОЙ ГРИД — НЕ МОЙ МИР. Оракул построен для грида, принятого
    // `start_fresh`; патч с другого грида записал бы в него клиренс чужого
    // этажа. Не гипотеза: в кадры пересадки лифта допекание уже принимало этаж
    // прибытия, а автомат и дверь этажа отправления ещё сдавали сюда свои
    // клетки вместе со СВОИМ гридом (найдено 2026-11-12).
    if (&grid != liveGrid_) return;
    const std::vector<CellType>& types = grid.types();
    const std::vector<SubMask>& masks = grid.masks();
    std::size_t aged = 0;  // клеток, РАЗОШЕДШИХСЯ с тем, что видел бейк
    // Клетка двери (по индексу, координатам). Премиса all-open ([game/door.h]):
    // оракулы построены на входе этажа при открытых дверях и обязаны её
    // хранить — честный патч по маске закрытой двери впёк бы дверь в фоновый
    // бейк. У гранного клиренса премиса живёт на уровне ГРАНИ: пропускается
    // любая грань, чей ВТОРОЙ конец — клетка двери (её половину перехода
    // считало открытое состояние).
    // Дверей нет — каждая грань патчится по живой геометрии.
    auto door_at = [](int, int, int) { return false; };
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t idx = cells[i];
        // Шесть граней карвнутой клетки: свои три плюс-нибла и плюс-ниблы
        // трёх минус-соседей ([world/clearance.h] patch — та же шестёрка,
        // здесь вручную ради дверного фильтра по граням).
        const int cx = static_cast<int>(idx % kMacroDim);
        const int cy = static_cast<int>((idx / kMacroDim) % kMacroDim);
        const int cz = static_cast<int>(idx / (kMacroDim * kMacroDim));
        for (int axis = 0; axis < 3; ++axis) {
            const int px = axis == 0 ? cx + 1 : cx;
            const int py = axis == 1 ? cy + 1 : cy;
            const int pz = axis == 2 ? cz + 1 : cz;
            if (!door_at(px, py, pz))
                navClear_.set_face(cx, cy, cz, axis,
                                   face_clearance_at(grid, cx, cy, cz, axis));
            const int mx = axis == 0 ? cx - 1 : cx;
            const int my = axis == 1 ? cy - 1 : cy;
            const int mz = axis == 2 ? cz - 1 : cz;
            if (!door_at(mx, my, mz))
                navClear_.set_face(mx, my, mz, axis,
                                   face_clearance_at(grid, mx, my, mz, axis));
        }
    }
    // Долг света — вход дельта-патча (carve-hitch.md §3): клетки копятся до
    // ближайшего цикла (патч или полный — кто раньше). ВСЕ клетки, включая
    // дверные: свет живёт по реальной геометрии. Дедуп — на старте цикла.
    //
    // «МИР ИЗМЕНИЛСЯ» СУДИТ МИР, А НЕ ВЫЗЫВАЮЩИЙ. Клетка состарила запечённое,
    // только если она РАЗОШЛАСЬ с теневой копией — тем, что видел последний
    // бейк. Запись, вернувшая клетку к запечённому виду (или вовсе её не
    // тронувшая: повторный штамп закрытой створки, одевание порталов до
    // `start_fresh`), ни долга, ни поколения не создаёт — иначе каждый вход на
    // этаж кончался бы холостым циклом. Клиренс выше патчится ВСЕГДА: он живой
    // оракул и обязан идти за миром, а не за тенью.
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t idx = cells[i];
        if (shadowGrid_ != nullptr) {
            const int x = static_cast<int>(idx % kMacroDim);
            const int y = static_cast<int>((idx / kMacroDim) % kMacroDim);
            const int z = static_cast<int>(idx / (kMacroDim * kMacroDim));
            const SubMask& was = shadowGrid_->mask(x, y, z);
            bool same = shadowGrid_->cell(x, y, z) == types[idx];
            for (std::size_t wd = 0; same && wd < kSubMaskWords; ++wd)
                same = was.words[wd] == masks[idx].words[wd];
            if (same) continue;
        }
        carvedSinceLight_.push_back(idx);
        ++aged;
    }
    // Поколение поднимает сам сток (довод в заголовке) — и только если хоть
    // одна клетка действительно состарила запечённое.
    if (aged != 0) ++worldGen_;
}

} // namespace giga::game
