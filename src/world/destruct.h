// Universal destruction — the ONE way world geometry loses sub-voxels.
//
// Every consumer — pickaxe, bullet, explosive charge, samosbor, a monster
// chewing a wall — expresses itself as a CARVE: "apply `power` in this shape,
// with this deterministic seed". The carve consults the material of each
// sub-voxel it touches ([material_props.h]) and rolls removal; it never knows
// WHO hit. Context (what shape, what power, what happens to the debris) stays
// with the tool; physics of resistance stays here. That is the whole design.
//
// THE ROLL IS STATELESS AND DETERMINISTIC. Removal probability is
// power/hardness, decided by an integer hash of (seed, cell, sub-voxel) — no
// RNG stream, no stored HP. The server is the source of truth
// ([netcode-seam]): it picks the seed (e.g. tick ^ actor), carves, and the
// same op with the same seed reproduces bit-identically on any machine — so
// replays and late-joining clients replay carves instead of shipping masks.
// A hit below full hardness may need several swings (each swing = new seed =
// new roll), which reads as "chipping away" without a damage field — and a hit
// below a quarter of it never chips at all (endurance threshold, carve_roll).
//
// LAYERED MATERIALS. A cell is uniform (its CellType) until something paints
// or reveals layers; then the "sub_material" SubField ([subfield.h]) carries a
// per-sub-voxel id. Paint over concrete over iron is three hardness rows: a
// blast strips the paint everywhere (hardness 32 vs 256), pockmarks the
// concrete, and exposes what it cannot break.
//
// DETACHMENT. After removal, any 6-connected component of ≤ op.detachLimit
// solid sub-voxels left with no connection to a larger structure is deleted
// from the grid and returned in CarveResult::detached. That list is the
// HANDOFF SEAM to the render layer: simulation's contract ends at "these
// voxels, these materials, are no longer world" — the renderer fakes their
// fall/shatter however it likes ([render.md] one-way flow; it gets data, it
// owes nothing back). The bound matters on a torus: there is no "ground"
// component to anchor to, so "attached" is defined operationally as "the
// bounded flood-fill overflows the limit". Large undermined slabs therefore
// stay standing — their fate would belong to structural-collapse rules if the
// engine grows any (the sandpile module once named here was deleted 2026-08-10
// as dead code), not to a carve.
//
// NO REBAKE HAPPENS HERE. Deliberately. Collision is live (physics reads the
// masks), but every baked overlay goes stale by exactly the cells listed in
// CarveResult::dirtyCells. The CALLER owes, per the existing contracts:
//   * diffusion_mark_cell per dirty cell (O(1) patches);
//   * cubePass.invalidate() once, if anything was removed;
//   * RebakeScheduler::patch_carved_cells — the O(1) walk-bit patches that
//     keep the next background snapshot honest ([game/rebake.h]); the flow
//     fields themselves stay stale only until that scheduler's next
//     rebake-and-swap.
// Carving WHILE a bake is in flight is LEGAL: the worker reads a 256 KiB
// bitset snapshot, never these masks — doors.frozen and its gates are dead
// ([game/rebake.h]).
#pragma once
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/world.h"

namespace giga {

// The sub-voxel material field's registry name. Resolve once per op/build, not
// per voxel ([jirnyak.md] §7 — no string lookups in hot paths).
inline constexpr const char* kSubMaterialName = "sub_material";

// Absolute sub-voxel grid: 128 cells x 8 = 1024 per axis, a power of two, so
// toroidal wrap is a mask.
inline constexpr int kSubGridDim = kMacroDim * kSubDim;
inline constexpr int kSubGridMask = kSubGridDim - 1;

// One removed sub-voxel: packed cell index + sub bit, and the material it was.
// 8 bytes; `cell` is the flat macro_index, `bit` the sub_bit.
struct CarvedVoxel {
    std::uint32_t cell;
    std::uint16_t bit;
    CellType mat;
};

struct CarveOp {
    float x = 0, y = 0, z = 0; // centre, world metres (toroidal)
    float radius = 0;          // metres; power falls off quadratically to 0 here
    std::uint16_t power = 0;   // applied power at the centre (hardness scale)
    std::uint32_t seed = 0;    // deterministic stream id — server's choice
    // >0 — судья связности включён (бюджет ЕДИНЫЙ узловой kDetachNodeBudget,
    // само значение размера больше не ограничивает — атомный лимит 512 вешал
    // балки через шов, скриншот владельца 2026-08-25); <=0 — суд выключен.
    std::int32_t detachLimit = kSubVoxels;
};

struct CarveResult {
    std::vector<CarvedVoxel> destroyed;    // removed by the hit itself
    std::vector<CarvedVoxel> detached;     // removed as disconnected debris
    std::vector<std::uint32_t> dirtyCells; // unique macro cells whose mask changed
    void clear() {
        destroyed.clear();
        detached.clear();
        dirtyCells.clear();
    }
};

// Reusable flood-fill scratch so repeated carves allocate nothing after warmup
// (flat open-addressing table + queue; no unordered_map). `runs` parallels
// `slots`: which BFS run first visited a key, so a later run touching it knows
// it hit an already-judged (supported) region rather than its own frontier.
struct CarveScratch {
    std::vector<std::uint32_t> slots; // open addressing, stores key+1, 0=empty
    std::vector<std::uint32_t> runs;  // run id per slot (valid where slots!=0)
    std::vector<std::uint32_t> used;  // occupied slot indices, for cheap wipe

    // --- кэш иерархического судьи (живёт одну развёртку: маски не меняются,
    // конверсия трогает только материалы) --------------------------------
    std::vector<std::uint32_t> cellSlotKey; // open addressing: cell+1
    std::vector<std::uint32_t> cellSlotVal; // -> entry-индекс разбиения
    std::vector<std::uint32_t> cellSlotUsed;
    std::vector<std::uint32_t> partFirst;   // entry -> первый компонент
    std::vector<std::uint16_t> partCount;   // entry -> число компонентов
    std::vector<std::uint64_t> compWords;   // 8 слов маски на компонент
    std::vector<std::uint32_t> nodeQueue;   // BFS узлов: (cell<<8)|comp
};

// Бюджет обхода судьи связности — в УЗЛАХ (узел = 6-связный компонент атомов
// ОДНОЙ клетки). ВЫВОД: узел стоит ~десятки-сотни нс (полная клетка — один
// компонент без флуда, частичная — бит-флуд 8 слов до неподвижной точки +
// 6 гранных AND), целевой потолок суда — доли мс на карв при цене самого
// карва ~0.5-1 мс → 512 узлов. Покрытие: узел ≤ 512 атомов → кусок до
// ~260k атомов (512 клеток) судится ЧЕСТНО перечислением; больший — «сам
// дом», опёрт по определению (в изотропном торе земли нет — держит размер;
// решение владельца 2026-08-26, связность бинарна). Отсечка печатается
// (первый раз и каждую 1024-ю), молчаливых капов нет (S11).
inline constexpr std::int32_t kDetachNodeBudget = 512;

// The deterministic per-sub-voxel roll hash. Public so tests and future
// consumers (e.g. a client-side predictor) can reproduce the server's rolls.
std::uint32_t carve_hash(std::uint32_t seed, std::uint32_t cell,
                         std::uint32_t bit);

// ПОРОГ КАРВА — ПРЕДЕЛ ВЫНОСЛИВОСТИ (CANON S16.5, владелец 2026-11-29: порог
// из твёрдости, сравнение — с силой, ДОШЕДШЕЙ ДО АТОМА).
// ВЫВОД. Ролл «каждый удар снимает с вероятностью сила/твёрдость, без поля
// урона» есть усталость: материал копит циклы до разрушения. Ниже предела
// выносливости материал держит сколько угодно циклов — это и есть «удар
// слабее доли твёрдости не снимает ничего». Классическое отношение предела
// выносливости к пределу прочности по НАПРЯЖЕНИЮ ≈ 1/2 (сталь ~0,5, бетон
// ~0,55 — один закон на все строки, без колонки). Сила и твёрдость здесь —
// шкала ЭНЕРГИИ (урон падения = ½mv² [game/impact.cpp], урон заряда ∝ граммам
// ВВ [game/charge.h] charge_dmg), а энергия упругой деформации ∝ σ²: доля по
// энергии = (1/2)² = 1/4. Целочисленно: сила·4 < твёрдость → не снимает.
// Ни на одно оружие вывод не ссылается — кто из них что берёт, следует сам.
inline constexpr std::uint32_t kCarveEnduranceStressInv = 2;  // σ_вын/σ_пр = 1/2
inline constexpr std::uint32_t kCarveEnduranceInv =
    kCarveEnduranceStressInv * kCarveEnduranceStressInv;      // по энергии: 1/4

// Does a hit at `power` remove a sub-voxel of `hardness`, given roll hash `h`?
// `power` is what REACHED this atom (carve_sphere passes the fallen-off value),
// so the threshold is a law of the material, blind to the shape of the hit.
// Pure integer math: power * kCarveEnduranceInv < hardness never removes;
// otherwise removes iff (h & 0xFFFF) * hardness < power << 16, i.e.
// probability min(1, power/hardness). kHardnessUnbreakable never removes.
bool carve_roll(std::uint32_t h, std::uint16_t power, std::uint16_t hardness);

// Material of one sub-voxel: the sub_material page if the cell is mixed, else
// the cell's uniform CellType.
CellType sub_material_at(const World& w, int cx, int cy, int cz, int sx,
                         int sy, int sz);

// Раскрыть страницу материалов клетки ЧЕСТНО по S16.1 (материал — истина):
// под битом маски — CellType клетки, без бита — ВОЗДУХ (у однородной клетки
// материи сред — её материал: вода остаётся водой). Старый ensure_page(base)
// заливал базой и дыры: воздух у стен читался «бетоном» — вода не могла
// втечь в клетку со стеной (пустые швы, фидбек владельца 2026-08-24), а
// карв-дыры несли фантомную материю. Возвращает страницу (уже раскрытая
// клетка не трогается).
CellType* materialize_sub_page(World& w, std::size_t ci);

// Клетка однородна по биту «твёрдое и улеглось»: маска пуста либо полна.
// Вторая половина предиката «клетка однородна» (первая — страница из одного
// материала). Один дом на свёртку (settle_sub_page) и на её аудит
// (audit_sub_pages [world/floor_awaken.h]).
inline bool uniform_mask(const SubMask& m) { return m.empty() || m.full(); }

// СМЕРТЬ СТРАНИЦЫ — парная materialize_sub_page (CANON S16.9, марковское
// представление). Инвариант: страница существует ⟺ клетка неоднородна, и
// однородная выражается своим CellType целиком. Однородна она по ПАРЕ
// (материал, бит): с законом «падающее — не геометрия» (S16.10) бит — уже не
// функция одного материала, и страница целиком из рыхлого с частичной маской
// (часть улеглась, часть ещё нет) неоднородна — свёртка её не трогает, иначе
// безмасочные атомы прочлись бы воздухом. При маске пустой либо полной
// свёртка с записью типа не теряет ни одного атома (вывод — S16.9).
//
// Любой путь, ЗАКОНЧИВШИЙ писать в клетку, обязан позвать settle: иначе
// представление копит историю, набор страниц растёт монотонно за сессию и
// уезжает в файл этажа навсегда (замер 2026-09-23: цена входа на этаж линейна
// по числу страниц). Рождение и смерть — здесь, в одном месте; звать их врозь
// по месту вызова = тот самый дефект.
//
// НЕ звать из обратного шва покадрово: клетка может опустеть и наполниться
// внутри одного кадра (до 8 подтиков), а снятая страница блокирует вход материи
// до ленивой материализации следующего кадра — физика начнёт зависеть от кадра
// (закон 2026-08-27, пин test_cadence_equivalence). Законные моменты — рождение
// и смерть этажа, когда автомат не бежит, и путь писателя, который сам сводит
// клетку. Честная смерть фронтирных страниц — выделение на GPU (инкремент 5).
//
// Возвращает true, если страница схлопнулась.
bool settle_sub_page(World& w, std::size_t ci);

// Paint one sub-voxel's material (generator/tool side of layering). Pages the
// cell on first divergence from its CellType; folds back into a plain cell
// type if the write leaves the cell uniform again.
void set_sub_material(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
                      CellType mat);

// ОДНА ДВЕРЬ ПРОЛИВА МАТЕРИИ (CANON S16, инкр. «всё — материя»): раскладывает
// до `count` субвокселей `mat` в пустые (не-масочные и воздушные) атомы вокруг
// `pos` расширяющимися кольцами. Задетые клетки (`macro_index`) кладёт в `dirtyCells`.
// Возвращает число налитых атомов. Твёрдое и занятое не перезаписывается;
// атомы, которым в окне колец нет места, теряются — и это печатается строкой
// `[пролив] нет места` (первый недолив и каждый 1024-й, с итогом), не молча.
int pour_matter(World& w, const vec3& pos, CellType mat, int count,
                std::vector<std::uint32_t>& dirtyCells);

// Carve a sphere: roll every solid sub-voxel whose centre lies inside, with
// power scaled by quadratic falloff (power * (r^2 - d^2) / r^2), then run the
// detachment sweep around everything removed. Appends into `out` (cleared
// first); returns total sub-voxels removed (destroyed + detached).
std::int32_t carve_sphere(World& w, const CarveOp& op, CarveScratch& scratch,
                          CarveResult& out);

// Carve a single sub-voxel (the pickaxe primitive): one roll at full power,
// then the same detachment sweep. Returns true if the voxel was removed.
bool carve_at(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
              std::uint16_t power, std::uint32_t seed, CarveScratch& scratch,
              CarveResult& out);

// ОДИН ЗАКОН СВЯЗНОСТИ НА ВСЕХ ПИСАТЕЛЕЙ (решение владельца 2026-08-24):
// проверка от ЗАПИСИ, не от разрушения — нарисованная в воздухе сфера
// бетона обязана осесть. seed — любой атом свежей записи; если его
// компонент (иерархический флуд, бюджет kDetachNodeBudget) не дотягивается
// до опоры, ВЕСЬ компонент конвертируется в рыхлого двойника (kMatRubbleOf)
// на месте — дальше его роняет автомат, как при детаче карва. Возвращает
// число конвертированных атомов; dirtyCells — задетые клетки (маски не
// меняются).
std::int32_t detach_scan(World& w, int cx, int cy, int cz, int sx, int sy,
                         int sz, CarveScratch& scratch, CarveResult& out);

// СУДЬЯ СВЯЗНОСТИ ПО КЛЕТКАМ — судит ОПОРНЫЕ компоненты перечисленных
// клеток (S20.5: атом подвижного материала опору не передаёт —
// cell_partition строится по load_bearing_words) и конвертирует
// отвязанное в рыхлых двойников. Возвращает число конвертированных
// атомов.
//
// ЗОВЁТСЯ СОБЫТИЕМ, НЕ КАДРОМ. Следствие закона S20.5, доказанное
// замером (floor 0: 27k бюджетных флудов за 2000 кадров у покадрового
// судьи на XOR-сидах): автомат двигает ТОЛЬКО подвижную материю, а
// подвижное — не опора, значит ход автомата не может осиротить статику
// ПО ПОСТРОЕНИЮ. Осиротить её могут только писатели статики — карв
// (detach_sweep внутри), дверь (долг писателя S20.4) — и ЛЕГАСИ-висяки
// старых миров, которые снимает ОДНА входная развёртка по клеткам с
// подвижной материей и их соседям (collect_mobile_support_cells) на
// активации этажа.
std::int32_t detach_judge_cells(World& w, const std::uint32_t* cells,
                                std::size_t n, CarveScratch& scratch,
                                CarveResult& out);

// Клетки, где живёт ПОДВИЖНАЯ материя (рыхлые двойники под маской,
// однородные клетки сред), плюс их 6 соседей — домен входной развёртки
// судьи: компонент, державшийся за кучу, обязан проходить через такую
// клетку или её соседа. Скан 128³ один раз на активацию этажа.
void collect_mobile_support_cells(const World& w,
                                  std::vector<std::uint32_t>& out);

// ===== БОЛЬШОЙ СУД ([markoaudit/plans/big-judge.md] A–C) =====================
// Отсечка малого судьи «> 512 узлов» перестала быть вердиктом: дело
// передаётся сюда и судится ИНКРЕМЕНТАЛЬНО, порциями кадра, тем же узловым
// флудом (cell_partition + гранные AND, S11 — одна суть, разные бюджеты).
// ОПОРА большого масштаба = ТОР-ПЕРКОЛЯЦИЯ (аксиома владельца «очень
// большое = сам дом», формализована): узел, достигнутый двумя путями с
// РАЗНЫМИ развёрнутыми смещениями, значит цикл с ненулевой обмоткой —
// компонент замыкается через шов и не падает никогда. Земля этажа
// перколирует по x/y этим же законом — отдельного понятия «земля» нет.
// Щит = земля (S20.5/D.3) действует и здесь. Вердикт «без опоры» =
// конверсия ВСЕГО компонента в rubble-двойники порциями кадра — падение
// анимирует автомат под бюджетным диспатчем (замедленная съёмка общим
// законом, оркестровки волн нет).

// Поколение ОПОРНОЙ материи: растят писатели статики (карв, sub-запись,
// конверсия). Дело, за время которого поколение уехало, пересуживается
// (один ретрай, потом в хвост очереди).
std::uint64_t support_gen();

// A: положить дело (клетка-очаг). Дедуп по клетке; оправданный при
// текущем поколении очаг не кладётся повторно (кэш оправданий).
void big_judge_enqueue(std::uint32_t cell);

// Смена этажа: очередь и текущее дело гасятся (мир уехал).
void big_judge_reset();

// ПРИБОР §77: сколько раз малый суд упёрся в бюджет и отдал дело большому.
// Гейт доказывает им, что повторные сиды ОДНОГО компонента не платят свои
// 512 узлов заново: при сносе здания число отсечек обязано считать РАЗНЫЕ
// компоненты, а не сиды (замер владельца — 82 944 отсечки за сессию, 595 мс
// на один карв из 232 клеток, полезной работы ноль).
std::uint32_t detach_cap_events();

// Один шаг суда: порция флуда ИЛИ порция конверсии (по фазе). dirtyOut —
// клетки, конвертированные ЭТИМ шагом (каллер качает их в зеркало/автомат
// тем же швом, что entry-sweep). Зовётся кадром на активном этаже.
void big_judge_step(World& w, std::vector<std::uint32_t>& dirtyOut);

// Бюджеты шага для тестов/A-B (0 = не менять). Дефолты выведены в .cpp.
void big_judge_budgets(std::uint32_t floodNodes, std::uint32_t convertCells);

// ПРИБОР §87.6: что именно делал суд. `big_judge` при медиане 0.001 мс даёт на
// провальных кадрах 28–45 мс (замер 2026-10-01), и спека обещает «бюджет — как
// гарантия КАДРА» (big-judge.md:100) — значит одна из фаз цену не держит.
// Фаза 1 забюджетирована явно (g_bigFloodBudget), фаза 0 («взять следующее
// дело») крутится `while (pendingHead < pending.size())` без бюджета вовсе, а
// рядом стоит комментарий «вход этажа сыплет сотни очагов одного здания
// разом». Какая из двух платит — обязан сказать СЧЁТЧИК, а не чтение кода.
//
// МОНОТОННЫЕ за прогон, разность между кадрами = работа кадра. Монотонность
// выбрана осознанно: сброс «на кадр» внутри модуля повторил бы дефект
// g_profFrameMs, где суммы переживают кадр, если кадр ушёл раньше точки сброса
// (поймано тем же §87.6 как «окон 2»).
struct BigJudgeCounters {
    std::uint64_t cases = 0;      // дел ВЗЯТО в фазе 0 (включая оправданные)
    std::uint64_t opens = 0;      // из них ОТКРЫТО (big_open_case == true)
    std::uint64_t floodNodes = 0; // узлов флуда пройдено фазой 1
    std::uint64_t steps = 0;      // вызовов big_judge_step (= сим-тиков)
};
BigJudgeCounters big_judge_counters();

// Действующий бюджет флуда (узлов НА СИМ-ТИК). Печатается рядом со счётчиком
// пройденных узлов: без него «узлов флуда 32768» не отличить от «упёрся» и
// «столько и было работы».
std::uint32_t big_judge_flood_budget();

struct BigCourtStatus {
    std::uint32_t pending = 0;           // дел в очереди
    std::uint32_t phase = 0;             // 0 idle / 1 флуд / 2 конверсия
    std::uint32_t caseNodes = 0;         // узлов собрано текущим делом
    std::uint32_t convertLeft = 0;       // узлов осталось конвертировать
    std::uint32_t verdictsLoose = 0;     // вердиктов «без опоры»
    std::uint32_t verdictsSupported = 0; // оправданий (перколяция/щит)
    std::uint32_t retries = 0;           // пересуды по грязи
};
BigCourtStatus big_judge_status();

} // namespace giga
