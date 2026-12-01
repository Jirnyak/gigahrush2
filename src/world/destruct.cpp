#include "core/jobs.h"   // parallel_for — развёртка судьи это бейк-тайм
#include "world/destruct.h"

#include <bit>     // std::countr_zero — перечисление атомов компонента
#include <cstdio>  // отсечка бюджета суда печатается вслух (S11)

#include <algorithm>
#include <cmath>

#include "world/stain.h" // стейн вырезанного атома чистится вместе с ним

namespace giga {
namespace {

// --- packed sub-voxel keys ---------------------------------------------------
// key = macro cell index (21 bits) << 9 | sub bit (9 bits). Fits 30 bits.
// The 9/511 packing below (and the >>/& splits in unpack_key/key_at) is written
// for kSubDim == 8 and ONLY 8 — types.h calls flipping kSubDim a one-line
// change, and for the masks it is, but not here. Pinned so a flip is a compile
// error at the guilty file instead of a silently corrupted carve. [voxels.md]
static_assert(kSubDim == 8,
              "pack_key/unpack_key/key_at hardcode the 8^3 sub-voxel packing");
inline std::uint32_t pack_key(std::uint32_t ci, std::uint32_t bit) {
    return (ci << 9) | bit;
}

struct SubCoord {
    int cx, cy, cz; // macro cell, canonical range
    int sx, sy, sz; // sub-voxel inside the cell
};

inline SubCoord unpack_key(std::uint32_t key) {
    const std::uint32_t ci = key >> 9, bit = key & 511u;
    SubCoord c;
    c.cx = static_cast<int>(ci & 127u);
    c.cy = static_cast<int>((ci >> 7) & 127u);
    c.cz = static_cast<int>(ci >> 14);
    c.sx = static_cast<int>(bit & 7u);
    c.sy = static_cast<int>((bit >> 3) & 7u);
    c.sz = static_cast<int>(bit >> 6);
    return c;
}

// Key from ABSOLUTE sub-voxel coordinates; wraps on the 1024^3 sub torus with
// a mask (power of two).
inline std::uint32_t key_at(int ax, int ay, int az) {
    ax &= kSubGridMask;
    ay &= kSubGridMask;
    az &= kSubGridMask;
    const std::uint32_t ci = static_cast<std::uint32_t>(
        macro_index(ax >> 3, ay >> 3, az >> 3));
    const std::uint32_t bit =
        static_cast<std::uint32_t>(sub_bit(ax & 7, ay & 7, az & 7));
    return pack_key(ci, bit);
}

inline bool solid_key(const MacroGrid& g, std::uint32_t key) {
    return g.masks()[key >> 9].test(static_cast<int>(key & 511u));
}

// Поколение ОПОРНОЙ материи (большой суд, big-judge.md C): растят
// писатели статики — remove_key, set_sub_material, конверсии. Подвижная
// материя (автомат) опору не меняет по построению (S20.5) и ген не растит.
std::uint64_t g_supportGen = 0;

inline CellType mat_key(const World& w, const SubField<CellType>* mats,
                        std::uint32_t key) {
    const std::size_t ci = key >> 9;
    const CellType base = w.grid().types()[ci];
    return mats ? mats->at(ci, static_cast<int>(key & 511u), base) : base;
}

// Существует ли материя в этом субвокселе — АГНОСТИЧНО к её виду (владелец
// 2026-08-24: «carve просто удаляет субвоксели»). Три представления атома:
//   * бит маски — твёрдый кэш (бетон, легаси-мир без страниц);
//   * страница — материал субвокселя дословно (вода, газ, смешанные клетки);
//   * однородная клетка материи сред без страницы (вода схлопнулась в
//     CellType) — вся клетка материя, маски у неё нет по канону S16.2.
// Немаскированный атом БЕЗ страницы в масочной клетке — уже вырезанный
// (легаси-кодировка «маска главнее»), материей не считается.
inline bool atom_exists(const World& w, const SubField<CellType>* mats,
                        std::uint32_t key) {
    if (solid_key(w.grid(), key)) return true;
    const std::size_t ci = key >> 9;
    if (mats && mats->paged(ci))
        return mats->page(ci)[key & 511u] != kCellAir;
    return w.grid().masks()[ci].empty() &&
           material_is_medium(w.grid().types()[ci]);
}

// Clear one sub-voxel and keep every invariant: the carved atom becomes air in
// the MATERIAL truth too, and the page is shed only when no matter of any kind
// remains — a carved floor bit must not evaporate the puddle sharing its cell
// (это делал старый drop_page по пустой маске). The touched cell is recorded
// for the caller's dirty marks.
// Возвращает «атом ДЕЙСТВИТЕЛЬНО вырезан»: щитовый отказ — false, и caller
// НЕ числит атом в destroyed (прежде carve_sphere/carve_at пушили ДО
// remove_key — частицы летели из целого бетона, detach_sweep сеял от
// несуществующих дыр, счёт возврата врал; ложь CarveResult, S20.7).
inline bool remove_key(World& w, SubField<CellType>* mats,
                       SubField<StainRGB>* stains, std::uint32_t key,
                       std::vector<std::uint32_t>& dirty) {
    const std::uint32_t ci = key >> 9;
    // ЩИТ ([world/mask.h], S18): защищённый АТОМ не меняется никаким
    // писателем геометрии. Гейт стоит в единственной точке выреза атома —
    // обходных путей у карва нет по построению. Отсев субвоксельный:
    // модуль вправе защитить решётку, не целую клетку.
    if (w.masks().shielded(ci, static_cast<int>(key & 511u))) return false;
    const SubCoord c = unpack_key(key);
    SubMask& m = w.grid().mask(c.cx, c.cy, c.cz);
    m.clear(static_cast<int>(key & 511u));
    ++g_supportGen; // опорная материя изменилась — дела большого суда стухают
    dirty.push_back(ci);
    CellType* pg = mats ? mats->page(ci) : nullptr;
    // Раскрыть безстраничную клетку ЧЕСТНО (маска -> тип, дыры -> воздух,
    // однородная материя сред -> её материал): вырезанный атом обязан стать
    // воздухом в материальной истине, а не читаться базой, и дыра сразу
    // проходима для автомата.
    if (!pg && mats) pg = materialize_sub_page(w, ci);
    if (pg) {
        pg[key & 511u] = kCellAir;
        CellType uniform;
        if (m.empty() && mats->collapse_if_uniform(ci, &uniform))
            w.grid().set_cell(c.cx, c.cy, c.cz, uniform);
    } else if (m.empty()) {
        w.grid().set_cell(c.cx, c.cy, c.cz, kCellAir);
    }
    // Краска живёт только на материи: стейн вырезанного атома чистится
    // вместе с ним (раньше висел на несуществующем атоме до опустошения
    // клетки — мелкий долг S20.7).
    if (stains && stains->paged(ci)) {
        StainRGB* sp = stains->page(ci);
        sp[key & 511u] = StainRGB{};
        if (sp[0] == StainRGB{}) stains->collapse_if_uniform(ci, nullptr);
    }
    return true;
}

// --- visited set over CarveScratch ------------------------------------------
// Flat open addressing (linear probing) on key+1, with a parallel run id so a
// BFS can tell "my own frontier" from "a region an earlier run already judged
// supported". Grows by doubling; wipes only the slots it used, so reuse across
// carves costs O(previous population), not O(table).
class VisitedSet {
public:
    VisitedSet(CarveScratch& s, std::size_t hint) : s_(s) {
        std::size_t want = 64;
        while (want < hint * 4) want <<= 1;
        if (s_.slots.size() < want) {
            s_.slots.assign(want, 0);
            s_.runs.assign(want, 0);
            s_.used.clear();
        } else {
            for (std::uint32_t i : s_.used) s_.slots[i] = 0;
            s_.used.clear();
        }
        mask_ = static_cast<std::uint32_t>(s_.slots.size() - 1);
    }

    // 1 = newly inserted for `run`; 0 = already present with the SAME run;
    // -1 = present from another run (an already-judged, supported region);
    // -2 = узел компонента, УЖЕ ОТДАННОГО большому суду (§77) — не вердикт
    //      опоры, а «дело заведено»; малому суду тут делать нечего.
    int probe(std::uint32_t key, std::uint32_t run) {
        if ((s_.used.size() + 1) * 2 > s_.slots.size()) grow();
        const std::uint32_t v = key + 1;
        std::uint32_t i = mix(key) & mask_;
        while (true) {
            const std::uint32_t cur = s_.slots[i];
            if (cur == 0) {
                s_.slots[i] = v;
                s_.runs[i] = run;
                s_.used.push_back(i);
                return 1;
            }
            if (cur == v) {
                if (s_.runs[i] == kEscalatedRun) return -2;
                return s_.runs[i] == run ? 0 : -1;
            }
            i = (i + 1) & mask_;
        }
    }

    // ПЕРЕКЛЕЙКА ПОМЕТОК ОБОРВАННОГО РАНА (§77, 2026-09-23). Откат выше
    // выбрасывал вместе с ложным выводом и ЧЕСТНО ДОБЫТЫЙ ФАКТ: «узлы этого
    // компонента уже отданы большому суду». Факт не про опору — про событие,
    // поэтому он безопасен там, где вывод об опоре был бы ложью.
    //
    // Зачем: снос хрущёвки сажал 4096 сидов в ОДИН компонент, каждый заново
    // обходил свои 512 узлов и сдавался — 2.1 млн обходов за кадр, 595 мс,
    // полезной работы ноль (замер владельца, problems.md §77). С пометкой
    // следующий сид упирается в неё на ПЕРВОМ же probe и выходит за O(1).
    //
    // Корректность: если поздний сид дотянулся до узла, помеченного
    // оборванным раном, то его сид и сид того рана СВЯЗНЫ — компонент один и
    // тот же, и он уже в очереди большого суда. Тот судит БЕЗ бюджета, значит
    // реально отвязанный кусок всё равно упадёт — просто его уронит большой
    // суд, а не малый. Баг «решётки не падают» не возвращается: там поздний
    // сид делал вывод «ОПЁРТ», здесь он делает «дело уже заведено».
    //
    // Пометка живёт ровно одну судебную сессию: конструктор VisitedSet
    // затирает слоты прошлого использования, а мир между картами меняется —
    // истории она не копит (CANON S16.9).
    static constexpr std::uint32_t kEscalatedRun = 0xFFFFFFFFu;
    void mark_escalated(std::size_t usedMark) {
        for (std::size_t k = usedMark; k < s_.used.size(); ++k)
            s_.runs[s_.used[k]] = kEscalatedRun;
    }
    std::size_t used_mark() const { return s_.used.size(); }

private:
    static std::uint32_t mix(std::uint32_t k) {
        k *= 0x9E3779B9u;
        k ^= k >> 16;
        return k;
    }
    void grow() {
        std::vector<std::uint32_t> keys, runs;
        keys.reserve(s_.used.size());
        runs.reserve(s_.used.size());
        for (std::uint32_t i : s_.used) {
            keys.push_back(s_.slots[i] - 1);
            runs.push_back(s_.runs[i]);
        }
        const std::size_t n = s_.slots.size() * 2;
        s_.slots.assign(n, 0);
        s_.runs.assign(n, 0);
        s_.used.clear();
        mask_ = static_cast<std::uint32_t>(n - 1);
        for (std::size_t j = 0; j < keys.size(); ++j) {
            std::uint32_t i = mix(keys[j]) & mask_;
            while (s_.slots[i]) i = (i + 1) & mask_;
            s_.slots[i] = keys[j] + 1;
            s_.runs[i] = runs[j];
            s_.used.push_back(i);
        }
    }

    CarveScratch& s_;
    std::uint32_t mask_ = 0;
};

const int kDir6[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                         {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};

// === ИЕРАРХИЧЕСКИЙ СУДЬЯ СВЯЗНОСТИ (решение владельца 2026-08-26) ==========
//
// Единица флуда — не атом, а УЗЕЛ: 6-связный компонент атомов ОДНОЙ клетки
// (бит-флуд по 8 словам маски, слово = слой sz). Рёбра между узлами — AND
// граневых слоёв масок соседних клеток: точная атомная смежность через шов
// за O(слов). Клетка здесь — ступень ПОИСКА, ответ дают атомы (оговорка S2).
//
// Прежний атомный флуд с лимитом 512 (= одна клетка) объявлял всё большее
// «слишком большим, чтобы быть оторванным» — балка через шов клеток висла в
// воздухе (скриншот владельца 2026-08-25), а ровно-512-атомная опора,
// наоборот, судилась рыхлой. Узловой бюджет (kDetachNodeBudget, вывод в
// [world/destruct.h]) покрывает куски в ~500 раз больше за сопоставимую
// цену: полная клетка — один узел без флуда вовсе, частичная — десятки
// битовых операций вместо 512 хеш-проб.

constexpr std::uint64_t kSxNo7 = 0x7F7F7F7F7F7F7F7Full; // sx<=6 (перед <<1)
constexpr std::uint64_t kSxNo0 = 0xFEFEFEFEFEFEFEFEull; // sx>=1 (перед >>1)
constexpr std::uint64_t kSx7 = ~kSxNo7;
constexpr std::uint64_t kSx0 = ~kSxNo0;
constexpr std::uint64_t kSy7 = 0xFF00000000000000ull;
constexpr std::uint64_t kSy0 = 0x00000000000000FFull;

// Один шаг роста компонента внутри клетки (на месте; сходится к неподвижной
// точке — рост монотонный). Возвращает «изменилось ли».
inline bool comp_grow(std::uint64_t* b, const std::uint64_t* mask) {
    bool changed = false;
    for (int i = 0; i < 8; ++i) {
        std::uint64_t g = ((b[i] & kSxNo7) << 1) | ((b[i] & kSxNo0) >> 1) |
                          (b[i] << 8) | (b[i] >> 8);
        if (i > 0) g |= b[i - 1];
        if (i < 7) g |= b[i + 1];
        g = (b[i] | g) & mask[i];
        if (g != b[i]) {
            b[i] = g;
            changed = true;
        }
    }
    return changed;
}

// ОПОРНАЯ МАСКА КЛЕТКИ (CANON S20.5 «подвижное — не опора», решение
// владельца 2026-08-29): биты твёрдой НЕПОДВИЖНОЙ материи. Атом подвижного
// материала (рыхлые двойники, материя сред — material_bears_load == false)
// в опорный граф не входит: судья не строит из него узлов и не передаёт
// через него связность. Балка, державшаяся только за кучу рубла, рыхлеет
// одним судом; дальнейшее движение кучи ничего не пересуживает — петля
// «дебрис рождает дебрис» разомкнута по построению. Вывод — из параметров
// строки CSV (S16.2), ни флага, ни ветки по имени материала.
void load_bearing_words(const World& w, const SubField<CellType>* mats,
                        std::uint32_t ci, std::uint64_t out[8]) {
    const SubMask& m = w.grid().masks()[ci];
    const CellType* pg = (mats && mats->paged(ci)) ? mats->page(ci) : nullptr;
    if (!pg) {
        // Бесстраничная клетка однородна: kMatFlow решает за все атомы разом.
        const std::uint64_t keep =
            material_bears_load(w.grid().types()[ci]) ? ~std::uint64_t{0}
                                                      : std::uint64_t{0};
        for (int i = 0; i < 8; ++i) out[i] = m.words[i] & keep;
        return;
    }
    const CellType base = w.grid().types()[ci];
    for (int i = 0; i < 8; ++i) {
        std::uint64_t bits = m.words[i], keep = 0;
        while (bits != 0) {
            const int b = std::countr_zero(bits);
            bits &= bits - 1;
            // Маскированный атом со страничным «воздухом» — легаси-десинк
            // писателя (fill_cell пишет тип+маску мимо страницы): для
            // СУЩЕСТВОВАНИЯ маска главнее (atom_exists), для материала
            // честнее всего тип клетки — так и читаем.
            CellType mt = pg[i * 64 + b];
            if (mt == kCellAir) mt = base;
            if (material_bears_load(mt)) keep |= std::uint64_t{1} << b;
        }
        out[i] = keep;
    }
}

// Сброс кэша разбиений на входе развёртки. Кэш жив до конца обхода И ПРИ
// опорном разбиении S20.5, хотя конверсия теперь меняет то, от чего оно
// зависит (материалы): конверсия снимает ЦЕЛЫЙ максимальный связный
// компонент, значит ни один оставшийся компонент не терял опоры через
// него (иначе был бы его частью), а поздний сид, чей флуд дотекает до
// конвертированных узлов кэшированного разбиения, видит их пометки чужого
// рана и корректно скипается как «уже осуждённое».
void part_cache_reset(CarveScratch& s) {
    if (s.cellSlotKey.size() < 16384) {
        s.cellSlotKey.assign(16384, 0);
        s.cellSlotVal.assign(16384, 0);
        s.cellSlotUsed.clear();
    } else {
        for (std::uint32_t i : s.cellSlotUsed) s.cellSlotKey[i] = 0;
        s.cellSlotUsed.clear();
    }
    s.partFirst.clear();
    s.partCount.clear();
    s.compWords.clear();
}

void part_cache_grow(CarveScratch& s) {
    std::vector<std::uint32_t> keys, vals;
    keys.reserve(s.cellSlotUsed.size());
    vals.reserve(s.cellSlotUsed.size());
    for (std::uint32_t i : s.cellSlotUsed) {
        keys.push_back(s.cellSlotKey[i]);
        vals.push_back(s.cellSlotVal[i]);
    }
    const std::size_t n = s.cellSlotKey.size() * 2;
    s.cellSlotKey.assign(n, 0);
    s.cellSlotVal.assign(n, 0);
    s.cellSlotUsed.clear();
    const std::uint32_t mask = static_cast<std::uint32_t>(n - 1);
    for (std::size_t j = 0; j < keys.size(); ++j) {
        std::uint32_t i = (keys[j] * 0x9E3779B9u) >> 3 & mask;
        while (s.cellSlotKey[i]) i = (i + 1) & mask;
        s.cellSlotKey[i] = keys[j];
        s.cellSlotVal[i] = vals[j];
        s.cellSlotUsed.push_back(i);
    }
}

// Разбиение ОПОРНОЙ маски клетки (load_bearing_words, S20.5) на компоненты,
// с кэшем на развёртку. Возвращает entry-индекс (partFirst/partCount).
// Полная опорная клетка — один компонент без флуда: это интерьер стен и
// плит, самый массовый случай обхода опёртого. Клетка из одного рыхлого
// даёт НОЛЬ компонентов — рыхлое не судится (конверсия идемпотентна) и не
// несёт.
std::uint32_t cell_partition(const World& w, const SubField<CellType>* mats,
                             CarveScratch& s, std::uint32_t ci) {
    if ((s.cellSlotUsed.size() + 1) * 2 > s.cellSlotKey.size())
        part_cache_grow(s);
    const std::uint32_t mask =
        static_cast<std::uint32_t>(s.cellSlotKey.size() - 1);
    std::uint32_t i = ((ci + 1) * 0x9E3779B9u) >> 3 & mask;
    while (true) {
        const std::uint32_t k = s.cellSlotKey[i];
        if (k == ci + 1) return s.cellSlotVal[i];
        if (k == 0) break;
        i = (i + 1) & mask;
    }
    std::uint64_t sw[8];
    load_bearing_words(w, mats, ci, sw);
    bool full = true;
    for (int wi = 0; wi < 8 && full; ++wi) full = sw[wi] == ~std::uint64_t{0};
    const std::uint32_t entry = static_cast<std::uint32_t>(s.partFirst.size());
    const std::uint32_t first =
        static_cast<std::uint32_t>(s.compWords.size() / 8);
    std::uint16_t count = 0;
    if (full) {
        for (int wi = 0; wi < 8; ++wi) s.compWords.push_back(~std::uint64_t{0});
        count = 1;
    } else {
        std::uint64_t rest[8];
        for (int wi = 0; wi < 8; ++wi) rest[wi] = sw[wi];
        std::uint64_t comp[8];
        for (;;) {
            int seedW = -1;
            for (int wi = 0; wi < 8; ++wi)
                if (rest[wi] != 0) {
                    seedW = wi;
                    break;
                }
            if (seedW < 0) break;
            for (int wi = 0; wi < 8; ++wi) comp[wi] = 0;
            comp[seedW] = rest[seedW] & (~rest[seedW] + 1); // низший бит
            while (comp_grow(comp, sw)) {
            }
            for (int wi = 0; wi < 8; ++wi) {
                s.compWords.push_back(comp[wi]);
                rest[wi] &= ~comp[wi];
            }
            ++count;
        }
    }
    s.partFirst.push_back(first);
    s.partCount.push_back(count);
    s.cellSlotKey[i] = ci + 1;
    s.cellSlotVal[i] = entry;
    s.cellSlotUsed.push_back(i);
    return entry;
}

// Узел, содержащий данный НЕСУЩИЙ атом: (cell << 8) | локальный индекс
// компонента (компонентов в клетке <= 256 — шахматка одиночек).
// 0xFFFFFFFF — атом не в опорном множестве: воздух ИЛИ подвижный материал
// (S20.5) — такой сид не судится.
std::uint32_t node_of_atom(const World& w, const SubField<CellType>* mats,
                           CarveScratch& s, std::uint32_t key) {
    const std::uint32_t ci = key >> 9;
    const std::uint32_t bit = key & 511u;
    const std::uint32_t e = cell_partition(w, mats, s, ci);
    const std::uint32_t first = s.partFirst[e];
    const int wi = static_cast<int>(bit >> 6);
    const std::uint64_t b = std::uint64_t{1} << (bit & 63u);
    for (std::uint16_t j = 0; j < s.partCount[e]; ++j)
        if (s.compWords[(first + j) * 8 + static_cast<std::uint32_t>(wi)] & b)
            return (ci << 8) | j;
    return 0xFFFFFFFFu;
}

// Отсечки бюджета — вслух (S11), но с дросселем: удар в опёртую стену —
// штатный путь, кричать каждым карвом нельзя.
std::uint32_t g_detachCapEvents = 0;
// Счётчик отсечек — ПРИБОР (§77): им гейт доказывает, что сид в уже заведённом
// компоненте не платит свои 512 узлов заново.

// Граневой слой компонента cw, сдвинутый в систему соседа по направлению
// d (порядок kDir6: +x,-x,+y,-y,+z,-z), И маска соседа nm — атомные пары
// через шов клеток. Один примитив на малый и большой суд (S11).
inline std::uint64_t face_overlap(const std::uint64_t cw[8], int d,
                                  const SubMask& nm, std::uint64_t nb[8]) {
    std::uint64_t any = 0;
    switch (d) {
    case 0:
        for (int w = 0; w < 8; ++w)
            any |= nb[w] = ((cw[w] & kSx7) >> 7) & nm.words[w];
        break;
    case 1:
        for (int w = 0; w < 8; ++w)
            any |= nb[w] = ((cw[w] & kSx0) << 7) & nm.words[w];
        break;
    case 2:
        for (int w = 0; w < 8; ++w)
            any |= nb[w] = ((cw[w] & kSy7) >> 56) & nm.words[w];
        break;
    case 3:
        for (int w = 0; w < 8; ++w)
            any |= nb[w] = ((cw[w] & kSy0) << 56) & nm.words[w];
        break;
    case 4:
        any = nb[0] = cw[7] & nm.words[0];
        break;
    case 5:
        any = nb[7] = cw[0] & nm.words[7];
        break;
    }
    return any;
}

// Флуд по узлам. true — компонент собран ЦЕЛИКОМ в бюджете (оторван; узлы
// лежат в s.nodeQueue); false — опёрт: слился с уже осуждённым регионом,
// превысил бюджет («сам дом») или коснулся ЩИТА («земля», S20.5/D.3).
// Узлы и рёбра — только по ОПОРНОЙ маске (cell_partition, S20.5):
// связность через подвижный атом не течёт.
// why: 0=loose, 1=сид уже помечен, 2=слился с осуждённым, 3=бюджет, 4=щит
bool flood_nodes(const World& w, const SubField<CellType>* mats,
                 VisitedSet& vis, CarveScratch& s, std::uint32_t seedNode,
                 std::uint32_t run, int* why) {
    auto set_why = [&](int v) { if (why) *why = v; };
    set_why(0);
    s.nodeQueue.clear();
    const std::size_t usedMark = vis.used_mark();
    {
        // -2 — сид уже внутри компонента, отданного большому суду (§77):
        // повторный флуд тут добавить нечего, выходим за O(1).
        const int seedR = vis.probe(seedNode, run);
        if (seedR != 1) { set_why(seedR == -2 ? 5 : 1); return false; }
    }
    s.nodeQueue.push_back(seedNode);
    std::size_t head = 0;
    while (head < s.nodeQueue.size()) {
        const std::uint32_t node = s.nodeQueue[head++];
        const std::uint32_t ci = node >> 8;
        const std::uint32_t e = cell_partition(w, mats, s, ci);
        // Копия слов компонента: cell_partition соседей ниже растит
        // compWords, указатель внутрь вектора пережил бы реаллокацию.
        std::uint64_t cw[8];
        {
            const std::uint64_t* src =
                &s.compWords[(s.partFirst[e] + (node & 255u)) * 8];
            for (int w = 0; w < 8; ++w) cw[w] = src[w];
        }
        // ЩИТ = ЗЕМЛЯ (S20.5, D.3): компонент, касающийся щит-битов,
        // опёрт ПО ОПРЕДЕЛЕНИЮ — неразрушимое и есть точка «земли» на
        // торе. Прежде это была надежда в комментарии convert_nodes
        // («щит-биты никогда не пустеют»); теперь судья спрашивает маску
        // (S18 закон 3), и гермостена в бюджет не упирается. Пометки
        // рана НЕ откатываются: «держится за щит» — доказанный вердикт.
        if (w.masks().shielded_cell(ci) &&
            w.masks().shield_overlap(ci, cw)) {
            set_why(4);
            return false;
        }
        const int cx = static_cast<int>(ci & 127u);
        const int cy = static_cast<int>((ci >> 7) & 127u);
        const int cz = static_cast<int>((ci >> 14) & 127u);
        for (int d = 0; d < 6; ++d) {
            const std::size_t nci =
                macro_index(wrap_macro(cx + kDir6[d][0]),
                            wrap_macro(cy + kDir6[d][1]),
                            wrap_macro(cz + kDir6[d][2]));
            // Сырая маска соседа — только ПРЕДФИЛЬТР (надмножество опорной):
            // решает пересечение с его опорными компонентами ниже.
            const SubMask& nm = w.grid().masks()[nci];
            // Граневой слой компонента, сдвинутый в систему соседа, И его
            // маска: точные атомные пары через шов ([face_overlap] — общий
            // примитив малого и большого суда, S11).
            std::uint64_t nb[8] = {};
            const std::uint64_t any = face_overlap(cw, d, nm, nb);
            if (any == 0) continue;
            const std::uint32_t ne =
                cell_partition(w, mats, s, static_cast<std::uint32_t>(nci));
            const std::uint32_t nfirst = s.partFirst[ne];
            for (std::uint16_t j = 0; j < s.partCount[ne]; ++j) {
                const std::uint64_t* jw = &s.compWords[(nfirst + j) * 8];
                bool touch = false;
                for (int w = 0; w < 8 && !touch; ++w)
                    touch = (jw[w] & nb[w]) != 0;
                if (!touch) continue;
                const std::uint32_t nk =
                    (static_cast<std::uint32_t>(nci) << 8) | j;
                const int r = vis.probe(nk, run);
                if (r == 0) continue;    // свой фронтир
                if (r < 0) { set_why(r == -2 ? 5 : 2); return false; } // слился с осуждённым/заведённым
                s.nodeQueue.push_back(nk);
            }
        }
        if (static_cast<std::int32_t>(s.nodeQueue.size()) >
            kDetachNodeBudget) {
            ++g_detachCapEvents;
            if (g_detachCapEvents == 1 || (g_detachCapEvents & 1023u) == 0)
                std::fprintf(stderr,
                             "[detach] бюджет суда: компонент > %d узлов — "
                             "считаю опёртым (отсечек всего: %u)\n",
                             kDetachNodeBudget, g_detachCapEvents);
            set_why(3);
            // ПЕРЕДАЧА ДЕЛА (big-judge.md A): отсечка — больше не вердикт.
            // Очаг уходит большому суду; тот судит без бюджета на суд
            // (порциями кадра) и с тор-перколяцией как опорой.
            big_judge_enqueue(s.nodeQueue[0] >> 8);
            // Об ОПОРЕ не доказано ничего — но доказано, что дело заведено.
            // Пометки не стираем, а переклеиваем (§77): следующий сид того же
            // компонента выйдет на первом probe, а не пройдёт свои 512 узлов
            // заново. Откат остался только для случаев, где и этого факта нет.
            vis.mark_escalated(usedMark);
            return false;
        }
    }
    return true;
}

// Конверсия собранного компонента (все узлы s.nodeQueue) в рыхлого двойника
// НА МЕСТЕ (редакция владельца 2026-08-24): те же атомы меняют строку на
// kMatRubbleOf и дальше падают автоматом; маска стоит — двойник твёрд.
void convert_nodes(World& w, SubField<CellType>* mats, CarveScratch& s,
                   CarveResult& out) {
    for (const std::uint32_t node : s.nodeQueue) {
        const std::uint32_t ci = node >> 8;
        // ЩИТ ([world/mask.h]): защищённые атомы не конвертируются в
        // рыхлого двойника — второй (и последний) писатель геометрии после
        // remove_key. Отсев клеточным кэшем; спуск в биты — только в
        // клетках со щитом. С D.3 «щит = земля» компонент, КАСАЮЩИЙСЯ
        // щит-битов, сюда не доходит вовсе (flood_nodes отвечает «опёрт»);
        // этот гейт остаётся страховкой писателя на несвязный случай.
        const bool cellShielded = w.masks().shielded_cell(ci);
        const std::uint32_t e = cell_partition(w, mats, s, ci); // кэш-хит
        const std::uint32_t base = (s.partFirst[e] + (node & 255u)) * 8;
        bool wrote = false;
        for (int wi = 0; wi < 8; ++wi) {
            std::uint64_t bits = s.compWords[base + static_cast<std::uint32_t>(wi)];
            while (bits != 0) {
                const int b = std::countr_zero(bits);
                bits &= bits - 1;
                const std::uint32_t bit =
                    static_cast<std::uint32_t>(wi * 64 + b);
                if (cellShielded && w.masks().shielded(ci, static_cast<int>(bit)))
                    continue;
                wrote = true;
                const std::uint32_t k = pack_key(ci, bit);
                const CellType src = mat_key(w, mats, k);
                out.detached.push_back(
                    CarvedVoxel{ci, static_cast<std::uint16_t>(bit), src});
                CellType* pg = materialize_sub_page(w, ci);
                pg[bit] = material_rubble_of(src);
            }
        }
        if (wrote) {
            out.dirtyCells.push_back(ci);
            ++g_supportGen; // конверсия выводит атомы из опорного множества
        }
    }
}

// Осудить опорные компоненты вокруг атома (cell,bit): сам атом + 6 соседей.
// Так развёртка карва сеяла всегда (соседи удалённого); тем же сидом идёт
// судья шва автомата (сид = изменённый маской атом, S20.5 «сеять от
// изменения»). Каскада после конверсии НЕ нужно по построению: конверсия
// снимает целый максимальный компонент, и терявший через него опору был бы
// его частью (см. part_cache_reset).
void judge_atom_neighbours(World& w, SubField<CellType>* mats, VisitedSet& vis,
                           CarveScratch& s, CarveResult& out,
                           std::uint32_t& run, std::uint32_t cell,
                           std::uint16_t bit, bool dbg) {
    const SubCoord c = unpack_key(pack_key(cell, bit));
    const int ax = c.cx * kSubDim + c.sx;
    const int ay = c.cy * kSubDim + c.sy;
    const int az = c.cz * kSubDim + c.sz;
    static const int kSelf6[7][3] = {{0, 0, 0},  {1, 0, 0},  {-1, 0, 0},
                                     {0, 1, 0},  {0, -1, 0}, {0, 0, 1},
                                     {0, 0, -1}};
    for (const auto& d : kSelf6) {
        const std::uint32_t nk = key_at(ax + d[0], ay + d[1], az + d[2]);
        // May have gone air already — as part of the carve itself.
        if (!solid_key(w.grid(), nk)) continue;
        const std::uint32_t node = node_of_atom(w, mats, s, nk);
        if (node == 0xFFFFFFFFu) continue; // воздух или подвижный (S20.5)
        ++run;
        int why = 0;
        const bool loose = flood_nodes(w, mats, vis, s, node, run, &why);
        if (dbg)
            std::fprintf(
                stderr,
                "[detach-dbg] seed atom (%d,%d,%d) -> node cell (%u,%u,%u) "
                "comp %u: %s\n",
                ax + d[0], ay + d[1], az + d[2], (node >> 8) % kMacroDim,
                ((node >> 8) / kMacroDim) % kMacroDim,
                (node >> 8) / (kMacroDim * kMacroDim), node & 255u,
                loose ? "LOOSE"
                      : (why == 1   ? "seen-seed"
                         : why == 2 ? "merged-judged"
                         : why == 3 ? "budget"
                         : why == 5 ? "big-court-already"
                                    : "shield"));
        if (!loose) continue;
        convert_nodes(w, mats, s, out);
    }
}

// The detachment sweep: seed the node flood from every solid neighbour of
// every sub-voxel the carve removed; convert each fully-enumerated (loose)
// component in place. Runs AFTER all direct removals so a component severed
// by the joint effect of many removed voxels is judged once, against the
// final geometry. `enabled` <= 0 выключает суд (CarveOp::detachLimit).
void detach_sweep(World& w, SubField<CellType>* mats, std::int32_t enabled,
                  CarveScratch& s, CarveResult& out) {
    if (out.destroyed.empty() || enabled <= 0) return;
    part_cache_reset(s);
    VisitedSet vis(s, static_cast<std::size_t>(kDetachNodeBudget) * 2);
    std::uint32_t run = 0;
    static const bool kDbg = std::getenv("GIGA_DETACH_DBG") != nullptr;
    const std::size_t nSeeds = out.destroyed.size();
    for (std::size_t i = 0; i < nSeeds; ++i)
        judge_atom_neighbours(w, mats, vis, s, out, run, out.destroyed[i].cell,
                              out.destroyed[i].bit, kDbg);
}

// СУДЬЯ СВЯЗНОСТИ ПО КЛЕТКАМ (долг автомата, §60/§61-семья): его ходы
// (крошка уехала, одиночка истаяла) рвут мостики без развёртки отвязки.
// Судит каждый ОПОРНЫЙ компонент изменённой клетки тем же узловым флудом;
// клетка из одного рыхлого даёт 0 компонентов и не судится вовсе (S20.5).
void judge_cells(World& w, SubField<CellType>* mats,
                 const std::uint32_t* cells, std::size_t n, CarveScratch& s,
                 CarveResult& out) {
    if (n == 0) return;
    part_cache_reset(s);
    VisitedSet vis(s, static_cast<std::size_t>(kDetachNodeBudget) * 2 + n * 2);
    std::uint32_t run = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint32_t ci = cells[i];
        if (ci >= kMacroCells) continue;
        if (w.grid().masks()[ci].empty()) continue;
        const std::uint32_t e = cell_partition(w, mats, s, ci);
        const std::uint16_t cnt = s.partCount[e];
        for (std::uint16_t j = 0; j < cnt; ++j) {
            ++run;
            if (!flood_nodes(w, mats, vis, s, (ci << 8) | j, run, nullptr))
                continue;
            convert_nodes(w, mats, s, out);
        }
    }
}


void finalize_dirty(CarveResult& out) {
    std::sort(out.dirtyCells.begin(), out.dirtyCells.end());
    out.dirtyCells.erase(
        std::unique(out.dirtyCells.begin(), out.dirtyCells.end()),
        out.dirtyCells.end());
}

} // namespace

std::uint32_t carve_hash(std::uint32_t seed, std::uint32_t cell,
                         std::uint32_t bit) {
    std::uint32_t h = seed * 0x9E3779B9u;
    h ^= cell + 0x7F4A7C15u + (h << 6) + (h >> 2);
    h *= 0x85EBCA6Bu;
    h ^= bit + (h << 6) + (h >> 2);
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h;
}

bool carve_roll(std::uint32_t h, std::uint16_t power, std::uint16_t hardness) {
    if (hardness == kHardnessUnbreakable) return false;
    if (hardness == 0) return true;
    // Ниже предела выносливости — ничего (вывод доли у kCarveEnduranceInv).
    if (static_cast<std::uint32_t>(power) * kCarveEnduranceInv < hardness)
        return false;
    // P(remove) = min(1, power / hardness), decided against a 16-bit slice of
    // the hash. power == hardness makes the inequality unconditionally true.
    return static_cast<std::uint64_t>(h & 0xFFFFu) * hardness <
           (static_cast<std::uint64_t>(power) << 16);
}

// ЗАКОН ЧТЕНИЯ БЕЗСТРАНИЧНОЙ КЛЕТКИ (S16.1, единая выписка — двойники:
// materialize_sub_page ниже, classify [render/voxel_mirror.cpp], settle
// [shaders/medium_sim.comp]): маска ПУСТА — вся клетка её типа (однородная
// материя: вода, схлопнутая collapse'ом); маска НЕПУСТА — немаскированный
// атом ВОЗДУХ. Прежнее «немаскированное читается типом» рождало материю из
// ниоткуда: клетка rubble-завала (тип rubble + частичная маска, генераторная
// кодировка) при пробуждении превращалась в полный куб «грязи» — фидбек
// владельца 2026-08-24, скриншот дыры в полу.
CellType sub_material_at(const World& w, int cx, int cy, int cz, int sx,
                         int sy, int sz) {
    const std::size_t ci =
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz));
    const CellType base = w.grid().types()[ci];
    const SubField<CellType>* f =
        w.subfields().find<CellType>(kSubMaterialName);
    if (f && f->paged(ci)) return f->page(ci)[sub_bit(sx, sy, sz)];
    const SubMask& m = w.grid().masks()[ci];
    // Пустая маска = «вся клетка своего типа» ТОЛЬКО для материи сред
    // (вода после collapse); у ТВЁРДОГО типа пустая маска значит ВОЗДУХ —
    // карв выбил последний атом (регрессия «вода не течёт вдоль стен»
    // 2026-08-24 родилась ровно из потери этого гейта: материализация
    // заливала такую клетку 511 фантомными бетонными атомами).
    if (m.empty()) return material_is_medium(base) ? base : kCellAir;
    return m.test(sub_bit(sx, sy, sz)) ? base : kCellAir;
}

CellType* materialize_sub_page(World& w, std::size_t ci) {
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    if (CellType* pg = f.page(ci)) return pg;
    const CellType base = w.grid().types()[ci];
    CellType* pg = f.ensure_page(ci, base);
    const SubMask& m = w.grid().masks()[ci];
    // Закон чтения (двойник sub_material_at): немаскированное — ВОЗДУХ;
    // исключение одно — ПУСТАЯ маска у типа-СРЕДЫ (вода после collapse):
    // вся клетка материей. Пустая маска у ТВЁРДОГО типа = выбитая клетка —
    // чистится в воздух (потеря этого гейта в «упрощении» 2026-08-24 и была
    // регрессией «вода не течёт вдоль стен»: карв последнего атома рождал
    // 511 фантомных бетонных атомов).
    const bool uniformMedium = m.empty() && material_is_medium(base);
    if (!m.full() && !uniformMedium)
        for (int b = 0; b < kSubVoxels; ++b)
            if (!m.test(b)) pg[b] = kCellAir;
    return pg;
}

bool settle_sub_page(World& w, std::size_t ci) {
    SubField<CellType>* f = w.subfields().find<CellType>(kSubMaterialName);
    if (!f) return false;
    // Однородна клетка только по ПАРЕ (материал, бит). С законом «падающее —
    // не геометрия» (S16.10) страница целиком из рыхлого бывает с частичной
    // маской: часть атомов улеглась и несёт бит, часть въехала и ещё нет.
    // Свёртка такой клетки в тип стёрла бы безмасочные атомы в воздух (закон
    // чтения бесстраничной: немаскированное — воздух). Она неоднородна и
    // страницу сохраняет.
    if (!uniform_mask(w.grid().masks()[ci])) return false;
    CellType uniform{};
    if (!f->collapse_if_uniform(ci, &uniform)) return false;
    // Тип несёт всю клетку целиком — закон чтения беcстраничной (см. выше,
    // двойник sub_material_at). Маска не трогается: она пуста либо полна.
    w.grid().types_mut()[ci] = uniform;
    return true;
}

void set_sub_material(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
                      CellType mat) {
    cx = wrap_macro(cx);
    cy = wrap_macro(cy);
    cz = wrap_macro(cz);
    const std::size_t ci = macro_index(cx, cy, cz);
    const CellType base = w.grid().types()[ci];
    SubField<CellType>& f =
        w.subfields().get_or_create<CellType>(kSubMaterialName);
    if (!f.paged(ci) && mat == base &&
        w.grid().masks()[ci].test(sub_bit(sx, sy, sz)))
        return; // масочный атом базы — истина уже такая, страница не нужна
    CellType* pg = materialize_sub_page(w, ci);
    pg[sub_bit(sx, sy, sz)] = mat;
    ++g_supportGen; // писатель статики — см. support_gen()
    // Запись закончена — представление обязано сойтись (S16.9). Своей копии
    // свёртки у писателя больше нет: закон живёт в одном месте.
    settle_sub_page(w, ci);
}

// ПРОЛИВ БЕЗ МЕСТА — ВСЛУХ (S11: молчаливых капов нет). Окно колец конечно
// (maxSpan ниже: 3³ или 5³ атомов), и атом, которому не нашлось пустого
// воздуха, не появляется нигде — материя исчезает. Дроссель тот же, что у
// отсечек суда: первый недолив и каждый 1024-й, с итогом потерянных атомов —
// сосуд в углу и лужа на луже штатны, кричать каждым нельзя.
static std::uint32_t g_pourShortEvents = 0;
static std::uint64_t g_pourLostAtoms = 0;

int pour_matter(World& w, const vec3& pos, CellType mat, int count,
                std::vector<std::uint32_t>& dirtyCells) {
    if (count <= 0 || mat == kCellAir || mat >= kMatCount) return 0;
    const float sv = kVoxelSize;
    const int gx = static_cast<int>(std::floor(pos.x / sv));
    const int gy = static_cast<int>(std::floor(pos.y / sv));
    const int gz = static_cast<int>(std::floor(pos.z / sv));
    const auto cell = [](int g) {
        return wrap_macro(static_cast<int>(
            std::floor(static_cast<float>(g) / static_cast<float>(kSubDim))));
    };
    const auto atom = [](int g) { return ((g % kSubDim) + kSubDim) % kSubDim; };
    const int maxSpan = count > 27 ? 2 : 1;
    const int maxRing = maxSpan * maxSpan * 3;
    int written = 0;
    for (int ring = 0; ring <= maxRing && written < count; ++ring) {
        for (int dz = -maxSpan; dz <= maxSpan && written < count; ++dz) {
            for (int dy = -maxSpan; dy <= maxSpan && written < count; ++dy) {
                for (int dx = -maxSpan; dx <= maxSpan && written < count; ++dx) {
                    if (dx * dx + dy * dy + dz * dz != ring) continue;
                    const int ax = gx + dx, ay = gy + dy, az = gz + dz;
                    const int cx = cell(ax), cy = cell(ay), cz = cell(az);
                    const int sx = atom(ax), sy = atom(ay), sz = atom(az);
                    if (w.grid().mask(cx, cy, cz).test(sub_bit(sx, sy, sz)))
                        continue;
                    if (sub_material_at(w, cx, cy, cz, sx, sy, sz) != kCellAir)
                        continue;
                    set_sub_material(w, cx, cy, cz, sx, sy, sz, mat);
                    dirtyCells.push_back(
                        static_cast<std::uint32_t>(macro_index(cx, cy, cz)));
                    ++written;
                }
            }
        }
    }
    if (written < count) {
        ++g_pourShortEvents;
        g_pourLostAtoms += static_cast<std::uint64_t>(count - written);
        if (g_pourShortEvents == 1 || (g_pourShortEvents & 1023u) == 0)
            std::fprintf(stderr,
                         "[пролив] нет места: %s налито %d из %d у "
                         "(%.1f, %.1f, %.1f) — недоливов всего %u, "
                         "потеряно атомов %llu\n",
                         kMatNames[mat], written, count, pos.x, pos.y, pos.z,
                         g_pourShortEvents,
                         static_cast<unsigned long long>(g_pourLostAtoms));
    }
    return written;
}

std::int32_t carve_sphere(World& w, const CarveOp& op, CarveScratch& scratch,
                          CarveResult& out) {
    out.clear();
    if (op.radius <= 0.0f || op.power == 0) return 0;
    SubField<CellType>* mats = w.subfields().find<CellType>(kSubMaterialName);
    SubField<StainRGB>* stains =
        w.subfields().find<StainRGB>(kStainFieldName);

    // Work in sub-voxel units. The unwrapped distance inside the iteration box
    // is exact as long as the sphere fits inside a half-torus; clamp far below
    // that (a quarter world = 64 m radius) so the box never self-overlaps.
    const float inv = 1.0f / kVoxelSize;
    const float cx = op.x * inv, cy = op.y * inv, cz = op.z * inv;
    const float r =
        std::min(op.radius * inv, static_cast<float>(kSubGridDim) * 0.25f);
    const float r2 = r * r;
    const int lo[3] = {static_cast<int>(std::floor(cx - r)),
                       static_cast<int>(std::floor(cy - r)),
                       static_cast<int>(std::floor(cz - r))};
    const int hi[3] = {static_cast<int>(std::ceil(cx + r)),
                       static_cast<int>(std::ceil(cy + r)),
                       static_cast<int>(std::ceil(cz + r))};

    for (int az = lo[2]; az <= hi[2]; ++az) {
        const float dz = (static_cast<float>(az) + 0.5f) - cz;
        for (int ay = lo[1]; ay <= hi[1]; ++ay) {
            const float dy = (static_cast<float>(ay) + 0.5f) - cy;
            for (int ax = lo[0]; ax <= hi[0]; ++ax) {
                const float dx = (static_cast<float>(ax) + 0.5f) - cx;
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 >= r2) continue;
                const std::uint32_t key = key_at(ax, ay, az);
                // АГНОСТИЧНО к виду материи (владелец 2026-08-24): бетон,
                // вода, газ — один ролл, различие только в твёрдости строки.
                if (!atom_exists(w, mats, key)) continue;
                const CellType mat = mat_key(w, mats, key);
                const std::uint16_t hardness = material_hardness(mat);
                if (hardness == kHardnessUnbreakable) continue;
                // Quadratic falloff: full power at the centre, zero at the
                // rim. Stays within uint16 because the scale factor is <= 1.
                const std::uint16_t peff = static_cast<std::uint16_t>(
                    static_cast<float>(op.power) * (r2 - d2) / r2);
                if (peff == 0) continue;
                const std::uint32_t ci = key >> 9;
                if (!carve_roll(carve_hash(op.seed, ci, key & 511u), peff,
                                hardness))
                    continue;
                // Учёт — ПОСЛЕ выреза: щитовый отказ не числится дырой.
                if (!remove_key(w, mats, stains, key, out.dirtyCells))
                    continue;
                out.destroyed.push_back(CarvedVoxel{
                    ci, static_cast<std::uint16_t>(key & 511u), mat});
            }
        }
    }

    detach_sweep(w, mats, op.detachLimit, scratch, out);
    finalize_dirty(out);
    return static_cast<std::int32_t>(out.destroyed.size() +
                                     out.detached.size());
}

std::int32_t detach_scan(World& w, int cx, int cy, int cz, int sx, int sy,
                         int sz, CarveScratch& scratch, CarveResult& out) {
    out.clear();
    SubField<CellType>* mats = w.subfields().find<CellType>(kSubMaterialName);
    const std::uint32_t key =
        key_at(wrap_macro(cx) * kSubDim + sx, wrap_macro(cy) * kSubDim + sy,
               wrap_macro(cz) * kSubDim + sz);
    if (!solid_key(w.grid(), key)) return 0;
    part_cache_reset(scratch);
    VisitedSet vis(scratch, static_cast<std::size_t>(kDetachNodeBudget) * 2);
    const std::uint32_t node = node_of_atom(w, mats, scratch, key);
    if (node == 0xFFFFFFFFu) return 0;
    if (!flood_nodes(w, mats, vis, scratch, node, /*run=*/1, nullptr))
        return 0;
    convert_nodes(w, mats, scratch, out);
    finalize_dirty(out);
    return static_cast<std::int32_t>(out.detached.size());
}

bool carve_at(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
              std::uint16_t power, std::uint32_t seed, CarveScratch& scratch,
              CarveResult& out) {
    out.clear();
    const std::uint32_t ci = static_cast<std::uint32_t>(
        macro_index(wrap_macro(cx), wrap_macro(cy), wrap_macro(cz)));
    const std::uint32_t bit =
        static_cast<std::uint32_t>(sub_bit(sx, sy, sz));
    const std::uint32_t key = pack_key(ci, bit);
    SubField<CellType>* mats = w.subfields().find<CellType>(kSubMaterialName);
    SubField<StainRGB>* stains =
        w.subfields().find<StainRGB>(kStainFieldName);
    if (!atom_exists(w, mats, key)) return false;
    const CellType mat = mat_key(w, mats, key);
    if (!carve_roll(carve_hash(seed, ci, bit), power, material_hardness(mat)))
        return false;
    // Учёт — ПОСЛЕ выреза: щитовый отказ не числится дырой (S18/S20.7).
    if (!remove_key(w, mats, stains, key, out.dirtyCells)) return false;
    out.destroyed.push_back(
        CarvedVoxel{ci, static_cast<std::uint16_t>(bit), mat});
    detach_sweep(w, mats, /*enabled=*/1, scratch, out);
    finalize_dirty(out);
    return true;
}

std::int32_t detach_judge_cells(World& w, const std::uint32_t* cells,
                                std::size_t n, CarveScratch& scratch,
                                CarveResult& out) {
    out.destroyed.clear();
    out.detached.clear();
    out.dirtyCells.clear();
    SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    judge_cells(w, mats, cells, n, scratch, out);
    finalize_dirty(out);
    return static_cast<std::int32_t>(out.detached.size());
}

void collect_mobile_support_cells(const World& w,
                                  std::vector<std::uint32_t>& out) {
    out.clear();
    const SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    // Плоский битсет пометок: клетка + 6 соседей, дубли гасятся даром.
    static_assert(kMacroCells % 64 == 0, "битсет пометок словами");
    std::vector<std::uint64_t> marked(kMacroCells / 64, 0);
    auto mark = [&](int x, int y, int z) {
        const std::size_t ci =
            macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z));
        marked[ci >> 6] |= std::uint64_t{1} << (ci & 63u);
    };
    // ДВЕ ФАЗЫ вместо одной (2026-09-23, §79): дорого здесь РАЗРЕШЕНИЕ СТРАНИЦЫ
    // и обход её битов — 289-334 мс на входе на этаж. Предикат «в клетке есть
    // атом, НЕ несущий нагрузку» — чистая функция клетки, значит считается на
    // всех ядрах. Пометка соседей параллельной быть НЕ может: она пишет по
    // чужим ci через грани среза, поэтому остаётся серийной — и она дешёвая,
    // страниц не трогает вовсе.
    //
    // Контракт параллели тот же, что у [world/clearance.h] build: срез z это
    // kMacroDim^2 = 16 384 клетки, кратно 64, ни одно слово битсета не делится
    // между воркерами, результат бит-идентичен расписанию потоков.
    // ДОКАЗАТЕЛЬСТВО ПАРАЛЛЕЛЬНОЙ БЕЗОПАСНОСТИ — на этапе компиляции, а не
    // надеждой: воркер владеет срезом z, и его слова не делятся ни с кем ровно
    // потому, что размер среза кратен 64. Runtime-тест такую гонку поймал бы
    // лишь случайно (это и есть причина, по которой кратность проверяется
    // static_assert'ом, а не CHECK'ом).
    static_assert((kMacroDim * kMacroDim) % 64 == 0,
                  "срез z обязан быть кратен слову битсета");
    std::vector<std::uint64_t> mobileBits(kMacroCells / 64, 0);
    {
        std::uint64_t* mb = mobileBits.data();
        const SubMask* masks = w.grid().masks().data();
        const CellType* types = w.grid().types().data();
        constexpr int kSlice = kMacroDim * kMacroDim;
        parallel_for(kMacroDim, [mb, masks, types, mats](int z) {
            const std::size_t lo = static_cast<std::size_t>(z) * kSlice;
            for (std::size_t ci = lo; ci < lo + kSlice; ++ci) {
                const SubMask& m = masks[ci];
                bool mobile = false;
                if (m.empty()) {
                    // Пустая маска = вся клетка типа только у материи сред
                    // (закон чтения) — это и есть однородная жидкость/газ.
                    mobile = material_is_medium(types[ci]);
                } else if (mats && mats->paged(ci)) {
                    const CellType* pg = mats->page(ci);
                    for (int wi = 0; wi < 8 && !mobile; ++wi) {
                        std::uint64_t bits = m.words[wi];
                        while (bits != 0) {
                            const int b = std::countr_zero(bits);
                            bits &= bits - 1;
                            const CellType mt = pg[wi * 64 + b];
                            if (mt != kCellAir && !material_bears_load(mt)) {
                                mobile = true;
                                break;
                            }
                        }
                    }
                } else {
                    mobile = !material_bears_load(types[ci]);
                }
                if (mobile) mb[ci >> 6] |= std::uint64_t{1} << (ci & 63u);
            }
        });
    }
    for (std::uint32_t wi = 0; wi < kMacroCells / 64; ++wi) {
        std::uint64_t bits = mobileBits[wi];
        while (bits != 0) {
            const int b = std::countr_zero(bits);
            bits &= bits - 1;
            const std::uint32_t ci = wi * 64 + static_cast<std::uint32_t>(b);
            const int x = static_cast<int>(ci & 127u);
            const int y = static_cast<int>((ci >> 7) & 127u);
            const int z = static_cast<int>(ci >> 14);
            mark(x, y, z);
            mark(x + 1, y, z);
            mark(x - 1, y, z);
            mark(x, y + 1, z);
            mark(x, y - 1, z);
            mark(x, y, z + 1);
            mark(x, y, z - 1);
        }
    }
    for (std::uint32_t wi = 0; wi < kMacroCells / 64; ++wi) {
        std::uint64_t bits = marked[wi];
        while (bits != 0) {
            const int b = std::countr_zero(bits);
            bits &= bits - 1;
            out.push_back(wi * 64 + static_cast<std::uint32_t>(b));
        }
    }
}

// ===== БОЛЬШОЙ СУД ([markoaudit/plans/big-judge.md] A–C; контракт в .h) ======

namespace {

// Бюджеты шага — ВЫВОД, не выбор: узел стоит ~100-200 нс (партиция кэшем +
// 6 гранных AND) → 4096 узлов ≈ 0.4-0.8 мс кадра; конверсия узла ~1-2 мкс
// (страница + биты) → 512 узлов ≈ 0.5-1 мс. Хрущёвка ~50k узлов судится
// за ~12 кадров, конвертируется за ~100 — латентность в секунды, как и
// принято владельцем. Ручки — big_judge_budgets (тесты) и env (A/B).
std::uint32_t g_bigFloodBudget = [] {
    const char* e = std::getenv("GIGA_BIGJUDGE_NODES");
    return e ? static_cast<std::uint32_t>(std::atol(e)) : 4096u;
}();
std::uint32_t g_bigConvertBudget = [] {
    const char* e = std::getenv("GIGA_BIGJUDGE_CONVERT");
    return e ? static_cast<std::uint32_t>(std::atol(e)) : 512u;
}();
// Счётчики работы суда, монотонные за прогон ([destruct.h] BigJudgeCounters).
BigJudgeCounters g_bigCounters;

struct BigCourt {
    // Очередь дел (A): кольцо на векторе + дедуп-битсет по клеткам.
    std::vector<std::uint32_t> pending;
    std::size_t pendingHead = 0;
    std::vector<std::uint64_t> pendingBits =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    // Кэш оправданий РЕГИОНОМ: вердикт «опёрт» оправдывает ВСЕ клетки,
    // пройденные флудом, до следующей записи статики (эпоха = support_gen).
    // Без этого каждый очаг того же здания флудил бы его заново — замер
    // смоука: суд молотил стационар по 2.7 мс/кадр. Битсет 256 КиБ, wipe
    // ленивый (по несовпадению эпохи).
    std::vector<std::uint64_t> acqBits =
        std::vector<std::uint64_t>(kMacroCells / 64, 0ull);
    std::uint64_t acqEpoch = ~0ull;

    int phase = 0; // 0 idle / 1 флуд / 2 конверсия
    std::uint32_t seedCell = 0;
    std::uint64_t genAtStart = 0;
    bool retried = false;
    CarveScratch s; // партиции клеток — свои, не карвовые

    // Пройденные узлы: open addressing node+1 → индекс в offs (перколяция).
    std::vector<std::uint32_t> vKey;
    std::vector<std::uint32_t> vVal;
    std::vector<std::uint32_t> vUsed;
    // Очередь дела + развёрнутое смещение КЛЕТКИ узла от сида (обмотка).
    std::vector<std::uint32_t> queue;
    std::vector<std::int32_t> qOff; // 3 на узел
    std::size_t head = 0;

    // Вердикт «без опоры»: слова компонентов скопированы (валидны — ген
    // чист на вердикте), конверсия порциями сверяет каждый бит с ЖИВОЙ
    // маской (атом мог быть выбит карвом после вердикта).
    struct StoredNode {
        std::uint32_t ci;
        std::uint64_t wv[8];
    };
    std::vector<StoredNode> convert;
    std::size_t convertHead = 0;

    BigCourtStatus stat;
};
BigCourt g_bigCourt;

// visited-проба: 1 = новый (вставлен с off), 0 = виден (outIdx = слот qOff).
int big_probe(BigCourt& c, std::uint32_t node, std::uint32_t offIdx,
              std::uint32_t* seenOffIdx) {
    if ((c.vUsed.size() + 1) * 2 > c.vKey.size()) {
        // Перехэш ростом ×2 (тот же приём, что part_cache_grow).
        std::vector<std::uint32_t> keys, vals;
        keys.reserve(c.vUsed.size());
        vals.reserve(c.vUsed.size());
        for (std::uint32_t i : c.vUsed) {
            keys.push_back(c.vKey[i]);
            vals.push_back(c.vVal[i]);
        }
        const std::size_t n = c.vKey.size() * 2;
        c.vKey.assign(n, 0);
        c.vVal.assign(n, 0);
        c.vUsed.clear();
        const auto mask = static_cast<std::uint32_t>(n - 1);
        for (std::size_t j = 0; j < keys.size(); ++j) {
            std::uint32_t i = (keys[j] * 0x9E3779B9u) >> 3 & mask;
            while (c.vKey[i]) i = (i + 1) & mask;
            c.vKey[i] = keys[j];
            c.vVal[i] = vals[j];
            c.vUsed.push_back(i);
        }
    }
    const auto mask = static_cast<std::uint32_t>(c.vKey.size() - 1);
    std::uint32_t i = ((node + 1) * 0x9E3779B9u) >> 3 & mask;
    while (true) {
        const std::uint32_t k = c.vKey[i];
        if (k == node + 1) {
            *seenOffIdx = c.vVal[i];
            return 0;
        }
        if (k == 0) break;
        i = (i + 1) & mask;
    }
    c.vKey[i] = node + 1;
    c.vVal[i] = offIdx;
    c.vUsed.push_back(i);
    return 1;
}

void big_close_case(bool supported) {
    BigCourt& c = g_bigCourt;
    if (supported) {
        ++c.stat.verdictsSupported;
        // Оправдание РЕГИОНОМ: все пройденные клетки — при этой эпохе.
        if (c.acqEpoch != g_supportGen) {
            std::fill(c.acqBits.begin(), c.acqBits.end(), 0ull);
            c.acqEpoch = g_supportGen;
        }
        for (const std::uint32_t node : c.queue) {
            const std::uint32_t ci = node >> 8;
            c.acqBits[ci >> 6] |= 1ull << (ci & 63u);
        }
    }
    c.phase = 0;
    c.queue.clear();
    c.qOff.clear();
    c.head = 0;
    c.convert.clear();
    c.convertHead = 0;
}

// Открыть дело: партиции сида в очередь со смещением {0,0,0}.
// false = дело пустое (клетка стала воздухом/подвижной) — закрыто молча.
bool big_open_case(const World& w, const SubField<CellType>* mats) {
    BigCourt& c = g_bigCourt;
    part_cache_reset(c.s);
    if (c.vKey.size() < 4096) {
        c.vKey.assign(4096, 0);
        c.vVal.assign(4096, 0);
    } else {
        for (std::uint32_t i : c.vUsed) c.vKey[i] = 0;
    }
    c.vUsed.clear();
    c.queue.clear();
    c.qOff.clear();
    c.head = 0;
    c.genAtStart = g_supportGen;
    const std::uint32_t e = cell_partition(w, mats, c.s, c.seedCell);
    for (std::uint16_t j = 0; j < c.s.partCount[e]; ++j) {
        const std::uint32_t node = (c.seedCell << 8) | j;
        std::uint32_t seen = 0;
        if (big_probe(c, node, static_cast<std::uint32_t>(c.queue.size()),
                      &seen) == 1) {
            c.queue.push_back(node);
            c.qOff.push_back(0);
            c.qOff.push_back(0);
            c.qOff.push_back(0);
        }
    }
    if (c.queue.empty()) return false;
    c.phase = 1;
    ++g_bigCounters.opens;
    return true;
}

} // namespace

std::uint64_t support_gen() { return g_supportGen; }

BigJudgeCounters big_judge_counters() { return g_bigCounters; }

std::uint32_t big_judge_flood_budget() { return g_bigFloodBudget; }

void big_judge_budgets(std::uint32_t floodNodes, std::uint32_t convertCells) {
    if (floodNodes) g_bigFloodBudget = floodNodes;
    if (convertCells) g_bigConvertBudget = convertCells;
}

std::uint32_t detach_cap_events() { return g_detachCapEvents; }

void big_judge_enqueue(std::uint32_t cell) {
    BigCourt& c = g_bigCourt;
    if (cell >= kMacroCells) return;
    const std::uint64_t bit = 1ull << (cell & 63u);
    if (c.pendingBits[cell >> 6] & bit) return; // уже в очереди/деле
    if (c.acqEpoch == g_supportGen && (c.acqBits[cell >> 6] & bit))
        return; // регион оправдан при этом же поколении опоры
    c.pendingBits[cell >> 6] |= bit;
    c.pending.push_back(cell);
    static bool said = false;
    if (!said) {
        said = true;
        std::fprintf(stderr,
                     "[big-judge] первое дело принято: клетка (%u,%u,%u)\n",
                     cell % kMacroDim, (cell / kMacroDim) % kMacroDim,
                     cell / (kMacroDim * kMacroDim));
    }
}

void big_judge_reset() {
    BigCourt& c = g_bigCourt;
    c.pending.clear();
    c.pendingHead = 0;
    std::fill(c.pendingBits.begin(), c.pendingBits.end(), 0ull);
    std::fill(c.acqBits.begin(), c.acqBits.end(), 0ull);
    c.acqEpoch = ~0ull;
    big_close_case(false);
    c.stat = BigCourtStatus{};
}

BigCourtStatus big_judge_status() {
    BigCourt& c = g_bigCourt;
    BigCourtStatus st = c.stat;
    st.pending =
        static_cast<std::uint32_t>(c.pending.size() - c.pendingHead);
    st.phase = static_cast<std::uint32_t>(c.phase);
    st.caseNodes = static_cast<std::uint32_t>(c.queue.size());
    st.convertLeft =
        static_cast<std::uint32_t>(c.convert.size() - c.convertHead);
    return st;
}

void big_judge_step(World& w, std::vector<std::uint32_t>& dirtyOut) {
    BigCourt& c = g_bigCourt;
    SubField<CellType>* mats =
        w.subfields().find<CellType>(kSubMaterialName);
    ++g_bigCounters.steps;

    if (c.phase == 0) {
        // Взять следующее дело.
        while (c.pendingHead < c.pending.size()) {
            ++g_bigCounters.cases;
            c.seedCell = c.pending[c.pendingHead++];
            c.pendingBits[c.seedCell >> 6] &=
                ~(1ull << (c.seedCell & 63u));
            // Оправдание региона могло приехать ПОСЛЕ постановки в очередь
            // (вход этажа сыплет сотни очагов одного здания разом) —
            // перепроверка при взятии дела.
            if (c.acqEpoch == g_supportGen &&
                (c.acqBits[c.seedCell >> 6] &
                 (1ull << (c.seedCell & 63u))))
                continue;
            c.retried = false;
            if (big_open_case(w, mats)) break;
        }
        if (c.pendingHead >= c.pending.size()) {
            c.pending.clear();
            c.pendingHead = 0;
        }
        if (c.phase != 1) return;
    }

    if (c.phase == 1) {
        // Порция флуда.
        std::uint32_t budget = g_bigFloodBudget;
        while (budget-- > 0 && c.head < c.queue.size()) {
            ++g_bigCounters.floodNodes;
            const std::uint32_t node = c.queue[c.head];
            const std::int32_t ox = c.qOff[c.head * 3 + 0];
            const std::int32_t oy = c.qOff[c.head * 3 + 1];
            const std::int32_t oz = c.qOff[c.head * 3 + 2];
            ++c.head;
            const std::uint32_t ci = node >> 8;
            const std::uint32_t e = cell_partition(w, mats, c.s, ci);
            std::uint64_t cw[8];
            {
                const std::uint64_t* src =
                    &c.s.compWords[(c.s.partFirst[e] + (node & 255u)) * 8];
                for (int wi = 0; wi < 8; ++wi) cw[wi] = src[wi];
            }
            // Щит = земля — и в большом суде (S20.5/D.3).
            if (w.masks().shielded_cell(ci) &&
                w.masks().shield_overlap(ci, cw)) {
                big_close_case(true);
                return;
            }
            const int cx = static_cast<int>(ci & 127u);
            const int cy = static_cast<int>((ci >> 7) & 127u);
            const int cz = static_cast<int>((ci >> 14) & 127u);
            for (int d = 0; d < 6; ++d) {
                const std::size_t nci =
                    macro_index(wrap_macro(cx + kDir6[d][0]),
                                wrap_macro(cy + kDir6[d][1]),
                                wrap_macro(cz + kDir6[d][2]));
                const SubMask& nm = w.grid().masks()[nci];
                std::uint64_t nb[8] = {};
                if (face_overlap(cw, d, nm, nb) == 0) continue;
                const std::int32_t nOff[3] = {ox + kDir6[d][0],
                                              oy + kDir6[d][1],
                                              oz + kDir6[d][2]};
                const std::uint32_t ne = cell_partition(
                    w, mats, c.s, static_cast<std::uint32_t>(nci));
                const std::uint32_t nfirst = c.s.partFirst[ne];
                for (std::uint16_t j = 0; j < c.s.partCount[ne]; ++j) {
                    const std::uint64_t* jw = &c.s.compWords[(nfirst + j) * 8];
                    bool touch = false;
                    for (int wi = 0; wi < 8 && !touch; ++wi)
                        touch = (jw[wi] & nb[wi]) != 0;
                    if (!touch) continue;
                    const std::uint32_t nk =
                        (static_cast<std::uint32_t>(nci) << 8) | j;
                    std::uint32_t seenIdx = 0;
                    if (big_probe(c, nk,
                                  static_cast<std::uint32_t>(c.queue.size()),
                                  &seenIdx) == 1) {
                        c.queue.push_back(nk);
                        c.qOff.push_back(nOff[0]);
                        c.qOff.push_back(nOff[1]);
                        c.qOff.push_back(nOff[2]);
                    } else if (c.qOff[seenIdx * 3 + 0] != nOff[0] ||
                               c.qOff[seenIdx * 3 + 1] != nOff[1] ||
                               c.qOff[seenIdx * 3 + 2] != nOff[2]) {
                        // ПЕРКОЛЯЦИЯ: два пути с разными развёрнутыми
                        // смещениями = цикл с ненулевой обмоткой тора —
                        // «сам дом», опёрт топологически.
                        big_close_case(true);
                        return;
                    }
                }
            }
        }
        if (c.head < c.queue.size()) return; // порция кончилась — дособерём
        // Дособрали: валидация грязи (big-judge.md C).
        if (g_supportGen != c.genAtStart) {
            ++c.stat.retries;
            if (!c.retried) {
                c.retried = true;
                if (!big_open_case(w, mats)) big_close_case(false);
                return;
            }
            // Дважды грязно — в хвост очереди, судить позже.
            big_close_case(false);
            big_judge_enqueue(c.seedCell);
            return;
        }
        // Вердикт: без опоры. Слова компонентов — в план конверсии
        // (партиции валидны: ген чист с открытия дела).
        c.convert.clear();
        c.convert.reserve(c.queue.size());
        for (const std::uint32_t node : c.queue) {
            const std::uint32_t ci = node >> 8;
            const std::uint32_t e = cell_partition(w, mats, c.s, ci);
            BigCourt::StoredNode sn;
            sn.ci = ci;
            const std::uint64_t* src =
                &c.s.compWords[(c.s.partFirst[e] + (node & 255u)) * 8];
            for (int wi = 0; wi < 8; ++wi) sn.wv[wi] = src[wi];
            c.convert.push_back(sn);
        }
        ++c.stat.verdictsLoose;
        std::fprintf(stderr,
                     "[big-judge] вердикт: БЕЗ ОПОРЫ, %zu узлов — конверсия "
                     "порциями по %u\n",
                     c.convert.size(), g_bigConvertBudget);
        c.convertHead = 0;
        c.phase = 2;
        return;
    }

    // phase == 2: порция конверсии. Каждый бит сверяется с ЖИВОЙ маской —
    // выбитое карвом после вердикта не воскрешаем.
    std::uint32_t budget = g_bigConvertBudget;
    bool wroteAny = false;
    while (budget-- > 0 && c.convertHead < c.convert.size()) {
        const BigCourt::StoredNode& sn = c.convert[c.convertHead++];
        const std::uint32_t ci = sn.ci;
        const bool cellShielded = w.masks().shielded_cell(ci);
        const SubMask& m = w.grid().masks()[ci];
        bool wrote = false;
        for (int wi = 0; wi < 8; ++wi) {
            std::uint64_t bits = sn.wv[wi] & m.words[wi];
            while (bits != 0) {
                const int b = std::countr_zero(bits);
                bits &= bits - 1;
                const auto bit = static_cast<std::uint32_t>(wi * 64 + b);
                if (cellShielded &&
                    w.masks().shielded(ci, static_cast<int>(bit)))
                    continue;
                const std::uint32_t k = pack_key(ci, bit);
                const CellType src = mat_key(w, mats, k);
                const CellType dst = material_rubble_of(src);
                if (dst == src) continue; // уже рыхлое/не конвертируемо
                CellType* pg = materialize_sub_page(w, ci);
                pg[bit] = dst;
                wrote = true;
            }
        }
        if (wrote) {
            dirtyOut.push_back(ci);
            wroteAny = true;
        }
    }
    if (wroteAny) ++g_supportGen; // конверсия — писатель опоры
    if (c.convertHead >= c.convert.size()) {
        std::fprintf(stderr, "[big-judge] конверсия завершена (%zu узлов)\n",
                     c.convert.size());
        big_close_case(false);
    }
}

} // namespace giga
